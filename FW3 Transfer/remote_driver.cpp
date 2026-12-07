#include "remote_driver.hpp"
#include "transfer.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <setupapi.h>
#include <newdev.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devguid.h>

#include <array>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <optional>

namespace fw3::transfer::remote {
namespace {

constexpr wchar_t hardwareId[] = L"Root\\MttVDD";
constexpr wchar_t stateKey[] = L"SOFTWARE\\FW3\\Transfer\\RemoteDisplay";
constexpr wchar_t vendorKey[] = L"SOFTWARE\\MikeTheTech\\VirtualDisplayDriver";
constexpr wchar_t configValue[] = L"VDDPATH";
constexpr wchar_t ownedName[] = L"FW3 Transfer Virtual Display";
constexpr wchar_t ownedDevice[] = L"DeviceInstance";
constexpr wchar_t ownedInf[] = L"PublishedInf";
constexpr wchar_t ownedConfig[] = L"ConfigPath";
constexpr wchar_t appliedConfig[] = L"AppliedConfigHash";

[[noreturn]] void error(std::wstring_view description, DWORD result = GetLastError()) {
    throw Error{std::wstring(description) + L" (" + std::to_wstring(result) + L")"};
}

struct RegistryKey {
    HKEY handle{};
    ~RegistryKey() { if (handle) RegCloseKey(handle); }
};

struct Devices {
    HDEVINFO handle;
    explicit Devices(HDEVINFO set) : handle(set) {
        if (set == INVALID_HANDLE_VALUE) error(L"디스플레이 장치를 열 수 없습니다.");
    }
    ~Devices() { SetupDiDestroyDeviceInfoList(handle); }
};

std::wstring get_setting(const wchar_t* key, const wchar_t* name) {
    std::array<wchar_t, 1024> value{};
    DWORD size = sizeof(value);
    const LONG result = RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                                     nullptr, value.data(), &size);
    if (result == ERROR_FILE_NOT_FOUND) return {};
    if (result != ERROR_SUCCESS) error(L"가상 디스플레이 설정을 읽을 수 없습니다.", result);
    return value.data();
}

void set_setting(const wchar_t* path, const wchar_t* name, const std::wstring& value) {
    RegistryKey key;
    auto result = RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                                  nullptr, &key.handle, nullptr);
    if (result == ERROR_SUCCESS)
        result = RegSetValueExW(key.handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                               static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    if (result != ERROR_SUCCESS) error(L"가상 디스플레이 설정을 저장할 수 없습니다. 관리자 권한을 확인하세요.", result);
}

void delete_setting(const wchar_t* path, const wchar_t* name) {
    RegistryKey key;
    auto result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key.handle);
    if (result == ERROR_SUCCESS) result = RegDeleteValueW(key.handle, name);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND)
        error(L"가상 디스플레이 설정을 정리할 수 없습니다.", result);
}

bool equals(const wchar_t* a, const wchar_t* b) {
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

bool is_vdd(HDEVINFO devices, SP_DEVINFO_DATA& device) {
    std::array<wchar_t, 512> ids{};
    DWORD type{};
    if (!SetupDiGetDeviceRegistryPropertyW(devices, &device, SPDRP_HARDWAREID, &type,
            reinterpret_cast<BYTE*>(ids.data()), sizeof(ids) - sizeof(wchar_t), nullptr) || type != REG_MULTI_SZ)
        return false;
    for (const auto* id = ids.data(); *id; id += std::wcslen(id) + 1) {
        if (equals(id, hardwareId) || equals(id, L"MttVDD")) return true;
    }
    return false;
}

std::wstring instance_id(HDEVINFO devices, SP_DEVINFO_DATA& device) {
    std::array<wchar_t, MAX_DEVICE_ID_LEN> value{};
    if (!SetupDiGetDeviceInstanceIdW(devices, &device, value.data(), static_cast<DWORD>(value.size()), nullptr))
        error(L"가상 디스플레이 장치 ID를 읽을 수 없습니다.");
    return value.data();
}

enum class Driver { missing, ours, existing };

Driver find_driver() {
    const auto recorded = get_setting(stateKey, ownedDevice);
    const Devices devices(SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, nullptr, nullptr, DIGCF_PRESENT));
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA device{sizeof(device), {}, 0, 0};
        if (!SetupDiEnumDeviceInfo(devices.handle, index, &device)) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) error(L"디스플레이 장치를 열거할 수 없습니다.");
            return Driver::missing;
        }
        if (!is_vdd(devices.handle, device)) continue;
        if (instance_id(devices.handle, device) == recorded)
            return Driver::ours;
        return Driver::existing;
    }
}

fs::path driver_folder() {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) error(L"FW3 Transfer 설치 경로를 확인할 수 없습니다.");
    path.resize(length);
    return fs::path(path).parent_path() / L"RemoteDisplay";
}

