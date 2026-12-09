#include "wifi_direct.hpp"
#include "transfer.hpp"
#include "remote_channel.hpp"

#include <windows.h>
#include <objbase.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Networking.h>
#include <winrt/Windows.Devices.WiFiDirect.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

namespace fw3::transfer {
namespace {

using namespace winrt::Windows::Devices::WiFiDirect;
using namespace winrt::Windows::Devices::Enumeration;
using namespace std::chrono_literals;

struct Apartment {
    explicit Apartment(winrt::apartment_type type = winrt::apartment_type::multi_threaded) { winrt::init_apartment(type); }
    ~Apartment() { winrt::uninit_apartment(); }
};

struct HostEvents {
    std::mutex mutex;
    winrt::handle changed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::deque<WiFiDirectConnectionRequest> requests;
    WiFiDirectAdvertisementPublisherStatus status{WiFiDirectAdvertisementPublisherStatus::Created};
    WiFiDirectError error{WiFiDirectError::Success};
    bool closing{}, peerChanged{};
};

void close_request(const WiFiDirectConnectionRequest& request) noexcept {
    try { if (request) request.Close(); } catch (const winrt::hresult_error&) {}
}

struct DirectConnection {
    WiFiDirectDevice device;
    WiFiDirectDevice::ConnectionStatusChanged_revoker status;

