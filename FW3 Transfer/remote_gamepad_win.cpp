#include "remote_gamepad_win.hpp"

#include <windows.h>
#include <GameInput.h>
#pragma warning(push)
#pragma warning(disable: 4828) // The pinned SDK header contains Windows-1252 text in its comments.
#include <ViGEm/Client.h>
#pragma warning(pop)
#include <wrl/client.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;
// Wire positions are shared with Android and the virtual Xbox controller report.
constexpr std::array<std::pair<GameInputGamepadButtons, std::uint16_t>, 14> buttons{{
    {GameInputGamepadDPadUp, 0x0001}, {GameInputGamepadDPadDown, 0x0002},
    {GameInputGamepadDPadLeft, 0x0004}, {GameInputGamepadDPadRight, 0x0008},
    {GameInputGamepadMenu, 0x0010}, {GameInputGamepadView, 0x0020},
    {GameInputGamepadLeftThumbstick, 0x0040}, {GameInputGamepadRightThumbstick, 0x0080},
    {GameInputGamepadLeftShoulder, 0x0100}, {GameInputGamepadRightShoulder, 0x0200},
    {GameInputGamepadA, 0x1000}, {GameInputGamepadB, 0x2000},
    {GameInputGamepadX, 0x4000}, {GameInputGamepadY, 0x8000}
}};

GamepadReport encode(GameInputGamepadState state) noexcept {
    GamepadReport report{};
    std::uint16_t pressed{};
    for (const auto& [native, wire] : buttons)
        if ((state.buttons & native) != 0) pressed |= wire;
    if ((pressed & 3) == 3) pressed &= ~3;
    if ((pressed & 12) == 12) pressed &= ~12;
    set_gamepad_field(report, 0, pressed);
    const auto trigger = [](float value) -> char {
        return std::isfinite(value) ? static_cast<char>(std::lround(std::clamp(value, 0.f, 1.f) * 255)) : 0;
    };
    report[2] = trigger(state.leftTrigger);
    report[3] = trigger(state.rightTrigger);
    const auto axis = [](float value) -> std::uint16_t {
        if (!std::isfinite(value)) return 0;
        return static_cast<std::uint16_t>(std::lround(std::clamp(value, -1.f, 1.f) * (value < 0 ? 32768 : 32767)));
    };
    set_gamepad_field(report, 4, axis(state.leftThumbstickX));
    set_gamepad_field(report, 6, axis(state.leftThumbstickY));
    set_gamepad_field(report, 8, axis(state.rightThumbstickX));
    set_gamepad_field(report, 10, axis(state.rightThumbstickY));
    return report;
}

GameInputGamepadButtons button_label(GameInputLabel label) noexcept {
    switch (label) {
    case GameInputLabelXboxA: case GameInputLabelLetterA: case GameInputLabelIconCross: return GameInputGamepadA;
    case GameInputLabelXboxB: case GameInputLabelLetterB: case GameInputLabelIconCircle: return GameInputGamepadB;
    case GameInputLabelXboxX: case GameInputLabelLetterX: case GameInputLabelIconSquare: return GameInputGamepadX;
    case GameInputLabelXboxY: case GameInputLabelLetterY: case GameInputLabelIconTriangle: return GameInputGamepadY;
    case GameInputLabelXboxLeftShoulder: case GameInputLabelLB: case GameInputLabelL1: return GameInputGamepadLeftShoulder;
    case GameInputLabelXboxRightShoulder: case GameInputLabelRB: case GameInputLabelR1: return GameInputGamepadRightShoulder;
    case GameInputLabelXboxLeftStickButton: case GameInputLabelLSB: case GameInputLabelL3: return GameInputGamepadLeftThumbstick;
    case GameInputLabelXboxRightStickButton: case GameInputLabelRSB: case GameInputLabelR3: return GameInputGamepadRightThumbstick;
    case GameInputLabelMenu: case GameInputLabelXboxMenu: case GameInputLabelIconPlus:
    case GameInputLabelXboxStart: case GameInputLabelStart: case GameInputLabelOptions: return GameInputGamepadMenu;
    case GameInputLabelView: case GameInputLabelXboxView: case GameInputLabelIconMinus:
    case GameInputLabelXboxBack: case GameInputLabelBack: case GameInputLabelSelect: return GameInputGamepadView;
    case GameInputLabelUp: case GameInputLabelXboxDPadUp: case GameInputLabelIconDPadUp: return GameInputGamepadDPadUp;
    case GameInputLabelDown: case GameInputLabelXboxDPadDown: case GameInputLabelIconDPadDown: return GameInputGamepadDPadDown;
    case GameInputLabelLeft: case GameInputLabelXboxDPadLeft: case GameInputLabelIconDPadLeft: return GameInputGamepadDPadLeft;
    case GameInputLabelRight: case GameInputLabelXboxDPadRight: case GameInputLabelIconDPadRight: return GameInputGamepadDPadRight;
    default: return GameInputGamepadNone;
    }
}

