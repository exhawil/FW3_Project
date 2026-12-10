#include "remote_display.hpp"
#include "remote_driver.hpp"
#include "transfer.hpp"

#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include <array>
#include <algorithm>
#include <cwchar>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fw3::transfer::remote {
namespace {

bool is_virtual_adapter(const LUID& luid, std::wstring_view instanceFilter = {}) {
    DISPLAYCONFIG_ADAPTER_NAME adapter{};
    adapter.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADAPTER_NAME;
    adapter.header.size = sizeof(adapter);
    adapter.header.adapterId = luid;
    if (DisplayConfigGetDeviceInfo(&adapter.header) != ERROR_SUCCESS) return false;
    std::array<wchar_t, MAX_DEVICE_ID_LEN> instance{};
    ULONG size = sizeof(instance);
    DEVPROPTYPE type{};
    if (CM_Get_Device_Interface_PropertyW(adapter.adapterDevicePath, &DEVPKEY_Device_InstanceId, &type,
            reinterpret_cast<PBYTE>(instance.data()), &size, 0) != CR_SUCCESS || type != DEVPROP_TYPE_STRING)
        return false;
    if (!instanceFilter.empty() && CompareStringOrdinal(instance.data(), -1, instanceFilter.data(),
            static_cast<int>(instanceFilter.size()), TRUE) != CSTR_EQUAL) return false;
    DEVINST device{};
    if (CM_Locate_DevNodeW(&device, instance.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return false;
    std::array<wchar_t, 1024> ids{};
    size = sizeof(ids) - sizeof(wchar_t);
    if (CM_Get_DevNode_PropertyW(device, &DEVPKEY_Device_HardwareIds, &type,
            reinterpret_cast<PBYTE>(ids.data()), &size, 0) != CR_SUCCESS || type != DEVPROP_TYPE_STRING_LIST)
        return false;
    for (auto id = ids.data(); *id; id += std::wcslen(id) + 1) {
        if (CompareStringOrdinal(id, -1, L"MttVDD", -1, TRUE) == CSTR_EQUAL ||
            CompareStringOrdinal(id, -1, L"Root\\MttVDD", -1, TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}

struct Topology {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
};

struct DisplayTarget {
    LUID adapter{};
    UINT32 id{};

    [[nodiscard]] bool matches(const DISPLAYCONFIG_PATH_INFO& path) const {
        return id == path.targetInfo.id && adapter.HighPart == path.targetInfo.adapterId.HighPart &&
            adapter.LowPart == path.targetInfo.adapterId.LowPart;
    }
};

DisplayTarget target_of(const DISPLAYCONFIG_PATH_INFO& path) {
    return {path.targetInfo.adapterId, path.targetInfo.id};
}

struct DisplayRestore {
    DisplayTarget virtualDisplay;
    DisplayTarget primary;
    std::optional<LONG> scale;
    std::optional<Topology> original;
};

// Windows uses a relative scale index for per-monitor Settings. These device-info
// requests are not in the public SDK. Check the returned bounds before using them.
struct DpiScaleQuery {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    LONG minimum{}, current{}, maximum{};
};

LONG set_dpi_index(const DISPLAYCONFIG_PATH_INFO& path, LONG relative) {
    struct Request { DISPLAYCONFIG_DEVICE_INFO_HEADER header; LONG value; };
    Request request{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-4), sizeof(Request),
                     path.sourceInfo.adapterId, path.sourceInfo.id}, relative};
    return DisplayConfigSetDeviceInfo(&request.header);
}

DpiScaleQuery dpi_indices(const DISPLAYCONFIG_PATH_INFO& path) {
    DpiScaleQuery query{{static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3), sizeof(DpiScaleQuery),
                         path.sourceInfo.adapterId, path.sourceInfo.id}};
    const auto status = DisplayConfigGetDeviceInfo(&query.header);
    constexpr LONG maximumIndex = 11;
    if (status != ERROR_SUCCESS || query.minimum > 0 || query.minimum < -maximumIndex ||
        query.maximum < 0 || query.maximum > maximumIndex || query.maximum - query.minimum > maximumIndex ||
        query.current < query.minimum || query.current > query.maximum)
        throw Error{L"Windows에서 가상 모니터의 배율 범위를 읽을 수 없습니다."};
    return query;
}

class DisplayLease {
public:
    DisplayLease() {
        mutex_ = CreateMutexW(nullptr, FALSE, L"Local\\FW3TransferVirtualDisplay");
        if (!mutex_) return;
        const auto result = WaitForSingleObject(mutex_, 0);
        acquired = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~DisplayLease() {
        if (acquired) ReleaseMutex(mutex_);
        if (mutex_) CloseHandle(mutex_);
    }
    bool acquired{};

private:
    HANDLE mutex_{};
};

Topology query_topology(UINT32 selection = QDC_ONLY_ACTIVE_PATHS) {
    const auto flags = selection | QDC_VIRTUAL_MODE_AWARE;
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount{}, modeCount{};
        if (GetDisplayConfigBufferSizes(flags, &pathCount, &modeCount) != ERROR_SUCCESS)
            break;
        Topology topology;
        topology.paths.resize(pathCount);
        topology.modes.resize(modeCount);
        const auto status = QueryDisplayConfig(flags, &pathCount, topology.paths.data(), &modeCount,
                                               topology.modes.data(), nullptr);
        if (status == ERROR_INSUFFICIENT_BUFFER) continue;
        if (status != ERROR_SUCCESS) break;
        topology.paths.resize(pathCount);
        topology.modes.resize(modeCount);
        return topology;
    }
    throw std::runtime_error("Cannot query the active Windows display configuration");
}

bool same_target(const DISPLAYCONFIG_PATH_INFO& a, const DISPLAYCONFIG_PATH_INFO& b) {
    return target_of(a).matches(b);
}

const DISPLAYCONFIG_PATH_INFO* find_virtual(const Topology& topology, bool activeOnly = true) {
    const DISPLAYCONFIG_PATH_INFO* match{};
    for (const auto& path : topology.paths) {
        if ((activeOnly && !(path.flags & DISPLAYCONFIG_PATH_ACTIVE)) ||
            !path.targetInfo.targetAvailable || !is_virtual_adapter(path.targetInfo.adapterId)) continue;
        if (match && !same_target(*match, path)) throw std::runtime_error("More than one virtual display was found");
        if (!match) match = &path;
    }
    return match;
}

std::wstring display_name(const DISPLAYCONFIG_PATH_INFO& path) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof(source);
    source.header.adapterId = path.sourceInfo.adapterId;
    source.header.id = path.sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS)
        throw std::runtime_error("Cannot determine the virtual display name");
    return source.viewGdiDeviceName;
}

const DISPLAYCONFIG_SOURCE_MODE* source_mode(const Topology& topology, const DISPLAYCONFIG_PATH_INFO& path) {
    const auto index = (path.flags & DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE)
        ? static_cast<UINT32>(path.sourceInfo.sourceModeInfoIdx) : path.sourceInfo.modeInfoIdx;
    const auto matches = [&](const DISPLAYCONFIG_MODE_INFO& mode) {
        return mode.infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE && mode.id == path.sourceInfo.id &&
            mode.adapterId.HighPart == path.sourceInfo.adapterId.HighPart &&
            mode.adapterId.LowPart == path.sourceInfo.adapterId.LowPart;
    };
    if (index < topology.modes.size() && matches(topology.modes[index])) return &topology.modes[index].sourceMode;
    if (!(path.flags & DISPLAYCONFIG_PATH_ACTIVE)) return nullptr;
    // Some active paths returned by the virtual-aware query encode an index that does not match their path flags.
    const auto mode = std::ranges::find_if(topology.modes, matches);
    return mode == topology.modes.end() ? nullptr : &mode->sourceMode;
}

bool overlap(const DISPLAYCONFIG_SOURCE_MODE& a, const DISPLAYCONFIG_SOURCE_MODE& b) {
    return a.position.x < b.position.x + static_cast<LONG>(b.width) &&
           b.position.x < a.position.x + static_cast<LONG>(a.width) &&
           a.position.y < b.position.y + static_cast<LONG>(b.height) &&
           b.position.y < a.position.y + static_cast<LONG>(a.height);
}

bool isolated(const Topology& topology, const DISPLAYCONFIG_PATH_INFO& selected) {
    const auto mode = source_mode(topology, selected);
    if (!mode) return false;
    return std::ranges::none_of(topology.paths, [&](const auto& path) {
        if (same_target(path, selected)) return false;
        const auto other = source_mode(topology, path);
        return other && overlap(*mode, *other);
    });
}

bool at_origin(const DISPLAYCONFIG_SOURCE_MODE* mode) {
    return mode && mode->position.x == 0 && mode->position.y == 0;
}

LONG apply_topology(Topology& topology, UINT32 operation) {
    return SetDisplayConfig(static_cast<UINT32>(topology.paths.size()), topology.paths.data(),
                            static_cast<UINT32>(topology.modes.size()), topology.modes.data(),
                            operation | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VIRTUAL_MODE_AWARE);
}

void set_primary(Topology& topology, POINTL position, bool save = false) {
    for (auto& entry : topology.modes) {
        if (entry.infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) continue;
        entry.sourceMode.position.x -= position.x;
        entry.sourceMode.position.y -= position.y;
    }
    const auto validation = apply_topology(topology, SDC_VALIDATE);
    if (validation != ERROR_SUCCESS)
        throw std::runtime_error("Windows rejected the temporary primary display (" + std::to_string(validation) + ")");
    const auto result = apply_topology(topology, save ? SDC_APPLY | SDC_SAVE_TO_DATABASE : SDC_APPLY);
    if (result != ERROR_SUCCESS)
        throw std::runtime_error("Cannot set the temporary primary display (" + std::to_string(result) + ")");
}

// The caller owns the display lease. Save the physical layout so the inactive
// virtual target remains available for the next session without extending the desktop.
std::optional<bool> park_owned_display(Topology& topology, std::wstring_view instance) {
    if (instance.empty()) return {};
    const auto owned = [&](const auto& path) { return is_virtual_adapter(path.targetInfo.adapterId, instance); };
    if (std::ranges::none_of(topology.paths, owned)) return {};
    const auto physical = [&](const auto& path) {
        return source_mode(topology, path) && !is_virtual_adapter(path.targetInfo.adapterId);
    };
    auto primary = std::ranges::find_if(topology.paths, [&](const auto& path) {
        return at_origin(source_mode(topology, path)) && physical(path);
    });
    if (primary == topology.paths.end()) primary = std::ranges::find_if(topology.paths, physical);
    if (primary == topology.paths.end()) return false;
    const auto position = source_mode(topology, *primary)->position;
    std::erase_if(topology.paths, owned);
    set_primary(topology, position, true);
    return true;
}

bool same_display_layout(const Topology& previous, const Topology& current,
                         const DISPLAYCONFIG_PATH_INFO* excluded = nullptr, POINTL shift = {});

void detach_virtual_display(const DisplayRestore& restore) {
    auto current = query_topology();
    const auto matchesVirtual = [&](const auto& path) { return restore.virtualDisplay.matches(path); };
    const auto selected = std::ranges::find_if(current.paths, matchesVirtual);
    if (selected != current.paths.end() && restore.scale)
        (void)set_dpi_index(*selected, *restore.scale);
    if (restore.original) {
        if (same_display_layout(*restore.original, current)) return;
        auto original = *restore.original;
        if (apply_topology(original, SDC_VALIDATE) == ERROR_SUCCESS &&
            apply_topology(original, SDC_APPLY) == ERROR_SUCCESS &&
            same_display_layout(*restore.original, query_topology()))
            return;
        // An unplugged monitor or a reboot can invalidate the original path IDs.
        // The temporary layout was never saved to the system display database.
        const auto status = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_USE_DATABASE_CURRENT);
        if (status != ERROR_SUCCESS) throw std::runtime_error("Cannot restore the saved physical display layout");
        const auto restored = query_topology();
        if (std::ranges::none_of(restored.paths, [&](const auto& path) {
                return at_origin(source_mode(restored, path)) && !is_virtual_adapter(path.targetInfo.adapterId);
            }))
            throw std::runtime_error("No physical primary display returned after recovery");
        if (std::ranges::none_of(restore.original->paths, matchesVirtual) &&
            std::ranges::any_of(restored.paths, matchesVirtual))
            throw std::runtime_error("The temporary virtual display remains active after recovery");
        return;
    }
    if (selected == current.paths.end()) return;
    std::erase_if(current.paths, matchesVirtual);
    if (current.paths.empty()) throw std::runtime_error("No physical display remains available for recovery");

