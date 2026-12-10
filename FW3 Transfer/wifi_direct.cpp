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
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Devices.WiFiDirect.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>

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
    std::stop_source connections;
    std::deque<WiFiDirectConnectionRequest> requests;
    WiFiDirectAdvertisementPublisherStatus status{WiFiDirectAdvertisementPublisherStatus::Created};
    WiFiDirectError error{WiFiDirectError::Success};
    bool closing{}, peerChanged{};

    void publication_changed(WiFiDirectAdvertisementPublisherStatus next, WiFiDirectError failure) {
        {
            std::lock_guard lock(mutex);
            status = next;
            error = failure;
        }
        if (next == WiFiDirectAdvertisementPublisherStatus::Aborted ||
            next == WiFiDirectAdvertisementPublisherStatus::Stopped) connections.request_stop();
        SetEvent(changed.get());
    }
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

struct ConnectionEvents {
    std::mutex mutex;
    std::condition_variable_any changed;
    bool disconnected{}, addressesChanged{};
    HANDLE watcher{};
    std::shared_ptr<std::atomic_bool> addressActive;
    IN_ADDR localAddress{};
    NET_LUID localInterface{};
    ~ConnectionEvents() { if (watcher) CancelMibChangeNotify2(watcher); }
    void invalidate_address() const noexcept { if (addressActive) addressActive->store(false); }
    void disconnect() {
        std::lock_guard lock(mutex);
        disconnected = true;
        invalidate_address();
        changed.notify_all();
    }
    static void CALLBACK address_changed(void* context, MIB_UNICASTIPADDRESS_ROW* row, MIB_NOTIFICATION_TYPE notice) {
        auto& self = *static_cast<ConnectionEvents*>(context);
        std::lock_guard lock(self.mutex);
        if (row && self.localInterface.Value && self.addressActive && self.addressActive->load() &&
            row->InterfaceLuid.Value != self.localInterface.Value) return;
        if (notice == MibDeleteInstance && row && row->Address.si_family == AF_INET &&
            self.localAddress.s_addr == row->Address.Ipv4.sin_addr.s_addr) self.invalidate_address();
        self.addressesChanged = true;
        self.changed.notify_all();
    }
};

struct ResolvedEndpoint {
    WifiDirectEndpoint endpoint;
    IN_ADDR localAddress;
    NET_LUID localInterface;
};

template<class Connected, class Find, class Notify>
void watch_addresses(ConnectionEvents& events, std::stop_token stop, Connected connected, Find find, Notify notify) {
    using Clock = std::chrono::steady_clock;
    std::optional<Clock::time_point> addressDeadline{Clock::now() + 8s};
    std::optional<WifiDirectEndpoint> current;
    struct EndRoute {
        ConnectionEvents& events;
        ~EndRoute() {
            std::lock_guard lock(events.mutex);
            events.invalidate_address();
        }
    } end{events};
    const std::stop_callback cancel(stop, [&] { events.disconnect(); });
    while (!stop.stop_requested() && connected()) {
        {
            std::lock_guard lock(events.mutex);
            if (events.disconnected) break;
            if (!addressDeadline && current && !current->usable()) addressDeadline = Clock::now() + 8s;
            if (addressDeadline && Clock::now() >= *addressDeadline) break;
            events.addressesChanged = false;
        }
        auto address = find();
        auto endpoint = address ? std::optional(std::move(address->endpoint)) : std::nullopt;
        bool updated{};
        {
            std::lock_guard lock(events.mutex);
            if (events.disconnected) break;
            if (events.addressesChanged) continue;
            const bool interfaceChanged = address && address->localInterface.Value != events.localInterface.Value;
            if (endpoint != current || interfaceChanged || (current && !current->usable())) {
                events.invalidate_address();
                events.localAddress = {};
                events.localInterface = {};
                if (endpoint) {
                    events.addressActive = std::make_shared<std::atomic_bool>(true);
                    endpoint->active = events.addressActive;
                    events.localAddress = address->localAddress;
                    events.localInterface = address->localInterface;
                    addressDeadline.reset();
                } else {
                    events.addressActive.reset();
                    if (!addressDeadline) addressDeadline = Clock::now() + 8s;
                }
                current = std::move(endpoint);
                updated = true;
            }
        }
        if (updated && !stop.stop_requested() && (!current || current->usable())) notify(current);
        std::unique_lock lock(events.mutex);
        const auto changed = [&] { return events.disconnected || events.addressesChanged; };
        const bool woke = addressDeadline ? events.changed.wait_until(lock, stop, *addressDeadline, changed) :
            events.changed.wait(lock, stop, changed);
        if (!woke || events.disconnected) break;
    }
}