std::uint16_t hid_usage(const GameInputRawDeviceReportItemInfo* item, std::uint16_t page) noexcept {
    if (item && item->usageCount == 1 && item->usages[0].page == page) return item->usages[0].id;
    return 0;
}

GamepadReport raw_gamepad(IGameInputReading& reading, const GameInputDeviceInfo& device) noexcept {
    if (device.usage.page != 1 || device.usage.id != 5) return {}; // Generic Desktop / Game Pad
    GameInputGamepadState state{};
    constexpr std::array conventionalButtons{GameInputGamepadA, GameInputGamepadB, GameInputGamepadX, GameInputGamepadY,
        GameInputGamepadLeftShoulder, GameInputGamepadRightShoulder};
    std::array<bool, 32> pressed{};
    const auto buttonCapacity = static_cast<std::uint32_t>(pressed.size());
    const auto buttonCount = device.controllerButtonInfo ? std::min({device.controllerButtonCount, buttonCapacity,
        reading.GetControllerButtonState(buttonCapacity, pressed.data())}) : 0;
    for (std::uint32_t index = 0; index < buttonCount; ++index) {
        if (!pressed[index]) continue;
        const auto& button = device.controllerButtonInfo[index];
        if (button.label == GameInputLabelXboxLeftTrigger || button.label == GameInputLabelLT || button.label == GameInputLabelL2)
            state.leftTrigger = 1;
        else if (button.label == GameInputLabelXboxRightTrigger || button.label == GameInputLabelRT || button.label == GameInputLabelR2)
            state.rightTrigger = 1;
        auto bit = button_label(button.label);
        if (bit == GameInputGamepadNone && (button.label == GameInputLabelNone || button.label == GameInputLabelUnknown)) {
            const auto usage = hid_usage(button.inputReportItem, 9); // Button page
            if (usage && usage <= conventionalButtons.size()) bit = conventionalButtons[usage - 1];
        }
        state.buttons |= bit;
    }
    std::array<GameInputSwitchPosition, 4> switches{};
    const auto switchCapacity = static_cast<std::uint32_t>(switches.size());
    const auto switchCount = device.controllerSwitchInfo ? std::min({device.controllerSwitchCount, switchCapacity,
        reading.GetControllerSwitchState(switchCapacity, switches.data())}) : 0;
    constexpr std::array directions{GameInputGamepadNone,
        GameInputGamepadDPadUp, GameInputGamepadDPadUp | GameInputGamepadDPadRight, GameInputGamepadDPadRight,
        GameInputGamepadDPadDown | GameInputGamepadDPadRight, GameInputGamepadDPadDown,
        GameInputGamepadDPadDown | GameInputGamepadDPadLeft, GameInputGamepadDPadLeft,
        GameInputGamepadDPadUp | GameInputGamepadDPadLeft};
    for (std::uint32_t index = 0; index < switchCount; ++index) {
        if (device.controllerSwitchInfo[index].kind == GameInput2WaySwitch) continue;
        const auto direction = static_cast<unsigned>(switches[index]);
        if (direction < directions.size()) state.buttons |= directions[direction];
        break;
    }
    std::array<float, 16> axes{};
    const auto axisCapacity = static_cast<std::uint32_t>(axes.size());
    const auto axisCount = device.controllerAxisInfo ? std::min({device.controllerAxisCount, axisCapacity,
        reading.GetControllerAxisState(axisCapacity, axes.data())}) : 0;
    for (std::uint32_t index = 0; index < axisCount; ++index) {
        const auto& axis = device.controllerAxisInfo[index];
        const auto value = axes[index];
        if (axis.label == GameInputLabelXboxLeftTrigger || axis.label == GameInputLabelLT || axis.label == GameInputLabelL2)
            state.leftTrigger = std::max(state.leftTrigger, value);
        else if (axis.label == GameInputLabelXboxRightTrigger || axis.label == GameInputLabelRT || axis.label == GameInputLabelR2)
            state.rightTrigger = std::max(state.rightTrigger, value);
        else switch (hid_usage(axis.inputReportItem, 1)) {
        case 0x30: state.leftThumbstickX = value * 2 - 1; break;  // X
        case 0x31: state.leftThumbstickY = 1 - value * 2; break;  // Y
        case 0x33: state.rightThumbstickX = value * 2 - 1; break; // Rx
        case 0x34: state.rightThumbstickY = 1 - value * 2; break; // Ry
        default: break;
        }
    }
    return encode(state);
}

} // namespace