    // Keep a physical primary selected during the session. Otherwise restore the original one.
    auto primary = std::ranges::find_if(current.paths, [&](const auto& path) {
        return at_origin(source_mode(current, path));
    });
    if (primary == current.paths.end()) primary = std::ranges::find_if(current.paths, [&](const auto& path) {
        return restore.primary.matches(path) && source_mode(current, path);
    });
    if (primary == current.paths.end()) primary = std::ranges::find_if(current.paths, [&](const auto& path) {
        return source_mode(current, path) != nullptr;
    });
    if (primary == current.paths.end()) throw std::runtime_error("Cannot find the physical display for recovery");
    const auto expected = target_of(*primary);
    set_primary(current, source_mode(current, *primary)->position);

    const auto after = query_topology();
    const auto restored = std::ranges::find_if(after.paths, [&](const auto& path) { return expected.matches(path); });
    if (restored == after.paths.end() || !at_origin(source_mode(after, *restored)) ||
        std::ranges::any_of(after.paths, [&](const auto& path) { return restore.virtualDisplay.matches(path); }))
        throw std::runtime_error("The physical display configuration did not return");
}

std::filesystem::path display_journal(const std::filesystem::path& folder) {
    return folder.empty() ? std::filesystem::path{} : folder / L"remote-display-restore.txt";
}

