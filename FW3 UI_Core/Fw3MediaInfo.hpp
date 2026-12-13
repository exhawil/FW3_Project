#pragma once
#include "Fw3Ui.hpp"
#include <string>
#include <vector>
#include <utility>

namespace fw3::ui {
struct MediaInfo {
    std::wstring title, state, clock;
    std::vector<std::pair<std::wstring,std::wstring>> rows;
    double progress{};
    bool canMeasure{},measuring{};
    bool operator==(const MediaInfo&) const = default;
};

class MediaInfoOverlay {
public:
    bool show(HWND video, const Context& ui, MediaInfo info);
    void hide();
    void layout();
    enum class Action { none,measure,copy,next };
    Action action_at(POINT videoPoint) const;
    void next_page();
    std::wstring text() const;
private:
    void release_buffer();
    bool present();
    HDC memory_{};
    HBITMAP bitmap_{};
    SIZE size_{};
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void paint(HDC dc);
    HWND window_{};
    const Context* ui_{};
    MediaInfo info_;
    int columns_{1}, lines_{}, step_{}, header_{}, pad_{},footer_{},page_{},pages_{1};
    RECT measure_{},copy_{},next_{};
};
}