const MIB_UNICASTIPADDRESS_ROW* usable_address_row(const MIB_UNICASTIPADDRESS_TABLE& table, IN_ADDR address,
                                                 NET_LUID adapter) {
    const MIB_UNICASTIPADDRESS_ROW* found = nullptr;
    for (ULONG index = 0; index < table.NumEntries; ++index) {
        const auto& row = table.Table[index];
        if (row.Address.si_family != AF_INET || row.Address.Ipv4.sin_addr.s_addr != address.s_addr ||
            (row.DadState != IpDadStatePreferred && row.DadState != IpDadStateDeprecated)) continue;
        if (adapter.Value) {
            if (row.InterfaceLuid.Value == adapter.Value) return &row;
        } else {
            if (found) return nullptr;
            found = &row;
        }
    }
    return found;
}

NET_LUID endpoint_interface(const winrt::Windows::Networking::HostName& host) {
    NET_LUID luid{};
    try {
        if (const auto info = host.IPInformation()) {
            if (const auto adapter = info.NetworkAdapter()) {
                const GUID id = adapter.NetworkAdapterId();
                if (ConvertInterfaceGuidToLuid(&id, &luid) != NO_ERROR) return {};
            }
        }
    } catch (const winrt::hresult_error&) { return {}; }
    return luid;
}

bool stop_advertisement(const WiFiDirectAdvertisementPublisher& publisher) noexcept {
    try {
        publisher.Stop();
        return true;
    } catch (const winrt::hresult_error&) { return false; }
}

std::wstring error_message(WiFiDirectError error) {
    switch (error) {
    case WiFiDirectError::RadioNotAvailable: return L"Wi-Fi radio is unavailable.";
    case WiFiDirectError::ResourceInUse: return L"The Wi-Fi Direct radio resource is in use.";
    default: return L"Wi-Fi Direct advertisement stopped.";
    }
}

HRESULT wait_dispatching(HANDLE event, DWORD timeout) {
    DWORD signalled{};
    return CoWaitForMultipleHandles(COWAIT_DISPATCH_CALLS | COWAIT_DISPATCH_WINDOW_MESSAGES,
                                    timeout, 1, &event, &signalled);
}

void wait_for_publication_stop(HostEvents& events, std::chrono::milliseconds timeout) {
    using Status = WiFiDirectAdvertisementPublisherStatus;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        {
            std::lock_guard lock(events.mutex);
            if (events.status == Status::Stopped || events.status == Status::Aborted) return;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining <= 0ms || FAILED(wait_dispatching(events.changed.get(), static_cast<DWORD>(remaining.count()))))
            return;
    }
}

template<class Inspect>
void wait_for_discovery(HANDLE changed, std::mutex& mutex, std::stop_token stop,
                        std::chrono::milliseconds timeout, Inspect inspect) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + timeout;
    const std::stop_callback cancel(stop, [changed] { SetEvent(changed); });
    for (;;) {
        {
            std::lock_guard lock(mutex);
            ResetEvent(changed);
            if (stop.stop_requested() || inspect()) return;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (remaining <= 0ms) return;
        const auto result = wait_dispatching(changed, static_cast<DWORD>(remaining.count()));
        if (result == RPC_S_CALLPENDING) return;
        winrt::check_hresult(result);
    }
}

template<typename Operation>
void close_abandoned_result(const Operation& operation) noexcept {
    if constexpr (std::is_same_v<decltype(operation.GetResults()), WiFiDirectDevice>) {
        try {
            if (operation.Status() == winrt::Windows::Foundation::AsyncStatus::Completed) {
                if (auto device = operation.GetResults()) device.Close();
            }
        } catch (const winrt::hresult_error&) {}
    }
}

enum class OperationPhase { waiting, completed, abandoned };

struct OperationCompletion {
    winrt::handle done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::atomic<OperationPhase> phase{OperationPhase::waiting};
};