void save_display_restore(const std::filesystem::path& journal, const DisplayRestore& restore) {
    if (journal.empty()) return;
    std::ostringstream record;
    record << (restore.original ? "FW3DisplayRestore3\n" : restore.scale ? "FW3DisplayRestore2\n" : "FW3DisplayRestore1\n");
    for (const auto target : {restore.virtualDisplay, restore.primary})
        record << target.adapter.HighPart << ' ' << target.adapter.LowPart << ' ' << target.id << '\n';
    if (restore.original) {
        const auto& topology = *restore.original;
        record << restore.scale.value_or(12) << ' ' << topology.paths.size() << ' ' << topology.modes.size() << '\n';
        record.write(reinterpret_cast<const char*>(topology.paths.data()),
                     static_cast<std::streamsize>(topology.paths.size() * sizeof(DISPLAYCONFIG_PATH_INFO)));
        record.write(reinterpret_cast<const char*>(topology.modes.data()),
                     static_cast<std::streamsize>(topology.modes.size() * sizeof(DISPLAYCONFIG_MODE_INFO)));
    } else if (restore.scale) record << *restore.scale << '\n';
    write_durable_setting(journal, record.str());
}

DisplayRestore read_display_restore(std::istream& file) {
    std::string header;
    DisplayRestore restore{};
    file >> header;
    for (auto* target : {&restore.virtualDisplay, &restore.primary})
        file >> target->adapter.HighPart >> target->adapter.LowPart >> target->id;
    if (header == "FW3DisplayRestore2" || header == "FW3DisplayRestore3") {
        LONG relative{};
        file >> relative;
        if (relative >= -11 && relative <= 11) restore.scale = relative;
        else if (relative != 12 || header != "FW3DisplayRestore3")
            throw std::runtime_error("Invalid virtual display scale recovery value");
    }
    if (header == "FW3DisplayRestore3") {
        std::size_t paths{}, modes{};
        file >> paths >> modes;
        if (file.get() != '\n' || !paths || paths > 128 || !modes || modes > 512)
            throw std::runtime_error("Invalid display topology recovery record");
        auto& topology = restore.original.emplace();
        topology.paths.resize(paths);
        topology.modes.resize(modes);
        file.read(reinterpret_cast<char*>(topology.paths.data()), static_cast<std::streamsize>(paths * sizeof(DISPLAYCONFIG_PATH_INFO)));
        file.read(reinterpret_cast<char*>(topology.modes.data()), static_cast<std::streamsize>(modes * sizeof(DISPLAYCONFIG_MODE_INFO)));
    }
    if (!file || (header != "FW3DisplayRestore1" && header != "FW3DisplayRestore2" && header != "FW3DisplayRestore3"))
        throw std::runtime_error("Cannot read the physical display recovery record");
    return restore;
}

