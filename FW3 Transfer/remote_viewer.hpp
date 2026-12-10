#pragma once

#include "remote_channel.hpp"
#include "Fw3Ui.hpp"

#include <windows.h>
#include <optional>

namespace fw3::transfer::remote {

class Viewer {
public:
    Viewer(HWND owner, std::wstring name, std::wstring address, std::string id, std::filesystem::path identity,
           std::optional<View> view, ui::Theme theme, std::optional<Codec> codec = std::nullopt, bool android = false,
           std::string game = {}, std::wstring lanFallback = {}, bool localApps = false,
           std::function<void()> closed = {}, std::optional<WifiDirectEndpoint> directEndpoint = {},
           bool remoteLogin = false, bool linuxHost = false);
    ~Viewer();
    Viewer(const Viewer&) = delete;
    Viewer& operator=(const Viewer&) = delete;
    [[nodiscard]] bool open() const noexcept;
    [[nodiscard]] bool failed() const noexcept;
    void activate() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
