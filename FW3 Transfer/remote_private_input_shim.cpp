#include "remote_private_input.hpp"
#include <xinput.h>
#include <cstring>
#include <cwchar>

namespace {
using fw3::transfer::remote::PrivatePadState;
const PrivatePadState* pad{};
volatile LONG hookCount{};
bool physical_message(UINT id) {
    return (id >= WM_KEYFIRST && id <= WM_KEYLAST) ||
           (id >= WM_MOUSEFIRST && id <= WM_MOUSELAST) ||
           id == WM_APPCOMMAND || id == WM_TOUCH || id == WM_GESTURE ||
           (id >= WM_POINTERUPDATE && id <= WM_POINTERLEAVE);
}

SHORT WINAPI no_key(int) { return 0; }
BOOL WINAPI static_cursor(POINT* location) {
    if (!location) return FALSE;
    *location = {0, 0};
    return TRUE;
}
BOOL WINAPI no_warp(int, int) { return TRUE; }
BOOL WINAPI no_clip(const RECT*) { return TRUE; }

bool physical_raw(HRAWINPUT input) {
    RAWINPUTHEADER header{};
    UINT bytes = sizeof(header);
    const auto result = GetRawInputData(input, RID_HEADER, &header, &bytes, sizeof(header));
    return result != UINT(-1) && (header.dwType == RIM_TYPEMOUSE || header.dwType == RIM_TYPEKEYBOARD);
}

UINT WINAPI filtered_raw(HRAWINPUT input, UINT type, LPVOID data, PUINT bytes, UINT headerSize) {
    if (!physical_raw(input)) return GetRawInputData(input, type, data, bytes, headerSize);
    SetLastError(ERROR_ACCESS_DENIED);
    return UINT(-1);
}

BOOL WINAPI filtered_message(LPMSG message, HWND window, UINT first, UINT last, UINT flags) {
    const BOOL result = PeekMessageW(message, window, first, last, flags);
    if (result && message && (physical_message(message->message) ||
        (message->message == WM_INPUT && physical_raw(reinterpret_cast<HRAWINPUT>(message->lParam))))) {
        if (message->message == WM_INPUT && (flags & PM_REMOVE))
            DefWindowProcW(message->hwnd, message->message, message->wParam, message->lParam);
        message->message = WM_NULL;
        message->wParam = message->lParam = 0;
    }
    return result;
}

struct Hook { const char* name; void* replacement; };
const Hook hooks[]{
    {"GetAsyncKeyState", reinterpret_cast<void*>(no_key)},
    {"GetKeyState", reinterpret_cast<void*>(no_key)},
    {"GetCursorPos", reinterpret_cast<void*>(static_cursor)},
    {"SetCursorPos", reinterpret_cast<void*>(no_warp)},
    {"ClipCursor", reinterpret_cast<void*>(no_clip)},
    {"GetRawInputData", reinterpret_cast<void*>(filtered_raw)},
    {"PeekMessageW", reinterpret_cast<void*>(filtered_message)},
};

bool connect_game() {
    wchar_t address[32]{}, confirmation[32]{};
    if (!GetEnvironmentVariableW(L"FW3_PRIVATE_PAD_HANDLE", address, ARRAYSIZE(address)) ||
        !GetEnvironmentVariableW(L"FW3_PRIVATE_PAD_READY", confirmation, ARRAYSIZE(confirmation)))
        return false;
    const auto token = reinterpret_cast<HANDLE>(_wcstoui64(address, nullptr, 10));
    const auto ready = reinterpret_cast<HANDLE>(_wcstoui64(confirmation, nullptr, 10));
    pad = static_cast<const PrivatePadState*>(MapViewOfFile(token, FILE_MAP_READ, 0, 0, sizeof(PrivatePadState)));
    CloseHandle(token);
    if (!pad) return false;
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (pe->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto rva = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return false;
    for (auto* import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + rva); import->Name; ++import) {
        if (_stricmp(reinterpret_cast<const char*>(base + import->Name), "USER32.dll") != 0 ||
            !import->OriginalFirstThunk) continue;
        auto* originals = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + import->OriginalFirstThunk);
        auto* resolved = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + import->FirstThunk);
        for (; originals->u1.AddressOfData; ++originals, ++resolved) {
            if (IMAGE_SNAP_BY_ORDINAL64(originals->u1.Ordinal)) continue;
            const auto* entry = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + originals->u1.AddressOfData);
            for (const auto& hook : hooks) {
                if (std::strcmp(entry->Name, hook.name)) continue;
                DWORD old{};
                if (!VirtualProtect(&resolved->u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &old)) continue;
                resolved->u1.Function = reinterpret_cast<ULONGLONG>(hook.replacement);
                DWORD discarded{};
                VirtualProtect(&resolved->u1.Function, sizeof(ULONGLONG), old, &discarded);
                InterlockedIncrement(&hookCount);
            }
        }
    }
    const bool attached = hookCount == ARRAYSIZE(hooks) && SetEvent(ready);
    CloseHandle(ready);
    return attached;
}
}

extern "C" DWORD WINAPI PrivateGetState(DWORD slot, XINPUT_STATE* output) {
    if (!output) return ERROR_BAD_ARGUMENTS;
    if (!pad || slot) return ERROR_DEVICE_NOT_CONNECTED;
    LONG first{}, second{}, buttons{}, a{}, b{}, triggers{};
    for (unsigned tries = 0; tries < 10; ++tries) {
        first = pad->sequence; MemoryBarrier();
        if (first & 1) continue;
        buttons = pad->buttons; a = pad->leftAxes; b = pad->rightAxes; triggers = pad->triggers;
        MemoryBarrier(); second = pad->sequence;
        if (first != second || second & 1) continue;
        *output = {static_cast<DWORD>(second >> 1), {static_cast<WORD>(buttons), static_cast<BYTE>(triggers),
            static_cast<BYTE>(triggers >> 8), static_cast<SHORT>(a), static_cast<SHORT>(a >> 16),
            static_cast<SHORT>(b), static_cast<SHORT>(b >> 16)}};
        return ERROR_SUCCESS;
    }
    ZeroMemory(output, sizeof(*output));
    return ERROR_SUCCESS;
}

extern "C" DWORD WINAPI PrivateSetState(DWORD slot, XINPUT_VIBRATION*) {
    return !slot && pad ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);
    return connect_game();
}