void recover_display_journal(const std::filesystem::path& journal) {
    if (journal.empty() || !std::filesystem::exists(journal)) return;
    std::ifstream file(journal, std::ios::binary);
    const auto restore = read_display_restore(file);
    file.close();
    detach_virtual_display(restore);
    std::filesystem::remove(journal);
}

bool same_display_layout(const Topology& previous, const Topology& current,
                         const DISPLAYCONFIG_PATH_INFO* excluded, POINTL shift) {
    const auto excluded_target = [&](const auto& path) { return excluded && same_target(path, *excluded); };
    const auto count = [&](const Topology& topology) {
        return std::ranges::count_if(topology.paths, [&](const auto& path) { return !excluded_target(path); });
    };
    if (count(previous) != count(current)) return false;
    return std::ranges::all_of(previous.paths, [&](const auto& original) {
        if (excluded_target(original)) return true;
        const auto it = std::ranges::find_if(current.paths, [&](const auto& path) { return same_target(path, original); });
        const auto was = source_mode(previous, original);
        const auto now = it != current.paths.end() ? source_mode(current, *it) : nullptr;
        if (!was || !now) return false;
        const auto oldRate = original.targetInfo.refreshRate;
        const auto newRate = it->targetInfo.refreshRate;
        const bool sameRate = oldRate.Denominator && newRate.Denominator
            ? std::uint64_t(oldRate.Numerator) * newRate.Denominator == std::uint64_t(newRate.Numerator) * oldRate.Denominator
            : oldRate.Numerator == newRate.Numerator && oldRate.Denominator == newRate.Denominator;
        return was->position.x == now->position.x + shift.x &&
               was->position.y == now->position.y + shift.y &&
               was->width == now->width && was->height == now->height &&
               original.targetInfo.rotation == it->targetInfo.rotation && sameRate;
    });
}

