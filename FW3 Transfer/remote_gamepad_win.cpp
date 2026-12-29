#include "remote_gamepad_win.hpp"

#include <windows.h>
#include <GameInput.h>
#include <wrl/client.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <mutex>
#include <utility>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;
// Wire positions are shared with Android and the virtual Xbox controller report.
struct ButtonMapping {
    GameInputGamepadButtons button;
    std::uint16_t mask;
};
constexpr std::array<ButtonMapping, 14> buttons{{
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
    Changed changed;
    HMODULE module{LoadLibraryExW(L"GameInput.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)};
    ComPtr<IGameInput> input;
    GameInputCallbackToken readings{}, devices{};
    std::mutex lock;
    ComPtr<IGameInputDevice> active;
    std::uint64_t lastTime{};

    void sample(IGameInputReading& reading) noexcept {
        ComPtr<IGameInputDevice> device;
        reading.GetDevice(device.GetAddressOf());
        if (!device || !(device->GetDeviceStatus() & GameInputDeviceConnected)) return;
        GameInputGamepadState state{};
        GamepadReport report{};
        if (reading.GetGamepadState(&state)) report = encode(state);
        else {
            const auto* info = device->GetDeviceInfo();
            if (!info || info->usage.page != 1 || info->usage.id != 5) return;
            report = raw_gamepad(reading, *info);
        }
        const auto timestamp = reading.GetTimestamp();
        std::lock_guard hold(lock);
        if (timestamp < lastTime) return;
        lastTime = timestamp;
        active = std::move(device);
        changed(report);
    }

    static void CALLBACK on_reading(GameInputCallbackToken, void* context, IGameInputReading* reading, bool) noexcept {
        static_cast<State*>(context)->sample(*reading);
    }

    static void CALLBACK on_device(GameInputCallbackToken, void* context, IGameInputDevice* device,
                                   std::uint64_t timestamp, GameInputDeviceStatus current, GameInputDeviceStatus) noexcept {
        if (current & GameInputDeviceConnected) return;
        auto& self = *static_cast<State*>(context);
        std::lock_guard hold(self.lock);
        if (self.active.Get() != device || timestamp < self.lastTime) return;
        self.active.Reset();
        self.lastTime = timestamp;
        self.changed({});
    }

    explicit State(Changed callback) : changed(std::move(callback)) {
        if (!module) return;
        const auto create = reinterpret_cast<decltype(&GameInputCreate)>(GetProcAddress(module, "GameInputCreate"));
        if (!create || FAILED(create(input.GetAddressOf()))) return;
        input->SetFocusPolicy(GameInputDisableBackgroundInput);
        const auto kinds = GameInputKindGamepad | GameInputKindController;
        if (FAILED(input->RegisterDeviceCallback(nullptr, kinds, GameInputDeviceConnected,
                GameInputNoEnumeration, this, on_device, &devices))) return;
        if (FAILED(input->RegisterReadingCallback(nullptr, kinds, 0.0f, this, on_reading, &readings))) return;
        // Subscriptions only deliver subsequent changes. Include a control already held at focus gain.
        ComPtr<IGameInputReading> initial;
        if (SUCCEEDED(input->GetCurrentReading(GameInputKindGamepad, nullptr, initial.GetAddressOf())) ||
            SUCCEEDED(input->GetCurrentReading(GameInputKindController, nullptr, initial.ReleaseAndGetAddressOf())))
            sample(*initial.Get());
    }

    ~State() {
        // Destruction runs on the writer thread, never from a GameInput callback.
        for (auto token : {readings, devices})
            if (token) input->UnregisterCallback(token, UINT64_MAX);
        active.Reset();
        input.Reset();
        if (module) FreeLibrary(module);
    }
};

GamepadSource::GamepadSource(Changed changed) : state_(std::make_unique<State>(std::move(changed))) {}
GamepadSource::~GamepadSource() = default;

bool GamepadSource::listening() const noexcept { return state_->readings && state_->devices; }

} // namespace fw3::transfer::remote