    explicit DirectConnection(WiFiDirectDevice opened) : device(std::move(opened)) {}
    DirectConnection(DirectConnection&&) noexcept = default;
    ~DirectConnection() {
        status.revoke();
        try { if (device) device.Close(); } catch (const winrt::hresult_error&) {}
    }
};

void stop_advertisement(const WiFiDirectAdvertisementPublisher& publisher) noexcept {
    try { publisher.Stop(); } catch (const winrt::hresult_error&) {}
}

std::wstring error_message(WiFiDirectError error) {
    switch (error) {
    case WiFiDirectError::RadioNotAvailable: return L"Wi-Fi radio is unavailable.";
    case WiFiDirectError::ResourceInUse: return L"The Wi-Fi Direct radio resource is in use.";
    default: return L"Wi-Fi Direct advertisement stopped.";
    }
}

bool wait_dispatching(HANDLE event, DWORD timeout) {
    DWORD signalled{};
    return SUCCEEDED(CoWaitForMultipleHandles(COWAIT_DISPATCH_CALLS | COWAIT_DISPATCH_WINDOW_MESSAGES,
                                             timeout, 1, &event, &signalled));
}

template<typename Operation>
bool wait_for_operation(const Operation& operation, std::stop_token stop, std::chrono::seconds timeout = 45s) {
    const auto done = std::make_shared<winrt::handle>(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!*done) winrt::throw_last_error();
    operation.Completed([done](auto const&, auto) { SetEvent(done->get()); });
    std::stop_callback wake(stop, [&] { SetEvent(done->get()); });
    if (wait_dispatching(done->get(), static_cast<DWORD>(timeout.count() * 1000)) && !stop.stop_requested())
        return true;
    operation.Cancel();
    return false;
}

void serve_group(std::stop_token stop, const WifiDirectHostCallbacks& callbacks) {
    WiFiDirectAdvertisementPublisher publisher;
    const auto advertisement = publisher.Advertisement();
    advertisement.IsAutonomousGroupOwnerEnabled(true);
    advertisement.ListenStateDiscoverability(WiFiDirectAdvertisementListenStateDiscoverability::Intensive);
    advertisement.SupportedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
    const auto name = default_pc_name();
    const auto key = remote::device_id(data_folder());
    WiFiDirectConnectionListener listener;
    const auto events = std::make_shared<HostEvents>();
    if (!events->changed) winrt::throw_last_error();
    std::stop_callback wake(stop, [&] { SetEvent(events->changed.get()); });
    const auto status = publisher.StatusChanged(winrt::auto_revoke, [events](auto const&, auto const& update) {
        std::lock_guard lock(events->mutex);
        events->status = update.Status();
        events->error = update.Error();
        SetEvent(events->changed.get());
    });
    auto requests = listener.ConnectionRequested(winrt::auto_revoke, [events, stop](auto const&, auto const& args) {
        try {
            auto request = args.GetConnectionRequest();
            {
                std::lock_guard lock(events->mutex);
                if (!stop.stop_requested() && !events->closing && events->requests.size() < 8) {
                    events->requests.push_back(std::move(request));
                    SetEvent(events->changed.get());
                    return;
                }
            }
            close_request(request);
        } catch (const winrt::hresult_error&) {}
    });

    std::map<winrt::hstring, DirectConnection> peers;
    const auto shutdown = [&] {
        std::deque<WiFiDirectConnectionRequest> pending;
        {
            std::lock_guard lock(events->mutex);
            events->closing = true;
            pending.swap(events->requests);
        }
        requests.revoke();
        stop_advertisement(publisher);
        for (const auto& request : pending) close_request(request);
        peers.clear();
    };

    if (stop.stop_requested()) {
        shutdown();
        return;
    }
    try {
        publisher.Start();
    } catch (const winrt::hresult_error& failure) {
        shutdown();
        throw Error{L"Wi-Fi Direct 그룹 시작: " + std::wstring(failure.message())};
    }
    {
        const auto deadline = std::chrono::steady_clock::now() + 15s;
        std::unique_lock lock(events->mutex);
        while (events->status == WiFiDirectAdvertisementPublisherStatus::Created && !stop.stop_requested()) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) break;
            lock.unlock();
            const auto woke = wait_dispatching(events->changed.get(), static_cast<DWORD>(remaining));
            lock.lock();
            if (!woke) break;
        }
        if (!stop.stop_requested() && events->status != WiFiDirectAdvertisementPublisherStatus::Started) {
            const auto error = events->error;
            const bool starting = events->status == WiFiDirectAdvertisementPublisherStatus::Created;
            lock.unlock();
            shutdown();
            throw Error{starting ? L"Wi-Fi Direct did not start within 15 seconds." : error_message(error)};
        }
    }
    try {
        if (!stop.stop_requested() && callbacks.started) callbacks.started(name, wide(key), {});
        while (!stop.stop_requested()) {
            WiFiDirectConnectionRequest request{nullptr};
            struct RequestLifetime {
                const WiFiDirectConnectionRequest& request;
                ~RequestLifetime() { close_request(request); }
            } requestLifetime{request};
            {
                std::unique_lock lock(events->mutex);
                while (!stop.stop_requested() && !events->peerChanged && events->requests.empty() &&
                       events->status == WiFiDirectAdvertisementPublisherStatus::Started) {
                    lock.unlock();
                    if (!wait_dispatching(events->changed.get(), INFINITE)) winrt::throw_last_error();
                    lock.lock();
                }
                if (stop.stop_requested()) break;
                if (events->status != WiFiDirectAdvertisementPublisherStatus::Started) throw Error{error_message(events->error)};
                events->peerChanged = false;
                if (!events->requests.empty()) {
                    request = std::move(events->requests.front());
                    events->requests.pop_front();
                }
            }
            const auto removed = std::erase_if(peers, [](auto const& peer) {
                return peer.second.device.ConnectionStatus() == WiFiDirectConnectionStatus::Disconnected;
            });
            if (removed && callbacks.peerChanged) callbacks.peerChanged();
            if (!request || stop.stop_requested()) continue;
            try {
                const auto info = request.DeviceInformation();
                if (peers.size() < 8 && !peers.contains(info.Id())) {
                    const WiFiDirectConnectionParameters parameters;
                    parameters.GroupOwnerIntent(14);
                    parameters.PreferredPairingProcedure(WiFiDirectPairingProcedure::GroupOwnerNegotiation);
                    parameters.PreferenceOrderedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
                    if (auto pairing = info.Pairing(); pairing && !pairing.IsPaired() && pairing.CanPair()) {
                        const auto custom = pairing.Custom();
                        const auto confirm = custom.PairingRequested(winrt::auto_revoke, [stop](auto const&, auto const& args) {
                            if (!stop.stop_requested() && args.PairingKind() == DevicePairingKinds::ConfirmOnly) args.Accept();
                        });
                        const auto kinds = WiFiDirectConnectionParameters::GetDevicePairingKinds(WiFiDirectConfigurationMethod::PushButton);
                        auto pairingWork = custom.PairAsync(kinds, DevicePairingProtectionLevel::Default, parameters);
                        if (!wait_for_operation(pairingWork, stop)) {
                            if (!stop.stop_requested() && callbacks.connectionError) callbacks.connectionError(L"Wi-Fi Direct pairing timed out.");
                            continue;
                        }
                        const auto result = pairingWork.GetResults().Status();
                        if (result != DevicePairingResultStatus::Paired && result != DevicePairingResultStatus::AlreadyPaired) {
                            if (callbacks.connectionError)
                                callbacks.connectionError(L"Wi-Fi Direct pairing status: " + std::to_wstring(static_cast<int>(result)));
                            continue;
                        }
                    }
                    if (!stop.stop_requested()) {
                        auto pending = WiFiDirectDevice::FromIdAsync(info.Id());
                        if (wait_for_operation(pending, stop)) {
                            if (auto peer = pending.GetResults()) {
                                DirectConnection connection(peer);
                                if (stop.stop_requested()) break;
                                connection.status = peer.ConnectionStatusChanged(winrt::auto_revoke, [events](auto const&, auto const&) {
                                    std::lock_guard lock(events->mutex);
                                    events->peerChanged = true;
                                    SetEvent(events->changed.get());
                                });
                                peers.emplace(info.Id(), std::move(connection));
                                if (peer.ConnectionStatus() == WiFiDirectConnectionStatus::Disconnected) {
                                    peers.erase(info.Id());
                                    continue;
                                }
                                if (callbacks.peerChanged) callbacks.peerChanged();
                                if (callbacks.connected)
                                    for (auto const& endpoint : peer.GetConnectionEndpointPairs())
                                        callbacks.connected(endpoint.RemoteHostName().CanonicalName());
                            }
                        }
                    }
                }
            } catch (const winrt::hresult_error& failure) {
                if (callbacks.connectionError)
                    callbacks.connectionError(L"Wi-Fi Direct connection: " + std::wstring(failure.message()));
            }
        }
    } catch (...) {
        shutdown();
        throw;
    }
    shutdown();
}

}