void extend_virtual(Topology original, DISPLAYCONFIG_PATH_INFO selected, DisplaySize size) {
    POINTL position{};
    bool foundPhysical = false;
    for (const auto& path : original.paths) {
        if (same_target(path, selected)) continue;
        if (const auto mode = source_mode(original, path)) {
            const auto right = mode->position.x + static_cast<LONG>(mode->width);
            if (!foundPhysical || right > position.x) position = {right, mode->position.y};
            foundPhysical = true;
        }
    }
    if (!foundPhysical) throw std::runtime_error("Cannot extend the virtual display beside a physical monitor");
    auto path = std::ranges::find_if(original.paths, [&](const auto& old) { return same_target(old, selected); });
    if (path != original.paths.end()) original.paths.erase(path);
    DISPLAYCONFIG_MODE_INFO mode{};
    mode.infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
    mode.adapterId = selected.sourceInfo.adapterId;
    mode.id = selected.sourceInfo.id;
    mode.sourceMode = {size.width, size.height, DISPLAYCONFIG_PIXELFORMAT_32BPP, position};
    const auto index = static_cast<UINT32>(original.modes.size());
    original.modes.push_back(mode);
    if (selected.flags & DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE) {
        selected.sourceInfo.cloneGroupId = DISPLAYCONFIG_PATH_CLONE_GROUP_INVALID;
        selected.sourceInfo.sourceModeInfoIdx = static_cast<UINT16>(index);
        selected.targetInfo.desktopModeInfoIdx = DISPLAYCONFIG_PATH_DESKTOP_IMAGE_IDX_INVALID;
        selected.targetInfo.targetModeInfoIdx = DISPLAYCONFIG_PATH_TARGET_MODE_IDX_INVALID;
    } else {
        selected.sourceInfo.modeInfoIdx = index;
        selected.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
    }
    selected.flags |= DISPLAYCONFIG_PATH_ACTIVE;
    selected.targetInfo.rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
    selected.targetInfo.scaling = DISPLAYCONFIG_SCALING_IDENTITY;
    selected.targetInfo.refreshRate = {60, 1};
    selected.targetInfo.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
    original.paths.push_back(selected);
    const auto validation = apply_topology(original, SDC_VALIDATE);
    if (validation != ERROR_SUCCESS)
        throw std::runtime_error("Windows rejected the temporary extended display configuration (" +
                                 std::to_string(validation) + ")");
    const auto result = apply_topology(original, SDC_APPLY);
    if (result != ERROR_SUCCESS)
        throw std::runtime_error("Cannot extend the virtual display (" + std::to_string(result) + ")");
}