std::wstring config_hash(const fs::path& directory) {
    std::ifstream input(directory / L"vdd_settings.xml", std::ios::binary);
    if (!input) throw Error{L"가상 디스플레이 설정 파일을 열 수 없습니다."};
    const std::string content{std::istreambuf_iterator<char>(input), {}};
    if (content.empty()) throw Error{L"가상 디스플레이 설정 파일이 비어 있습니다."};
    std::array<BYTE, 32> digest{};
    DWORD size = static_cast<DWORD>(digest.size());
    if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr,
                               reinterpret_cast<const BYTE*>(content.data()), static_cast<DWORD>(content.size()),
                               digest.data(), &size) || size != digest.size())
        error(L"가상 디스플레이 설정을 검증할 수 없습니다.");
    constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring hash;
    hash.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        hash += hex[byte >> 4];
        hash += hex[byte & 15];
    }
    return hash;
}

// Device operations must not overlap with another elevated setup or uninstall.
struct InstallLock {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Global\\FW3TransferRemoteDisplaySetup");
    InstallLock() {
        if (!mutex) error(L"가상 디스플레이 설치 잠금을 열 수 없습니다.");
        const auto result = WaitForSingleObject(mutex, 5000);
        if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED) return;
        CloseHandle(mutex);
        error(L"다른 가상 디스플레이 설치가 진행 중입니다.", result);
    }
    ~InstallLock() { ReleaseMutex(mutex); CloseHandle(mutex); }
};

void remove_device(const std::wstring& id) {
    if (id.empty()) return;
    const Devices devices(SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_DISPLAY, nullptr));
    SP_DEVINFO_DATA device{sizeof(device), {}, 0, 0};
    if (!SetupDiOpenDeviceInfoW(devices.handle, id.c_str(), nullptr, 0, &device)) {
        if (GetLastError() == ERROR_NO_SUCH_DEVINST) return;
        error(L"설치한 가상 디스플레이를 찾을 수 없습니다.");
    }
    if (!is_vdd(devices.handle, device))
        error(L"기록된 장치가 FW3 Transfer 가상 디스플레이와 일치하지 않습니다.", ERROR_INVALID_DATA);
    BOOL reboot{};
    if (!DiUninstallDevice(nullptr, devices.handle, &device, 0, &reboot))
        error(L"가상 디스플레이를 제거할 수 없습니다.");
}

void clear_install() {
    const auto id = get_setting(stateKey, ownedDevice);
    const auto inf = get_setting(stateKey, ownedInf);
    const auto config = get_setting(stateKey, ownedConfig);
    remove_device(id);
    delete_setting(stateKey, ownedDevice);

    if (!inf.empty() && !SetupUninstallOEMInfW(inf.c_str(), 0, nullptr)) {
        const auto result = GetLastError();
        if (result != ERROR_FILE_NOT_FOUND && result != ERROR_INF_IN_USE_BY_DEVICES)
            error(L"FW3 Transfer용 드라이버 패키지를 정리할 수 없습니다.", result);
    }
    delete_setting(stateKey, ownedInf);
    if (!config.empty() && get_setting(vendorKey, configValue) == config)
        delete_setting(vendorKey, configValue);
    delete_setting(stateKey, ownedConfig);
    delete_setting(stateKey, appliedConfig);
    const auto result = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, stateKey, KEY_WOW64_64KEY, 0);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND)
        error(L"가상 디스플레이 설치 기록을 정리할 수 없습니다.", result);
}

void create_device(const std::wstring& published) {
    const Devices devices(SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_DISPLAY, nullptr));
    SP_DEVINFO_DATA device{sizeof(device), {}, 0, 0};
    if (!SetupDiCreateDeviceInfoW(devices.handle, L"MttVDD", &GUID_DEVCLASS_DISPLAY, ownedName,
                                 nullptr, DICD_GENERATE_ID, &device))
        error(L"가상 디스플레이 장치를 만들 수 없습니다.");
    constexpr wchar_t ids[] = L"Root\\MttVDD\0";
    if (!SetupDiSetDeviceRegistryPropertyW(devices.handle, &device, SPDRP_HARDWAREID,
            reinterpret_cast<const BYTE*>(ids), sizeof(ids)) ||
        !SetupDiCallClassInstaller(DIF_REGISTERDEVICE, devices.handle, &device))
        error(L"가상 디스플레이 장치를 등록할 수 없습니다.");
    try {
        set_setting(stateKey, ownedDevice, instance_id(devices.handle, device));
    } catch (...) {
        BOOL reboot{};
        DiUninstallDevice(nullptr, devices.handle, &device, 0, &reboot);
        throw;
    }
    SP_DEVINSTALL_PARAMS_W install{sizeof(install)};
    if (!SetupDiGetDeviceInstallParamsW(devices.handle, &device, &install))
        error(L"가상 디스플레이 설치 옵션을 읽을 수 없습니다.");
    install.Flags |= DI_ENUMSINGLEINF | DI_QUIETINSTALL;
    if (wcscpy_s(install.DriverPath, published.c_str()) ||
        !SetupDiSetDeviceInstallParamsW(devices.handle, &device, &install) ||
        !SetupDiBuildDriverInfoList(devices.handle, &device, SPDIT_COMPATDRIVER))
        error(L"서명된 가상 디스플레이 드라이버를 선택할 수 없습니다.");
    SP_DRVINFO_DATA_W driver{sizeof(driver)};
    if (!SetupDiEnumDriverInfoW(devices.handle, &device, SPDIT_COMPATDRIVER, 0, &driver))
        error(L"가상 디스플레이 장치에 맞는 드라이버가 없습니다.");
    BOOL reboot{};
    if (!DiInstallDevice(nullptr, devices.handle, &device, &driver, 0, &reboot))
        error(L"서명된 가상 디스플레이 드라이버를 설치할 수 없습니다.");
    if (reboot) throw Error{L"가상 디스플레이를 활성화하려면 Windows를 다시 시작해야 합니다."};
}

