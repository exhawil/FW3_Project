#include "app_runner.hpp"
#include <xinput.h>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <memory>

namespace {
using fw3::transfer::remote::AppInputState;
using fw3::transfer::remote::runnerAttachMessageName;
using fw3::transfer::remote::runnerMessageName;
using fw3::transfer::remote::runnerQueueSize;
std::atomic<const AppInputState*> linkedInput{};
UINT inputMessage{};
UINT attachMessage{};
const AppInputState* input_state() { return linkedInput.load(std::memory_order_acquire); }
bool hardware_filter_active(const AppInputState* state) { return state && state->inputActive; }
thread_local RAWINPUT appMouse{};
bool physical_message(UINT id) {
    return (id >= WM_KEYFIRST && id <= WM_KEYLAST) ||
           (id >= WM_MOUSEFIRST && id <= WM_MOUSELAST) ||
           id == WM_APPCOMMAND || id == WM_TOUCH || id == WM_GESTURE ||
           (id >= WM_POINTERUPDATE && id <= WM_POINTERLEAVE);
}

SHORT WINAPI app_key(int key) {
    const auto* pad = input_state();
    if (!hardware_filter_active(pad)) return GetAsyncKeyState(key);
    if (key < 0 || key >= 256) return 0;
    bool down{};
    switch (key) {
    case VK_SHIFT: down = pad->held[VK_LSHIFT] || pad->held[VK_RSHIFT]; break;
    case VK_CONTROL: down = pad->held[VK_LCONTROL] || pad->held[VK_RCONTROL]; break;
    case VK_MENU: down = pad->held[VK_LMENU] || pad->held[VK_RMENU]; break;
    case VK_LBUTTON: down = (pad->mouseButtons & MK_LBUTTON) != 0; break;
    case VK_RBUTTON: down = (pad->mouseButtons & MK_RBUTTON) != 0; break;
    case VK_MBUTTON: down = (pad->mouseButtons & MK_MBUTTON) != 0; break;
    default: down = pad->held[key] != 0; break;
    }
    return down ? static_cast<SHORT>(0x8000) : 0;
}
SHORT WINAPI app_sync_key(int key) {
    return hardware_filter_active(input_state()) ? app_key(key) : GetKeyState(key);
}
BOOL WINAPI static_cursor(POINT* location) {
    const auto* pad = input_state();
    if (!hardware_filter_active(pad)) return GetCursorPos(location);
    if (!location) return FALSE;
    *location = {pad->cursorX, pad->cursorY};
    return TRUE;
}
BOOL WINAPI no_warp(int x, int y) { return input_state() || SetCursorPos(x, y); }
BOOL WINAPI no_clip(const RECT* area) { return input_state() || ClipCursor(area); }

bool physical_raw(HRAWINPUT input) {
    RAWINPUTHEADER header{};
    UINT bytes = sizeof(header);
    const auto result = GetRawInputData(input, RID_HEADER, &header, &bytes, sizeof(header));
    return result != UINT(-1) && (header.dwType == RIM_TYPEMOUSE || header.dwType == RIM_TYPEKEYBOARD);
}

UINT WINAPI filtered_raw(HRAWINPUT input, UINT type, LPVOID data, PUINT bytes, UINT headerSize) {
    if (input == reinterpret_cast<HRAWINPUT>(&appMouse)) {
        if (!bytes || headerSize != sizeof(RAWINPUTHEADER) || (type != RID_INPUT && type != RID_HEADER)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return UINT(-1);
        }
        const UINT size = type == RID_HEADER ? sizeof(RAWINPUTHEADER) : sizeof(RAWINPUT);
        if (!data) { *bytes = size; return 0; }
        if (*bytes < size) { *bytes = size; SetLastError(ERROR_INSUFFICIENT_BUFFER); return UINT(-1); }
        std::memcpy(data, &appMouse, size);
        return size;
    }
    if (!hardware_filter_active(input_state()) || !physical_raw(input))
        return GetRawInputData(input, type, data, bytes, headerSize);
    SetLastError(ERROR_ACCESS_DENIED);
    return UINT(-1);
}

void translate_message(LPMSG message, bool removed) {
    const auto* pad = input_state();
    if (message->message == inputMessage && pad) {
        const auto sequence = static_cast<LONG>(message->wParam);
        const auto& event = pad->events[static_cast<DWORD>(sequence) % runnerQueueSize];
        DWORD owner{};
        GetWindowThreadProcessId(message->hwnd, &owner);
        if (sequence > 0 && owner == GetCurrentProcessId() && event.sequence == sequence) {
            MemoryBarrier();
            const auto type = event.message;
            const auto value = event.value;
            const auto position = event.position;
            MemoryBarrier();
            if (event.sequence == sequence && (physical_message(type) || type == WM_INPUT)) {
                message->message = type;
                message->wParam = static_cast<WPARAM>(value);
                message->lParam = static_cast<LPARAM>(position);
                if (type == WM_INPUT) {
                    appMouse = {};
                    appMouse.header.dwType = RIM_TYPEMOUSE;
                    appMouse.header.dwSize = sizeof(appMouse);
                    appMouse.header.wParam = RIM_INPUTSINK;
                    appMouse.data.mouse.usFlags = MOUSE_MOVE_RELATIVE;
                    appMouse.data.mouse.lLastX = static_cast<SHORT>(LOWORD(position));
                    appMouse.data.mouse.lLastY = static_cast<SHORT>(HIWORD(position));
                    message->wParam = RIM_INPUTSINK;
                    message->lParam = reinterpret_cast<LPARAM>(&appMouse);
                }
                message->pt = {pad->cursorX, pad->cursorY};
                return;
            }
        }
        message->message = WM_NULL;
        message->wParam = message->lParam = 0;
        return;
    }
    if (hardware_filter_active(pad) && (physical_message(message->message) ||
        (message->message == WM_INPUT && physical_raw(reinterpret_cast<HRAWINPUT>(message->lParam))))) {
        if (message->message == WM_INPUT && removed)
            DefWindowProcW(message->hwnd, message->message, message->wParam, message->lParam);
        message->message = WM_NULL;
        message->wParam = message->lParam = 0;
    }
}

BOOL WINAPI filtered_message(LPMSG message, HWND window, UINT first, UINT last, UINT flags) {
    const BOOL result = PeekMessageW(message, window, first, last, flags);
    if (result && message) translate_message(message, (flags & PM_REMOVE) != 0);
    return result;
}

struct Hook { const char* name; void* replacement; };
const Hook hooks[]{
    {"GetAsyncKeyState", reinterpret_cast<void*>(app_key)},
    {"GetKeyState", reinterpret_cast<void*>(app_sync_key)},
    {"GetCursorPos", reinterpret_cast<void*>(static_cursor)},
    {"SetCursorPos", reinterpret_cast<void*>(no_warp)},
    {"ClipCursor", reinterpret_cast<void*>(no_clip)},
    {"GetRawInputData", reinterpret_cast<void*>(filtered_raw)},
    {"PeekMessageW", reinterpret_cast<void*>(filtered_message)},
};

bool connect_game(HANDLE token, HANDLE ready, bool proxy) {
    if (input_state()) return false;
    const auto state = static_cast<const AppInputState*>(MapViewOfFile(token, FILE_MAP_READ, 0, 0, sizeof(AppInputState)));
    if (!state) return false;
    std::unique_ptr<const AppInputState, decltype(&UnmapViewOfFile)> mapped(state, UnmapViewOfFile);
    if (state->signature != fw3::transfer::remote::runnerInputSignature) return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> mappingHandle(token, CloseHandle), readyHandle(ready, CloseHandle);
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (pe->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto rva = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return false;
    bool rawInput{};
    size_t installed{};
    for (auto* import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + rva); import->Name; ++import) {
        if (_stricmp(reinterpret_cast<const char*>(base + import->Name), "USER32.dll") != 0 ||
            !import->OriginalFirstThunk) continue;
        auto* originals = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
        auto* resolved = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; originals->u1.AddressOfData; ++originals, ++resolved) {
            if (IMAGE_SNAP_BY_ORDINAL(originals->u1.Ordinal)) continue;
            const auto* entry = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + originals->u1.AddressOfData);
            for (const auto& hook : hooks) {
                if (std::strcmp(entry->Name, hook.name) || (!proxy && std::strcmp(hook.name, "PeekMessageW") == 0))
                    continue;
                DWORD old{};
                if (!VirtualProtect(&resolved->u1.Function, sizeof(resolved->u1.Function), PAGE_READWRITE, &old)) continue;
                resolved->u1.Function = reinterpret_cast<ULONG_PTR>(hook.replacement);
                DWORD discarded{};
                VirtualProtect(&resolved->u1.Function, sizeof(resolved->u1.Function), old, &discarded);
                ++installed;
                rawInput = rawInput || std::strcmp(hook.name, "GetRawInputData") == 0;
            }
        }
    }
    if (proxy ? installed != ARRAYSIZE(hooks) : !rawInput) return false;
    linkedInput.store(mapped.release(), std::memory_order_release);
    return SetEvent(ready);
}