struct MonitorSearch {
    const std::wstring& name;
    HMONITOR handle{};

    static BOOL CALLBACK visit(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
        auto& search = *reinterpret_cast<MonitorSearch*>(data);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info) || search.name != info.szDevice) return TRUE;
        search.handle = monitor;
        return FALSE;
    }
};

DEVMODEW current_mode(const std::wstring& name) {
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsW(name.c_str(), ENUM_CURRENT_SETTINGS, &mode))
        throw std::runtime_error("Cannot read the active virtual display mode");
    return mode;
}

bool same_mode(const DEVMODEW& a, const DEVMODEW& b) {
    return a.dmPelsWidth == b.dmPelsWidth && a.dmPelsHeight == b.dmPelsHeight &&
           a.dmDisplayFrequency == b.dmDisplayFrequency && a.dmDisplayOrientation == b.dmDisplayOrientation;
}

} // namespace

struct VirtualDisplayMode::State {
    DisplayLease lease;
    std::filesystem::path journal;
    std::optional<DisplayRestore> restore;
    std::wstring name;
    unsigned scale{};

    ~State() {
        try {
            if (!restore) return;
            detach_virtual_display(*restore);
            if (!journal.empty()) std::filesystem::remove(journal);
        } catch (...) {
            // Keep the recovery record for the host GUI or the next launch.
        }
    }
};

