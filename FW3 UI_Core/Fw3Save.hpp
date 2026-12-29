#pragma once
#include "Fw3Ui.hpp"
#include <filesystem>
#include <span>
#include <vector>

struct IStream;

namespace fw3::ui {

struct SaveChoice {
    DWORD value;
    const wchar_t* label;
};

struct SaveOption {
    DWORD id;
    const wchar_t* label;
    std::span<const SaveChoice> choices;
    DWORD defaultValue;
};

struct SaveFormat {
    DWORD id;
    const wchar_t* label;
    const wchar_t* pattern;
    const wchar_t* extension; // Without the leading dot.
    std::span<const SaveOption> options{};
    DWORD maximumSide = 65535;
};

struct SaveDialogConfig {
    std::span<const SaveFormat> formats;
    const wchar_t* settingsKey; // App-specific directory under Documents\FW3 Data, or nullptr.
    const wchar_t* title = L"다른 이름으로 저장";
    SIZE originalSize{}; // Optional. Enables the shared aspect-ratio scale selector.
    bool acceleratedResize = false;
    bool profileOnly = false;
};

struct SaveValue { DWORD id, value; };
enum class SaveInterpolation : DWORD { automatic, nearest, linear, cubic, area, fsr, artcnn, spanv2 };
[[nodiscard]] constexpr bool is_upscale_method(SaveInterpolation method) noexcept {
    return method >= SaveInterpolation::fsr;
}

struct SaveSelection {
    std::filesystem::path path;
    DWORD format = 0;
    bool replace = false;
    std::vector<SaveValue> options;
    DWORD scale = 100;
    SaveInterpolation interpolation = SaveInterpolation::automatic;

    DWORD value(DWORD id, DWORD fallback = 0) const noexcept;
};

[[nodiscard]] SIZE scaled_save_size(SIZE original, DWORD percent) noexcept;

// S_FALSE means the user cancelled.
[[nodiscard]] HRESULT choose_folder(HWND owner, const wchar_t* title,
    const std::filesystem::path& initialFolder, std::filesystem::path& result);

// S_FALSE means the user cancelled. IDs identify formats and settings across launches.
[[nodiscard]] HRESULT choose_save_file(HWND owner, const SaveDialogConfig& config,
    const std::filesystem::path& initialFolder, const wchar_t* initialName, SaveSelection& result);

// Commit the selected settings after the file is saved successfully.
[[nodiscard]] bool remember_save_file(const SaveDialogConfig& config, const SaveSelection& selection) noexcept;
// Returns the format/options and the saved folder in result.path, which can be empty.
[[nodiscard]] SaveSelection read_save_profile(const SaveDialogConfig& config);

using SaveWriter = HRESULT (*)(IStream*, void*);

// Only S_OK confirms complete output. S_FALSE cancels the save and returns a failure HRESULT.
// Recheck existing destinations after encoding. A missing destination stays create-only.
[[nodiscard]] HRESULT write_save_file(const SaveSelection& selection, SaveWriter writer, void* context);

void show_save_error(HWND owner, const wchar_t* message) noexcept;

} // namespace fw3::ui
