#include "wifi_direct.hpp"
#include "wifi_direct_advertisement.hpp"
#include "transfer.hpp"
#include "remote_channel.hpp"

#include <windows.h>
#include <ws2tcpip.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Networking.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Devices.WiFiDirect.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>

namespace fw3::transfer {
namespace {

using namespace winrt::Windows::Devices::WiFiDirect;
using namespace winrt::Windows::Devices::Enumeration;
using namespace std::chrono_literals;

struct Apartment {
    Apartment() { winrt::init_apartment(); }
    ~Apartment() { winrt::uninit_apartment(); }
};

struct HostEvents {
    std::mutex mutex;
    std::condition_variable_any changed;
    std::deque<WiFiDirectConnectionRequest> requests;
    WiFiDirectAdvertisementPublisherStatus status{WiFiDirectAdvertisementPublisherStatus::Created};
    WiFiDirectError error{WiFiDirectError::Success};
    bool closing{}, peerChanged{};
};

void close_request(const WiFiDirectConnectionRequest& request) noexcept {
    try { request.Close(); } catch (const winrt::hresult_error&) {}
}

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

template<typename Operation>
bool wait_for_operation(const Operation& operation, std::stop_token stop, std::chrono::seconds timeout = 45s) {
    struct Completion {
        std::mutex mutex;
        std::condition_variable_any changed;
        bool finished{};
    };
    const auto result = std::make_shared<Completion>();
    operation.Completed([result](auto const&, auto) {
        std::lock_guard lock(result->mutex);
        result->finished = true;
        result->changed.notify_all();
    });
    {
        std::unique_lock lock(result->mutex);
        if (result->changed.wait_for(lock, stop, timeout, [&] { return result->finished; })) return !stop.stop_requested();
    }
    operation.Cancel();
    return false;
}

bool serve_group(std::stop_token stop, const WifiDirectHostCallbacks& callbacks, bool named) {
    WiFiDirectAdvertisementPublisher publisher;
    const auto advertisement = publisher.Advertisement();
    advertisement.IsAutonomousGroupOwnerEnabled(true);
    advertisement.ListenStateDiscoverability(WiFiDirectAdvertisementListenStateDiscoverability::Normal);
    if (!named) advertisement.SupportedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
    const auto name = default_pc_name();
    constexpr std::wstring_view prefix = L"Direct_";
    std::wstring ssid = named ? std::wstring(prefix) : std::wstring{};
    for (size_t offset = 0; named && offset < name.size();) {
        const size_t length = IS_HIGH_SURROGATE(name[offset]) && offset + 1 < name.size() &&
            IS_LOW_SURROGATE(name[offset + 1]) ? 2 : 1;
        auto candidate = ssid + name.substr(offset, length);
        if (utf8(candidate).size() > 32) break;
        ssid = std::move(candidate);
        offset += length;
    }
    const auto key = remote::device_id(data_folder());
    const std::string payload = std::string(wifi_direct::marker) + key;
    winrt::Windows::Storage::Streams::DataWriter writer;
    writer.WriteBytes(wifi_direct::vendor);
    WiFiDirectInformationElement element;
    element.Oui(writer.DetachBuffer());
    element.OuiType(wifi_direct::type);
    writer.WriteBytes({reinterpret_cast<const std::uint8_t*>(payload.data()), static_cast<std::uint32_t>(payload.size())});
    element.Value(writer.DetachBuffer());
    advertisement.InformationElements().Append(element);
    WiFiDirectConnectionListener listener;
    const auto events = std::make_shared<HostEvents>();
    const auto status = publisher.StatusChanged(winrt::auto_revoke, [events](auto const&, auto const& update) {
        std::lock_guard lock(events->mutex);
        events->status = update.Status();
        events->error = update.Error();
        events->changed.notify_all();
    });
    const auto requests = listener.ConnectionRequested(winrt::auto_revoke, [events](auto const&, auto const& args) {
        try {
            auto request = args.GetConnectionRequest();
            {
                std::lock_guard lock(events->mutex);
                if (!events->closing && events->requests.size() < 8) {
                    events->requests.push_back(std::move(request));
                    events->changed.notify_all();
                    return;
                }
            }
            close_request(request);
        } catch (const winrt::hresult_error&) {}
    });

    if (named) {
        try {
            // Windows generates the password for the compatibility access point.
            const auto legacy = advertisement.LegacySettings();
            legacy.IsEnabled(true);
            legacy.Ssid(ssid);
        } catch (const winrt::hresult_error&) {
            return false;
        }
    }
    struct HostPeer {
        WiFiDirectDevice device;
        WiFiDirectDevice::ConnectionStatusChanged_revoker status;
    };
    std::map<winrt::hstring, HostPeer> peers;
    const auto shutdown = [&] {
        std::deque<WiFiDirectConnectionRequest> pending;
        {
            std::lock_guard lock(events->mutex);
            events->closing = true;
            pending.swap(events->requests);
        }
        for (const auto& request : pending) close_request(request);
        peers.clear();
        stop_advertisement(publisher);
    };
    try {
        publisher.Start();
    } catch (const winrt::hresult_error& failure) {
        shutdown();
        if (named) return false;
        throw Error{L"Wi-Fi Direct 그룹 시작: " + std::wstring(failure.message())};
    }
    {
        std::unique_lock lock(events->mutex);
        const bool changed = events->changed.wait_for(lock, stop, 15s, [&] {
            return events->status != WiFiDirectAdvertisementPublisherStatus::Created;
        });
        if (!stop.stop_requested() && (!changed || events->status != WiFiDirectAdvertisementPublisherStatus::Started)) {
            const auto error = events->error;
            lock.unlock();
            shutdown();
            if (named) return false;
            throw Error{changed ? error_message(error) : L"Wi-Fi Direct did not start within 15 seconds."};
        }
    }
    try {
        if (!stop.stop_requested() && callbacks.started) callbacks.started(name, wide(key), ssid);
        while (!stop.stop_requested()) {
            WiFiDirectConnectionRequest request{nullptr};
            {
                std::unique_lock lock(events->mutex);
                events->changed.wait(lock, stop, [&] {
                    return events->peerChanged || !events->requests.empty() ||
                        events->status != WiFiDirectAdvertisementPublisherStatus::Started;
                });
                if (stop.stop_requested()) break;
                if (events->status != WiFiDirectAdvertisementPublisherStatus::Started) throw Error{error_message(events->error)};
                events->peerChanged = false;
                if (!events->requests.empty()) {
                    request = std::move(events->requests.front());
                    events->requests.pop_front();
                }
            }
            std::erase_if(peers, [](auto const& peer) {
                return peer.second.device.ConnectionStatus() == WiFiDirectConnectionStatus::Disconnected;
            });
            if (!request) continue;
            struct RequestLifetime {
                const WiFiDirectConnectionRequest& request;
                ~RequestLifetime() { close_request(request); }
            } requestLifetime{request};
            try {
                const auto info = request.DeviceInformation();
                if (peers.size() < 8 && !peers.contains(info.Id())) {
                    if (auto pairing = info.Pairing(); !named && pairing && !pairing.IsPaired() && pairing.CanPair()) {
                        const auto custom = pairing.Custom();
                        const auto requested = custom.PairingRequested(winrt::auto_revoke, [](auto const&, auto const& args) {
                            if (args.PairingKind() == DevicePairingKinds::ConfirmOnly) args.Accept();
                        });
                        auto pending = custom.PairAsync(DevicePairingKinds::ConfirmOnly);
                        if (!wait_for_operation(pending, stop)) continue;
                        const auto result = pending.GetResults().Status();
                        if (result != DevicePairingResultStatus::Paired && result != DevicePairingResultStatus::AlreadyPaired) {
                            if (callbacks.connectionError)
                                callbacks.connectionError(L"Wi-Fi Direct pairing status: " +
                                    std::to_wstring(static_cast<int>(result)));
                            continue;
                        }
                    }
                    if (!stop.stop_requested()) {
                        auto pending = WiFiDirectDevice::FromIdAsync(info.Id());
                        if (wait_for_operation(pending, stop)) {
                            if (auto peer = pending.GetResults()) {
                                auto changed = peer.ConnectionStatusChanged(winrt::auto_revoke, [events](auto const&, auto const&) {
                                    std::lock_guard lock(events->mutex);
                                    events->peerChanged = true;
                                    events->changed.notify_all();
                                });
                                peers.emplace(info.Id(), HostPeer{peer, std::move(changed)});
                                if (peer.ConnectionStatus() == WiFiDirectConnectionStatus::Disconnected) {
                                    peers.erase(info.Id());
                                    continue;
                                }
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
    return true;
}

}

void run_wifi_direct_host(std::stop_token stop, const WifiDirectHostCallbacks& callbacks) {
    if (stop.stop_requested()) return;
    try {
        const Apartment apartment;
        if (!serve_group(stop, callbacks, true) && !stop.stop_requested()) {
            if (callbacks.connectionError)
                callbacks.connectionError(L"The custom SSID could not be started. Retrying with the Windows default name.");
            serve_group(stop, callbacks, false);
        }
    } catch (const winrt::hresult_error& failure) {
        throw Error{L"Wi-Fi Direct: " + std::wstring(failure.message())};
    }
}

WifiDirectClientResult run_wifi_direct_client(std::stop_token stop, std::wstring_view deviceName,
                                             const std::function<void(std::wstring_view)>& connected) {
    constexpr auto retry = WifiDirectClientResult::retry;
    constexpr auto refused = WifiDirectClientResult::refused;
    if (stop.stop_requested()) return retry;
    try {
        const Apartment apartment;
        auto scan = DeviceInformation::FindAllAsync(
            WiFiDirectDevice::GetDeviceSelector(WiFiDirectDeviceSelectorType::AssociationEndpoint));
        if (!wait_for_operation(scan, stop, 12s)) return retry;
        DeviceInformation target{nullptr};
        for (const auto& peer : scan.GetResults()) {
            const auto name = peer.Name();
            if (CompareStringOrdinal(name.data(), static_cast<int>(name.size()), deviceName.data(),
                                     static_cast<int>(deviceName.size()), TRUE) != CSTR_EQUAL) continue;
            if (target) return retry;
            target = peer;
        }
        if (!target || stop.stop_requested()) return retry;
        const auto pairing = target.Pairing();
        if (!pairing.IsPaired()) {
            const auto custom = pairing.Custom();
            const auto requested = custom.PairingRequested(winrt::auto_revoke, [](auto const&, auto const& args) {
                if (args.PairingKind() == DevicePairingKinds::ConfirmOnly) args.Accept();
            });
            auto pending = custom.PairAsync(DevicePairingKinds::ConfirmOnly);
            if (!wait_for_operation(pending, stop)) return retry;
            const auto result = pending.GetResults().Status();
            if (result == DevicePairingResultStatus::ConnectionRejected || result == DevicePairingResultStatus::PairingCanceled ||
                result == DevicePairingResultStatus::AccessDenied || result == DevicePairingResultStatus::RejectedByHandler ||
                result == DevicePairingResultStatus::AuthenticationNotAllowed) return refused;
            if (result != DevicePairingResultStatus::Paired && result != DevicePairingResultStatus::AlreadyPaired) return retry;
        }
        WiFiDirectConnectionParameters parameters;
        parameters.GroupOwnerIntent(0);
        parameters.PreferredPairingProcedure(WiFiDirectPairingProcedure::Invitation);
        parameters.PreferenceOrderedConfigurationMethods().Append(WiFiDirectConfigurationMethod::PushButton);
        auto opening = WiFiDirectDevice::FromIdAsync(target.Id(), parameters);
        if (!wait_for_operation(opening, stop)) return retry;
        auto device = opening.GetResults();
        if (!device) return retry;
        struct ConnectionEvents {
            std::mutex mutex;
            std::condition_variable_any changed;
            bool disconnected{};
        };
        const auto events = std::make_shared<ConnectionEvents>();
        const auto status = device.ConnectionStatusChanged(winrt::auto_revoke, [events](auto const& peer, auto const&) {
            try {
                if (peer.ConnectionStatus() != WiFiDirectConnectionStatus::Disconnected) return;
            } catch (const winrt::hresult_error&) {}
            std::lock_guard lock(events->mutex);
            events->disconnected = true;
            events->changed.notify_all();
        });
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
                connected(address);
                std::unique_lock lock(events->mutex);
                events->changed.wait(lock, stop, [&] { return events->disconnected; });
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) break;
            std::unique_lock lock(events->mutex);
            if (events->changed.wait_for(lock, stop, 250ms, [&] { return events->disconnected; })) break;
        }
        device.Close();
    } catch (const winrt::hresult_error& error) {
        if (error.code() == HRESULT_FROM_WIN32(ERROR_CANCELLED) || error.code() == E_ACCESSDENIED) return refused;
    }
    return retry;
}

}