VirtualDisplayMode::VirtualDisplayMode(DisplaySize receiverSize, const std::filesystem::path& recoveryFolder,
                                       unsigned requestedScale, bool singleDisplay, bool makePrimary)
    : state_(std::make_unique<State>()) {
    if (!receiverSize.width || !receiverSize.height || receiverSize.width > 3840 ||
        receiverSize.height > (requestedScale ? 3840u : 2160u) ||
        receiverSize.width % 2 || receiverSize.height % 2)
        throw std::invalid_argument("Invalid virtual display resolution");
    auto& state = *state_;
    if (!state.lease.acquired) throw std::runtime_error("Another session owns the virtual display");
    state.journal = display_journal(recoveryFolder);
    recover_display_journal(state.journal);
    auto before = query_topology();
    if (park_owned_display(before, managed_driver_instance()).value_or(false)) before = query_topology();
    const auto active = find_virtual(before);
    const auto available = active ? Topology{} : query_topology(QDC_ALL_PATHS);
    const auto candidate = active ? active : find_virtual(available, false);
    if (!candidate) throw std::runtime_error("No MttVDD virtual display is available");
    const auto selected = *candidate;
    auto oldPrimary = std::ranges::find_if(before.paths, [&](const auto& path) {
        return !same_target(path, selected) && at_origin(source_mode(before, path));
    });
    if (oldPrimary == before.paths.end()) oldPrimary = std::ranges::find_if(before.paths, [&](const auto& path) {
        return !same_target(path, selected) && source_mode(before, path);
    });
    if (oldPrimary == before.paths.end())
        throw std::runtime_error("No physical display is available for virtual display recovery");
    if (singleDisplay && state.journal.empty()) throw Error{L"단독 화면의 물리 모니터 복구 기록을 만들 수 없습니다."};
    DisplayRestore restore{target_of(selected), target_of(*oldPrimary), {}, {}};
    if (singleDisplay) restore.original = before;
    save_display_restore(state.journal, restore);
    state.restore = restore;

    if (active && isolated(before, *active)) state.name = display_name(*active);
    else {
        extend_virtual(before, selected, receiverSize);
        const auto after = query_topology();
        const auto virtualPath = find_virtual(after);
        if (!virtualPath || !isolated(after, *virtualPath) || !same_display_layout(before, after, &selected))
            throw std::runtime_error("The virtual display could not be extended independently");
        state.name = display_name(*virtualPath);
    }
    const auto original = current_mode(state.name);
    auto session = original;
    session.dmPelsWidth = receiverSize.width;
    session.dmPelsHeight = receiverSize.height;
    session.dmDisplayFrequency = 60;
    session.dmDisplayOrientation = DMDO_DEFAULT;
    session.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION;
    if (!same_mode(original, session)) {
        if (ChangeDisplaySettingsExW(state.name.c_str(), &session, nullptr, CDS_TEST, nullptr) != DISP_CHANGE_SUCCESSFUL)
            throw std::runtime_error("Virtual display does not offer the receiver's resolution at 60 Hz");
        if (ChangeDisplaySettingsExW(state.name.c_str(), &session, nullptr, CDS_FULLSCREEN, nullptr) != DISP_CHANGE_SUCCESSFUL)
            throw std::runtime_error("Cannot switch virtual display to the receiver's resolution");
    }

    auto current = query_topology();
    const auto virtualPath = find_virtual(current);
    const auto mode = virtualPath ? source_mode(current, *virtualPath) : nullptr;
    if (!mode || !isolated(current, *virtualPath))
        throw std::runtime_error("The virtual display is no longer independent");
    if ((makePrimary || singleDisplay) && !at_origin(mode)) {
        const auto shift = mode->position;
        set_primary(current, shift);
        const auto after = query_topology();
        const auto primary = find_virtual(after);
        if (!primary || !at_origin(source_mode(after, *primary)) || !isolated(after, *primary) ||
            !same_display_layout(before, after, &selected, shift))
            throw std::runtime_error("The virtual display could not become primary");
        state.name = display_name(*primary);
    }
    if (requestedScale) {
        const auto topology = query_topology();
        const auto path = find_virtual(topology);
        if (!path || !state.restore->virtualDisplay.matches(*path) || !isolated(topology, *path))
            throw Error{L"배율을 적용할 가상 모니터를 찾을 수 없습니다."};
        constexpr unsigned percentages[]{100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};
        const auto query = dpi_indices(*path);
        LONG best = query.minimum;
        for (LONG relative = query.minimum; relative <= query.maximum; ++relative) {
            const auto value = percentages[relative - query.minimum];
            const auto nearest = percentages[best - query.minimum];
            if (std::abs(static_cast<int>(value) - static_cast<int>(requestedScale)) <=
                std::abs(static_cast<int>(nearest) - static_cast<int>(requestedScale))) best = relative;
        }
        if (best != query.current) {
            state.restore->scale = query.current;
            save_display_restore(state.journal, *state.restore);
            const auto result = set_dpi_index(*path, best);
            if (result != ERROR_SUCCESS)
                throw Error{L"가상 모니터 배율을 적용할 수 없습니다. (" + std::to_wstring(result) + L")"};
        }
        const auto applied = dpi_indices(*path);
        state.scale = percentages[applied.current - applied.minimum];
        if (state.scale > 300) throw Error{L"Windows에서 요청한 가상 모니터 배율 범위를 적용하지 못했습니다."};
    }
    if (singleDisplay) {
        auto topology = query_topology();
        std::erase_if(topology.paths, [&](const auto& path) { return !restore.virtualDisplay.matches(path); });
        if (topology.paths.size() != 1 || !at_origin(source_mode(topology, topology.paths.front())) ||
            apply_topology(topology, SDC_VALIDATE) != ERROR_SUCCESS || apply_topology(topology, SDC_APPLY) != ERROR_SUCCESS)
            throw Error{L"가상 모니터만 활성화할 수 없습니다."};
        const auto activeOnly = query_topology();
        if (activeOnly.paths.size() != 1 || !restore.virtualDisplay.matches(activeOnly.paths.front()))
            throw Error{L"Windows가 단독 가상 화면에 진입하지 못했습니다."};
    }
}