template<typename Operation>
bool wait_for_operation(const Operation& operation, std::stop_token stop, std::chrono::seconds timeout = 45s) {
    const auto completion = std::make_shared<OperationCompletion>();
    if (!completion->done) winrt::throw_last_error();
    operation.Completed([completion](auto const& finished, auto) {
        if (completion->phase.exchange(OperationPhase::completed) == OperationPhase::abandoned)
            close_abandoned_result(finished);
        SetEvent(completion->done.get());
    });
    std::stop_callback wake(stop, [&] { SetEvent(completion->done.get()); });
    const auto result = wait_dispatching(completion->done.get(), static_cast<DWORD>(timeout.count() * 1000));
    if (SUCCEEDED(result) && !stop.stop_requested()) return true;
    // Exactly one side closes a device if Windows completes the join after it was abandoned.
    if (completion->phase.exchange(OperationPhase::abandoned) == OperationPhase::completed)
        close_abandoned_result(operation);
    else try { operation.Cancel(); } catch (const winrt::hresult_error&) {}
    if (result != RPC_S_CALLPENDING) winrt::check_hresult(result);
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
    const auto connectionStop = events->connections.get_token();
    std::stop_callback wake(stop, [&] {
        events->connections.request_stop();
        SetEvent(events->changed.get());
    });
    const auto status = publisher.StatusChanged(winrt::auto_revoke, [events](auto const&, auto const& update) {
        events->publication_changed(update.Status(), update.Error());
    });
    auto requests = listener.ConnectionRequested(winrt::auto_revoke, [events, connectionStop](auto const&, auto const& args) {
        try {
            auto request = args.GetConnectionRequest();
            {
                std::lock_guard lock(events->mutex);
                if (!connectionStop.stop_requested() && !events->closing && events->requests.size() < 8) {
                    events->requests.push_back(std::move(request));
                    SetEvent(events->changed.get());
                    return;
                }
            }
            close_request(request);
        } catch (const winrt::hresult_error&) {}
    });

    std::map<winrt::hstring, DirectConnection> peers;
    bool publicationRequested{};
    const auto shutdown = [&] {
        std::deque<WiFiDirectConnectionRequest> pending;
        {
            std::lock_guard lock(events->mutex);
            events->closing = true;
            pending.swap(events->requests);
        }
        requests.revoke();
        const bool stopping = stop_advertisement(publisher);
        for (const auto& request : pending) close_request(request);
        peers.clear();
        if (publicationRequested && stopping) wait_for_publication_stop(*events, 1s);
    };

    if (stop.stop_requested()) {
        shutdown();
        return;
    }
    try {
        try {
            publisher.Start();
            publicationRequested = true;
        } catch (const winrt::hresult_error& failure) {
            throw Error{L"Wi-Fi Direct 그룹 시작: " + std::wstring(failure.message())};
        }
        {
            const auto deadline = std::chrono::steady_clock::now() + 15s;
            std::unique_lock lock(events->mutex);
            while (events->status == WiFiDirectAdvertisementPublisherStatus::Created && !stop.stop_requested()) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
                if (remaining <= 0ms) break;
                lock.unlock();
                const auto result = wait_dispatching(events->changed.get(), static_cast<DWORD>(remaining.count()));
                if (result != RPC_S_CALLPENDING) winrt::check_hresult(result);
                lock.lock();
                if (result == RPC_S_CALLPENDING) break;
            }
            if (!stop.stop_requested() && events->status != WiFiDirectAdvertisementPublisherStatus::Started)
                throw Error{events->status == WiFiDirectAdvertisementPublisherStatus::Created
                    ? L"Wi-Fi Direct did not start within 15 seconds." : error_message(events->error)};
        }
        if (!connectionStop.stop_requested() && callbacks.started) callbacks.started(name, wide(key), {});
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
                    winrt::check_hresult(wait_dispatching(events->changed.get(), INFINITE));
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
            if (!request || connectionStop.stop_requested()) continue;
            try {
                const auto info = request.DeviceInformation();
                if (peers.size() < 8 && !peers.contains(info.Id())) {
                    const WiFiDirectConnectionParameters parameters;
                    parameters.GroupOwnerIntent(14);
                    parameters.PreferredPairingProcedure(WiFiDirectPairingProcedure::GroupOwnerNegotiation);
                    parameters.PreferenceOrderedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
                    if (auto pairing = info.Pairing(); pairing && !pairing.IsPaired() && pairing.CanPair()) {
                        const auto custom = pairing.Custom();
                        const auto confirm = custom.PairingRequested(winrt::auto_revoke, [connectionStop](auto const&, auto const& args) {
                            if (!connectionStop.stop_requested() && args.PairingKind() == DevicePairingKinds::ConfirmOnly) args.Accept();
                        });
                        const auto kinds = WiFiDirectConnectionParameters::GetDevicePairingKinds(WiFiDirectConfigurationMethod::PushButton);
                        auto pairingWork = custom.PairAsync(kinds, DevicePairingProtectionLevel::Default, parameters);
                        if (!wait_for_operation(pairingWork, connectionStop)) {
                            if (!connectionStop.stop_requested() && callbacks.connectionError)
                                callbacks.connectionError(L"Wi-Fi Direct pairing timed out.");
                            continue;
                        }
                        const auto result = pairingWork.GetResults().Status();
                        if (result != DevicePairingResultStatus::Paired && result != DevicePairingResultStatus::AlreadyPaired) {
                            if (!connectionStop.stop_requested() && callbacks.connectionError)
                                callbacks.connectionError(L"Wi-Fi Direct pairing status: " + std::to_wstring(static_cast<int>(result)));
                            continue;
                        }
                    }
                    if (!connectionStop.stop_requested()) {
                        auto pending = WiFiDirectDevice::FromIdAsync(info.Id());
                        if (wait_for_operation(pending, connectionStop)) {
                            if (auto peer = pending.GetResults()) {
                                DirectConnection connection(peer);
                                if (connectionStop.stop_requested()) continue;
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
                if (!connectionStop.stop_requested() && callbacks.connectionError)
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
    const std::function<void(const std::optional<WifiDirectEndpoint>&)>& addressChanged,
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
        DeviceInformation target{nullptr};
        bool ambiguous{}, unexpectedlyStopped{};
        std::optional<WiFiDirectError> radioFailure;
        DeviceWatcherStatus watcherStatus{};
        {
            const auto selector = WiFiDirectDevice::GetDeviceSelector(WiFiDirectDeviceSelectorType::AssociationEndpoint);
            constexpr auto presenceProperty = L"System.Devices.Aep.IsPresent";
            auto watcher = DeviceInformation::CreateWatcher(selector, {presenceProperty},
                                                            DeviceInformationKind::AssociationEndpoint);
            struct Scan {
                std::mutex mutex;
                winrt::handle found{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
                std::map<winrt::hstring, DeviceInformation> candidates;
                std::optional<WiFiDirectError> radioFailure;
                bool initialEnumerationCompleted{};
                bool watcherStopped{};
            };
            const auto scan = std::make_shared<Scan>();
            if (!scan->found) winrt::throw_last_error();
            const auto matchesTarget = [name = std::wstring(deviceName)](const DeviceInformation& peer) {
                const auto label = peer.Name();
                if (CompareStringOrdinal(label.data(), static_cast<int>(label.size()), name.data(),
                                         static_cast<int>(name.size()), TRUE) != CSTR_EQUAL) return false;
                const auto properties = peer.Properties();
                return properties.HasKey(presenceProperty) &&
                       winrt::unbox_value_or(properties.Lookup(presenceProperty), false);
            };
            const auto publisherStatus = publisher.StatusChanged(winrt::auto_revoke, [scan](auto const&, const auto& status) {
                if (status.Status() != WiFiDirectAdvertisementPublisherStatus::Aborted) return;
                std::lock_guard lock(scan->mutex);
                scan->radioFailure = status.Error();
                SetEvent(scan->found.get());
            });
            const auto added = watcher.Added(winrt::auto_revoke, [scan, matchesTarget](auto const&, const auto& peer) {
                std::lock_guard lock(scan->mutex);
                scan->candidates.insert_or_assign(peer.Id(), peer);
                if (scan->initialEnumerationCompleted && matchesTarget(peer)) SetEvent(scan->found.get());
            });
            const auto updated = watcher.Updated(winrt::auto_revoke, [scan, matchesTarget](auto const&, const auto& update) {
                std::lock_guard lock(scan->mutex);
                if (const auto peer = scan->candidates.find(update.Id()); peer != scan->candidates.end()) {
                    peer->second.Update(update);
                    if (scan->initialEnumerationCompleted && matchesTarget(peer->second)) SetEvent(scan->found.get());
                }
            });
            const auto removed = watcher.Removed(winrt::auto_revoke, [scan](auto const&, const auto& update) {
                std::lock_guard lock(scan->mutex);
                scan->candidates.erase(update.Id());
            });
            const auto enumerated = watcher.EnumerationCompleted(winrt::auto_revoke, [scan](auto const&, auto const&) {
                std::lock_guard lock(scan->mutex);
                scan->initialEnumerationCompleted = true;
                SetEvent(scan->found.get());
            });
            const auto stopped = watcher.Stopped(winrt::auto_revoke, [scan](auto const&, auto const&) {
                std::lock_guard lock(scan->mutex);
                scan->watcherStopped = true;
                SetEvent(scan->found.get());
            });
            struct Watching {
                const DeviceWatcher& watcher;
                bool active{};
                void stop() {
                    if (!active) return;
                    const auto status = watcher.Status();
                    if (status == DeviceWatcherStatus::Started || status == DeviceWatcherStatus::EnumerationCompleted)
                        watcher.Stop();
                    active = false;
                }
                ~Watching() { try { stop(); } catch (const winrt::hresult_error&) {} }
            } discovery{watcher};
            if (stop.stop_requested()) return retry;
            publisher.Start();
            if (stop.stop_requested()) return retry;
            watcher.Start();
            discovery.active = true;
            wait_for_discovery(scan->found.get(), scan->mutex, stop, 12s, [&] {
                radioFailure = scan->radioFailure;
                unexpectedlyStopped = scan->watcherStopped;
                if (radioFailure || unexpectedlyStopped) return true;
                if (!scan->initialEnumerationCompleted) return false;
                for (const auto& [id, peer] : scan->candidates) {
                    if (!matchesTarget(peer)) continue;
                    if (target) { ambiguous = true; break; }
                    target = peer;
                }
                return static_cast<bool>(target);
            });
            watcherStatus = watcher.Status();
            discovery.stop();
        }
        phase(L"direct_discovery_ms");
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
        const auto events = std::make_shared<ConnectionEvents>();
        connection.status = device.ConnectionStatusChanged(winrt::auto_revoke, [events](auto const& peer, auto const&) {
            try {
                if (peer.ConnectionStatus() != WiFiDirectConnectionStatus::Disconnected) return;
            } catch (const winrt::hresult_error&) {}
            events->disconnect();
        });
        if (NotifyUnicastIpAddressChange(AF_INET, ConnectionEvents::address_changed, events.get(), FALSE,
                                        &events->watcher) != NO_ERROR)
            throw Error{L"Wi-Fi Direct 주소 변경 알림을 등록할 수 없습니다."};
        const auto find_address = [&]() -> std::optional<ResolvedEndpoint> {
            std::unique_ptr<MIB_UNICASTIPADDRESS_TABLE, decltype(&FreeMibTable)> table(nullptr, FreeMibTable);
            for (const auto& endpoint : device.GetConnectionEndpointPairs()) {
                const auto localHost = endpoint.LocalHostName();
                const auto local = localHost.CanonicalName();
                const auto remote = endpoint.RemoteHostName().CanonicalName();
                IN_ADDR localIp{}, remoteIp{};
                if (InetPtonW(AF_INET, local.c_str(), &localIp) != 1 || InetPtonW(AF_INET, remote.c_str(), &remoteIp) != 1)
                    continue;
                if (!table) {
                    PMIB_UNICASTIPADDRESS_TABLE rows{};
                    if (GetUnicastIpAddressTable(AF_INET, &rows) != NO_ERROR) return {};
                    table.reset(rows);
                }
                if (const auto* row = usable_address_row(*table, localIp, endpoint_interface(localHost)))
                    return ResolvedEndpoint{{std::wstring(local), std::wstring(remote), {}, row->InterfaceIndex},
                                            localIp, row->InterfaceLuid};
            }
            return {};
        };
        bool addressReported = false;
        watch_addresses(*events, stop,
            [&] { return device.ConnectionStatus() == WiFiDirectConnectionStatus::Connected; },
            find_address, [&](const auto& endpoint) {
                if (endpoint && !addressReported) {
                    phase(L"direct_address_ms");
                    addressReported = true;
                }
                addressChanged(endpoint);
            });
        if (!addressReported) phase(L"direct_address_ms");
    } catch (const winrt::hresult_error& error) {
        if (error.code() == HRESULT_FROM_WIN32(ERROR_CANCELLED) || error.code() == E_ACCESSDENIED) return refused;
        throw Error{L"Wi-Fi Direct: " + std::wstring(error.message())};
    }
    return retry;
}

}