extern "C" LRESULT CALLBACK Fw3RunnerInputHook(int code, WPARAM removed, LPARAM parameter) {
    if (code == HC_ACTION && parameter) {
        auto* message = reinterpret_cast<MSG*>(parameter);
        if (attachMessage && message->message == attachMessage && removed == PM_REMOVE &&
            GetWindowThreadProcessId(message->hwnd, nullptr) == GetCurrentThreadId()) {
            // The image's imports may retain references after this thread removes its hook.
            HMODULE keep{};
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&Fw3RunnerInputHook), &keep);
            connect_game(reinterpret_cast<HANDLE>(message->wParam), reinterpret_cast<HANDLE>(message->lParam), false);
            message->message = WM_NULL;
            message->wParam = message->lParam = 0;
        } else translate_message(message, removed == PM_REMOVE);
    }
    return CallNextHookEx(nullptr, code, removed, parameter);
}
}

extern "C" DWORD WINAPI PrivateGetState(DWORD slot, XINPUT_STATE* output) {
    const auto* pad = input_state();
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
    return !slot && input_state() ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);
    inputMessage = RegisterWindowMessageW(runnerMessageName);
    attachMessage = RegisterWindowMessageW(runnerAttachMessageName);
    wchar_t address[32]{}, confirmation[32]{};
    if (!GetEnvironmentVariableW(L"FW3_RUNNER_INPUT", address, ARRAYSIZE(address)) ||
        !GetEnvironmentVariableW(L"FW3_RUNNER_READY", confirmation, ARRAYSIZE(confirmation))) return TRUE;
    return inputMessage && connect_game(
        reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(_wcstoui64(address, nullptr, 10))),
        reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(_wcstoui64(confirmation, nullptr, 10))), true);
}