unsigned VirtualDisplayMode::scale() const noexcept { return state_->scale; }

bool restore_remote_display(const std::filesystem::path& recoveryFolder) noexcept {
    try {
        const auto journal = display_journal(recoveryFolder);
        if (journal.empty() || !std::filesystem::exists(journal)) return true;
        DisplayLease lease;
        if (!lease.acquired) return false;
        recover_display_journal(journal);
        return !std::filesystem::exists(journal);
    } catch (...) {}
    return false;
}

bool park_remote_display() noexcept {
    try {
        const auto instance = managed_driver_instance();
        if (instance.empty()) return true;
        DisplayLease lease;
        if (!lease.acquired) return false;
        auto topology = query_topology();
        return park_owned_display(topology, instance).value_or(true);
    } catch (...) { return false; }
}

std::vector<ActiveDisplay> active_display_layout() {
    const auto topology = query_topology();
    std::vector<ActiveDisplay> layout;
    layout.reserve(topology.paths.size());
    for (const auto& path : topology.paths) {
        const auto mode = source_mode(topology, path);
        if (!mode) throw std::runtime_error("Cannot read an active display's position");
        const auto target = target_of(path);
        auto key = std::to_wstring(target.adapter.HighPart) + L":" + std::to_wstring(target.adapter.LowPart) +
                   L":" + std::to_wstring(target.id);
        layout.push_back({std::move(key), display_name(path), mode->position.x, mode->position.y,
                          mode->width, mode->height, at_origin(mode), is_virtual_adapter(target.adapter)});
    }
    std::ranges::sort(layout, {}, &ActiveDisplay::target);
    return layout;
}

VirtualDisplayMode::~VirtualDisplayMode() = default;

HMONITOR VirtualDisplayMode::monitor() const {
    MonitorSearch search{state_->name};
    EnumDisplayMonitors(nullptr, nullptr, MonitorSearch::visit, reinterpret_cast<LPARAM>(&search));
    if (!search.handle) throw std::runtime_error("The virtual display is no longer active");
    return search.handle;
}

} // namespace fw3::transfer::remote