void refresh_owned_driver() {
    if (find_driver() != Driver::ours) return;
    const auto directory = driver_folder();
    const auto config = get_setting(stateKey, ownedConfig);
    if (config != directory.native() || get_setting(vendorKey, configValue) != config) return;
    const auto hash = config_hash(directory);
    if (get_setting(stateKey, appliedConfig) == hash) return;

    const Devices devices(SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_DISPLAY, nullptr));
    SP_DEVINFO_DATA device{sizeof(device), {}, 0, 0};
    const auto id = get_setting(stateKey, ownedDevice);
    if (!SetupDiOpenDeviceInfoW(devices.handle, id.c_str(), nullptr, 0, &device) ||
        !is_vdd(devices.handle, device))
        error(L"FW3 Transfer 가상 디스플레이를 찾을 수 없습니다.");
    SP_DEVINSTALL_PARAMS_W options{sizeof(options)};
    if (!SetupDiGetDeviceInstallParamsW(devices.handle, &device, &options))
        error(L"가상 디스플레이 재시작 옵션을 읽을 수 없습니다.");
    options.Flags |= DI_QUIETINSTALL;
    SP_PROPCHANGE_PARAMS restart{{sizeof(SP_CLASSINSTALL_HEADER), DIF_PROPERTYCHANGE}, DICS_PROPCHANGE,
                                 DICS_FLAG_GLOBAL, 0};
    if (!SetupDiSetDeviceInstallParamsW(devices.handle, &device, &options) ||
        !SetupDiSetClassInstallParamsW(devices.handle, &device, &restart.ClassInstallHeader, sizeof(restart)) ||
        !SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, devices.handle, &device) ||
        !SetupDiGetDeviceInstallParamsW(devices.handle, &device, &options))
        error(L"가상 디스플레이를 재시작할 수 없습니다.");
    if (options.Flags & (DI_NEEDRESTART | DI_NEEDREBOOT))
        throw Error{L"가상 디스플레이의 새 해상도를 적용하려면 Windows를 다시 시작해야 합니다."};
    set_setting(stateKey, appliedConfig, hash);
}

} // namespace

std::wstring driver_status() {
    switch (find_driver()) {
    case Driver::ours: return L"fw3-managed";
    case Driver::existing: return L"existing";
    default: return L"absent";
    }
}

std::wstring managed_driver_instance() {
    return get_setting(stateKey, ownedDevice);
}

void install_driver() {
    const InstallLock lock;
    if (find_driver() != Driver::missing) {
        refresh_owned_driver();
        return;
    }
    const auto directory = driver_folder();
    const auto inf = directory / L"MttVDD.inf";
    if (!fs::is_regular_file(inf) || !fs::is_regular_file(directory / L"vdd_settings.xml"))
        throw Error{L"FW3 Transfer 설치본에 가상 디스플레이 드라이버 패키지가 없습니다."};
    clear_install();
    try {
        const bool ownsConfig = get_setting(vendorKey, configValue).empty();
        if (ownsConfig) {
            set_setting(stateKey, ownedConfig, directory.native());
            set_setting(vendorKey, configValue, directory.native());
        }
        std::array<wchar_t, MAX_PATH> published{};
        wchar_t* component{};
        const BOOL staged = SetupCopyOEMInfW(inf.c_str(), nullptr, SPOST_PATH, SP_COPY_NOOVERWRITE,
            published.data(), static_cast<DWORD>(published.size()), nullptr, &component);
        if (!staged && GetLastError() != ERROR_FILE_EXISTS)
            error(L"서명된 가상 디스플레이 패키지를 등록할 수 없습니다.");
        if (!*published.data() || !component) error(L"가상 디스플레이 INF 등록 경로가 없습니다.", ERROR_INVALID_DATA);
        if (staged) set_setting(stateKey, ownedInf, component);
        create_device(published.data());
        if (ownsConfig) set_setting(stateKey, appliedConfig, config_hash(directory));
    } catch (...) {
        try { clear_install(); } catch (...) {}
        throw;
    }
}

void refresh_driver() {
    const InstallLock lock;
    refresh_owned_driver();
}

void remove_driver() {
    const InstallLock lock;
    clear_install();
}

} // namespace fw3::transfer::remote