void run_wifi_direct_host(std::stop_token stop, const WifiDirectHostCallbacks& callbacks) {
    if (stop.stop_requested()) return;
    try {
        const Apartment apartment(winrt::apartment_type::single_threaded);
        serve_group(stop, callbacks);
    } catch (const winrt::hresult_error& failure) {
        throw Error{L"Wi-Fi Direct: " + std::wstring(failure.message())};
    }
}

WifiDirectClientResult run_wifi_direct_client(std::stop_token stop, std::wstring_view deviceName,
    const std::function<void(std::wstring_view)>& connected,
    const std::function<void(std::wstring_view, std::chrono::milliseconds)>& timing) {
    constexpr auto retry = WifiDirectClientResult::retry;
    constexpr auto refused = WifiDirectClientResult::refused;
    if (stop.stop_requested()) return retry;
    using Clock = std::chrono::steady_clock;
    auto phaseStarted = timing ? Clock::now() : Clock::time_point{};
    const auto phase = [&](std::wstring_view name) {
        if (!timing) return;
        const auto now = Clock::now();
        timing(name, std::chrono::duration_cast<std::chrono::milliseconds>(now - phaseStarted));
        phaseStarted = Clock::now();
    };
    try {
        const Apartment apartment;
        WiFiDirectAdvertisementPublisher publisher;
        publisher.Advertisement().ListenStateDiscoverability(WiFiDirectAdvertisementListenStateDiscoverability::Intensive);
        struct Advertising {
            WiFiDirectAdvertisementPublisher& publisher;
            ~Advertising() { stop_advertisement(publisher); }
        } advertising{publisher};
        const auto selector = WiFiDirectDevice::GetDeviceSelector(WiFiDirectDeviceSelectorType::AssociationEndpoint);
        auto watcher = DeviceInformation::CreateWatcher(selector, {L"System.Devices.Aep.CanPair"},
                                                        DeviceInformationKind::AssociationEndpoint);
        struct Scan {
            std::mutex mutex;
            winrt::handle found{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
            std::map<winrt::hstring, DeviceInformation> candidates;
            std::optional<WiFiDirectError> radioFailure;
            bool watcherStopped{};
        };
        const auto scan = std::make_shared<Scan>();
        if (!scan->found) winrt::throw_last_error();
        const auto matchesName = [name = std::wstring(deviceName)](const DeviceInformation& peer) {
            const auto label = peer.Name();
            return CompareStringOrdinal(label.data(), static_cast<int>(label.size()), name.data(),
                                        static_cast<int>(name.size()), TRUE) == CSTR_EQUAL;
        };
        const auto publisherStatus = publisher.StatusChanged(winrt::auto_revoke, [scan](auto const&, const auto& status) {
            if (status.Status() != WiFiDirectAdvertisementPublisherStatus::Aborted) return;
            std::lock_guard lock(scan->mutex);
            scan->radioFailure = status.Error();
            SetEvent(scan->found.get());
        });
        const auto added = watcher.Added(winrt::auto_revoke, [scan, matchesName](auto const&, const auto& peer) {
            std::lock_guard lock(scan->mutex);
            scan->candidates.insert_or_assign(peer.Id(), peer);
            if (matchesName(peer)) SetEvent(scan->found.get());
        });
        const auto updated = watcher.Updated(winrt::auto_revoke, [scan, matchesName](auto const&, const auto& update) {
            std::lock_guard lock(scan->mutex);
            if (const auto peer = scan->candidates.find(update.Id()); peer != scan->candidates.end()) {
                peer->second.Update(update);
                if (matchesName(peer->second)) SetEvent(scan->found.get());
            }
        });
        const auto removed = watcher.Removed(winrt::auto_revoke, [scan](auto const&, const auto& update) {
            std::lock_guard lock(scan->mutex);
            scan->candidates.erase(update.Id());
        });
        const auto stopped = watcher.Stopped(winrt::auto_revoke, [scan](auto const&, auto const&) {
            std::lock_guard lock(scan->mutex);
            scan->watcherStopped = true;
            SetEvent(scan->found.get());
        });
        std::stop_callback cancelScan(stop, [scan] { SetEvent(scan->found.get()); });
        publisher.Start();
        watcher.Start();
        wait_dispatching(scan->found.get(), 12'000);
        phase(L"direct_discovery_ms");
        DeviceInformation target{nullptr};
        bool ambiguous{}, unexpectedlyStopped{};
        std::optional<WiFiDirectError> radioFailure;
        {
            std::lock_guard lock(scan->mutex);
            radioFailure = scan->radioFailure;
            unexpectedlyStopped = scan->watcherStopped;
            for (const auto& [id, peer] : scan->candidates) {
                if (!matchesName(peer)) continue;
                if (target) { ambiguous = true; break; }
                target = peer;
            }
        }
        const auto watcherStatus = watcher.Status();
        if (watcherStatus == DeviceWatcherStatus::Started || watcherStatus == DeviceWatcherStatus::EnumerationCompleted)
            watcher.Stop();
        if (stop.stop_requested()) return retry;
        if (radioFailure) throw Error{error_message(*radioFailure)};
        if (unexpectedlyStopped || watcherStatus == DeviceWatcherStatus::Aborted)
            throw Error{L"Windows Wi-Fi Direct 기기 검색이 중단되었습니다."};
        if (ambiguous) throw Error{L"Windows Wi-Fi Direct 검색에서 이름이 같은 기기를 여러 대 찾았습니다."};
        if (!target) throw Error{L"Windows Wi-Fi Direct 검색에서 상대 PC를 찾지 못했습니다."};
        const auto pairing = target.Pairing();
        if (!pairing.IsPaired()) {
            const auto custom = pairing.Custom();
            const auto requested = custom.PairingRequested(winrt::auto_revoke, [stop](auto const&, auto const& args) {
                if (!stop.stop_requested() && args.PairingKind() == DevicePairingKinds::ConfirmOnly) args.Accept();
            });
            auto pending = custom.PairAsync(DevicePairingKinds::ConfirmOnly);
            const bool paired = wait_for_operation(pending, stop, 12s);
            phase(L"direct_pairing_ms");
            if (!paired) return retry;
            const auto result = pending.GetResults().Status();
            if (result == DevicePairingResultStatus::ConnectionRejected || result == DevicePairingResultStatus::PairingCanceled ||
                result == DevicePairingResultStatus::AccessDenied || result == DevicePairingResultStatus::RejectedByHandler ||
                result == DevicePairingResultStatus::AuthenticationNotAllowed) return refused;
            if (result != DevicePairingResultStatus::Paired && result != DevicePairingResultStatus::AlreadyPaired)
                throw Error{L"Windows Wi-Fi Direct 페어링 결과: " + std::to_wstring(static_cast<int>(result))};
        }
        if (stop.stop_requested()) return retry;
        WiFiDirectConnectionParameters parameters;
        parameters.GroupOwnerIntent(0);
        parameters.PreferredPairingProcedure(WiFiDirectPairingProcedure::Invitation);
        parameters.PreferenceOrderedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
        auto opening = WiFiDirectDevice::FromIdAsync(target.Id(), parameters);
        const bool joined = wait_for_operation(opening, stop, 12s);
        phase(L"direct_join_ms");
        if (!joined) return retry;
        auto device = opening.GetResults();
        if (!device) throw Error{L"Windows에서 상대 PC의 Wi-Fi Direct 그룹에 가입하지 못했습니다."};
        DirectConnection connection(device);
        struct ConnectionEvents {
            std::mutex mutex;
            std::condition_variable_any changed;
            bool disconnected{};
            bool addressesChanged{};
            HANDLE watcher{};
            ~ConnectionEvents() { if (watcher) CancelMibChangeNotify2(watcher); }
            static void CALLBACK address_changed(void* context, MIB_UNICASTIPADDRESS_ROW*, MIB_NOTIFICATION_TYPE) {
                auto& self = *static_cast<ConnectionEvents*>(context);
                std::lock_guard lock(self.mutex);
                self.addressesChanged = true;
                self.changed.notify_all();
            }
        };
        const auto events = std::make_shared<ConnectionEvents>();
        connection.status = device.ConnectionStatusChanged(winrt::auto_revoke, [events](auto const& peer, auto const&) {
            try {
                if (peer.ConnectionStatus() != WiFiDirectConnectionStatus::Disconnected) return;
            } catch (const winrt::hresult_error&) {}
            std::lock_guard lock(events->mutex);
            events->disconnected = true;
            events->changed.notify_all();
        });
        NotifyUnicastIpAddressChange(AF_INET, ConnectionEvents::address_changed, events.get(), FALSE, &events->watcher);
        const auto find_address = [&]() -> std::wstring {
            for (const auto& endpoint : device.GetConnectionEndpointPairs()) {
                const auto address = endpoint.RemoteHostName().CanonicalName();
                IN_ADDR ipv4{};
                if (InetPtonW(AF_INET, address.c_str(), &ipv4) == 1) return std::wstring(address);
            }
            return {};
        };
        const auto deadline = std::chrono::steady_clock::now() + 8s;
        while (!stop.stop_requested() && device.ConnectionStatus() == WiFiDirectConnectionStatus::Connected) {
            if (auto address = find_address(); !address.empty()) {
                if (stop.stop_requested()) break;
                phase(L"direct_address_ms");
                connected(address);
                std::unique_lock lock(events->mutex);
                events->changed.wait(lock, stop, [&] { return events->disconnected; });
                return retry;
            }
            std::unique_lock lock(events->mutex);
            if (!events->changed.wait_until(lock, stop, deadline, [&] {
                    return events->disconnected || events->addressesChanged;
                }) || events->disconnected) break;
            events->addressesChanged = false;
        }
        phase(L"direct_address_ms");
    } catch (const winrt::hresult_error& error) {
        if (error.code() == HRESULT_FROM_WIN32(ERROR_CANCELLED) || error.code() == E_ACCESSDENIED) return refused;
        throw Error{L"Wi-Fi Direct: " + std::wstring(error.message())};
    }
    return retry;
}

}