struct GamepadSource::State {
    HMODULE module{LoadLibraryExW(L"GameInput.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)};
    ComPtr<IGameInput> input;

    State() {
        if (!module) return;
        const auto create = reinterpret_cast<decltype(&GameInputCreate)>(GetProcAddress(module, "GameInputCreate"));
        if (create && SUCCEEDED(create(input.GetAddressOf())))
            input->SetFocusPolicy(GameInputDisableBackgroundInput);
    }

    ~State() {
        input.Reset();
        if (module) FreeLibrary(module);
    }
};

GamepadSource::GamepadSource() : state_(std::make_unique<State>()) {}
GamepadSource::~GamepadSource() = default;

GamepadReport GamepadSource::read() const noexcept {
    if (!state_->input) return {};
    ComPtr<IGameInputReading> reading;
    GameInputGamepadState state{};
    if (SUCCEEDED(state_->input->GetCurrentReading(GameInputKindGamepad, nullptr, reading.GetAddressOf()))) {
        ComPtr<IGameInputDevice> device;
        reading->GetDevice(device.GetAddressOf());
        if (device && (device->GetDeviceStatus() & GameInputDeviceConnected) && reading->GetGamepadState(&state))
            return encode(state);
    }
    if (FAILED(state_->input->GetCurrentReading(GameInputKindController, nullptr, reading.ReleaseAndGetAddressOf())))
        return {};
    ComPtr<IGameInputDevice> device;
    reading->GetDevice(device.GetAddressOf());
    if (!device || !(device->GetDeviceStatus() & GameInputDeviceConnected)) return {};
    const auto* info = device->GetDeviceInfo();
    return info ? raw_gamepad(*reading.Get(), *info) : GamepadReport{};
}

struct VirtualGamepad::State {
    PVIGEM_CLIENT client{vigem_alloc()};
    PVIGEM_TARGET target{};
    bool connected{};
    bool attached{};
    GamepadReport previous{};

    State() {
        if (!client || !VIGEM_SUCCESS(vigem_connect(client))) return;
        connected = true;
        target = vigem_target_x360_alloc();
        if (target) attached = VIGEM_SUCCESS(vigem_target_add(client, target));
    }

    bool send(const GamepadReport& value) noexcept {
        if (!attached || !valid_gamepad_report(value)) return false;
        if (value == previous) return true;
        const auto axis = [&](std::size_t offset) { return std::bit_cast<std::int16_t>(gamepad_field(value, offset)); };
        const XUSB_REPORT report{gamepad_field(value, 0), static_cast<unsigned char>(value[2]),
            static_cast<unsigned char>(value[3]), axis(4), axis(6), axis(8), axis(10)};
        if (!VIGEM_SUCCESS(vigem_target_x360_update(client, target, report))) return false;
        previous = value;
        return true;
    }

    ~State() {
        if (attached) {
            (void)send({});
            vigem_target_remove(client, target);
        }
        if (target) vigem_target_free(target);
        if (connected) vigem_disconnect(client);
        if (client) vigem_free(client);
    }
};

VirtualGamepad::VirtualGamepad() : state_(std::make_unique<State>()) {}
VirtualGamepad::~VirtualGamepad() = default;
bool VirtualGamepad::active() const noexcept { return state_ && state_->attached; }
bool VirtualGamepad::report(const GamepadReport& report) noexcept {
    if (!active()) return false;
    if (state_->send(report)) return true;
    state_.reset();
    return false;
}

} // namespace fw3::transfer::remote
