#pragma once
#include "Fw3Ui.hpp"
#include <string>
#include <algorithm>
#include <vector>
#include <memory>
#include <array>
#include <functional>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <deque>

namespace fw3::ui {
class AudioPane {
public:
    struct Commands { UINT wave, spectrum, audition, edit, save, close, seek, tracks, move, properties, add, context{}, changed{},append{},saveTrack{},mute{},solo{},prev{},next{},loadProject{},saveProject{},split{},
        toggle{},copyTrack{},deleteTrack{},cut{},copy{},paste{},clone{},remove{},videoExport{},audioExport{},newProject{},undo{},redo{},more{},exports{},trim{},fold{},title{}; };
    struct State {bool enabled{},video{},inspector{},undo{},redo{};};
    struct Lane {
        std::wstring name;
        unsigned track;
        double offset, length, from, to;
        bool muted, reverse;
        std::shared_ptr<const std::vector<float>> peaks;
        std::shared_ptr<const float> stereo;
        long long frames{};
        bool titleOnly{},folded{},video{},mute{},solo{},disabled{};
        double duration{},aspect{},fps{};
        int width{},height{};
        double tempo{1},fadeIn{},fadeOut{};
        std::wstring source;
        std::wstring effectSummary;
    };
    using Decode=std::vector<DWORD>(*)(const std::wstring&,double,int,int,int,long long,bool,const std::function<bool()>&);
    Decode decode{};
    using Times=std::vector<double>(*)(const std::wstring&,double,const std::function<bool()>&);
    Times timestamps{};
    void mark(int which);
    bool has_click()const{return click_>=0;}
    double point(int i)const{return marks_[i];}
    int panel_height(int available,int normal,bool film,int width);
    bool marked()const{return marks_[0]>=0||marks_[1]>=0;}
    void equalize();
    RECT preview(RECT area,bool film,bool editing);
    RECT transport()const{return transport_;}
    void paint_preview(HDC dc)const;
    void lanes(std::vector<Lane> rows, size_t selected, std::wstring hint,bool keepPoints=false);
    bool wheel(POINT screen, int delta, bool pan);
    void zoom(int direction, double anchor=-1);
    size_t lane() const { return lane_; }
    double offset() const { return dragStart_; }
    double context_time()const{return contextTime_;}
    double drag_end() const {return dragEnd_;}
    bool scrubbing()const{return scrubbing_;}
    double scrub_time()const{return scrubTime_;}
    bool editing_clip()const{return scrubbing_||dragging_||rangeDrag_||grip_>=0||resize_||sizingPanel_;}
    void fit_selection();
    bool create(HWND owner, const Context& ui, Commands ids);
    void place_panel(RECT area, bool visible, State state);
    void reset(double begin, double end, bool spectrum, int rate, std::wstring status);
    void display(std::vector<DWORD> pixels, int width, int height);
    void set_position(double position);
    void status(std::wstring text);
    void select(double a, double b);
    double begin() const { return std::min(anchor_, cursor_); }
    double end() const { return std::max(anchor_, cursor_); }
    double start() const { return start_; }
    double limit() const { return limit_; }
    bool selected() const { return end() - begin() >= 0.005; }
    const auto& pixels() const { return pixels_; }
    HWND window{}, edit{};
private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void paint(HDC dc, HRGN update);
    void paint_base(HDC dc);
    void paint_overlay(HDC dc);
    void paint_track_status(HDC dc,RECT bounds)const;
    void invalidate_marker(double time);
    void pointer(double hover, int y, bool drag, double cursor);
    struct Surface {
        HDC dc{};
        HBITMAP bitmap{};
        SIZE size{};
        ~Surface() { clear(); }
        void clear();
        bool resize(HDC target, SIZE extent);
    } base_, frame_;
    bool rebuild_ = true;
    void arrange();
    int x(double seconds) const;
    double time(int x) const;
    const Context* ui_{};
    Commands ids_{};
    State state_{};
    int footerLeft_{};
    std::vector<Lane> rows_;
    size_t lane_{};
    int trackCount_{};
    std::array<bool,8> compact_{};
    int track_count() const{return trackCount_;}
    bool folded(int track)const;
    int edge(int i)const;
    int divider(POINT pt)const;
    int handle(POINT pt)const;
    HWND panelDivider_{};
    int panelDip_{},originalDip_{},originalHeight_{},expandedRows_{},panelChrome_{};
    int visible_rows(int height,int count)const;
    bool sizingPanel_{};
    int resize_{},grip_{-1};
    double edges_[9]{},click_{-1},marks_[2]{-1,-1};
    void update_range();
    void clicked(double t);
    bool on_playhead(POINT p)const;
    void move_playhead(int px,bool finish);
    bool scrubbing_{},scrubMoved_{};
    int scrubGrab_{},scrubOrigin_{};
    double scrubTime_{},scrubStart_{},scrubEnd_{};
    ULONGLONG nextScrub_{};
    bool hit(POINT point,bool wholeTrack=false);
    int dragX_{};
    double dragStart_{},dragEnd_{},guide_{-1},contextTime_{-1};
    int trimSide_{};
    int trim_hit(POINT point)const;
    void extend_edge();
    void drag_clip(int px,bool free);
    void drag_feedback(HDC dc)const;
    void refresh_drag(double oldGuide);
    bool dragging_{},rangeDrag_{},movedClip_{};
    struct Boundary { unsigned track; double at; };
    std::vector<Boundary> boundaries_;
    double snapped(int p)const;
    double clip_time(int p) const {
        const auto& c=rows_[lane_];
        return std::clamp(snapped(p),c.offset,c.offset+c.length);
    }
    void paint_lanes(HDC);
    void track_buttons();
    static constexpr int buttonCount=11;
    std::array<std::array<HWND,buttonCount>,8> buttons_{};
    std::array<HWND,9> monitor_{};
    HWND addTrack_{},undo_{},redo_{},properties_{},openProject_{},saveProject_{},newProject_{};
    RECT inspector_{},transport_{};
    void waveform(HDC,const Lane&,RECT,COLORREF);
    struct Tile {
        std::wstring file;
        long long us;
        int w,h;
        bool preview{};
        bool operator==(const Tile&)const=default;
    };
    struct Image { Tile key; std::shared_ptr<std::vector<DWORD>> pixels; bool exact; };
    void filmstrip(HDC,const Lane&,RECT,std::vector<Tile>&);
    void request(std::vector<Tile>);
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::atomic<unsigned> revision_{};
    std::vector<Tile> wanted_;
    std::deque<Image> cache_;
    struct Timing { Tile key; std::vector<double> pts; };
    std::deque<Timing> timeCache_;
    struct Batch { std::vector<Tile> keys; bool preview; };
    std::deque<Batch> queue_;
    std::array<std::jthread,3> workers_;
    HWND tracks_{};
    HWND wave_{}, spectrum_{}, play_{}, save_{}, close_{};
    RECT plot_{}, bar_{};
    bool frequency_{};
    int rate_{}, width_{}, height_{};
    double extent_{},scale_{1};
    double start_{}, limit_{}, anchor_{}, cursor_{}, position_{}, hover_ = -1;
    int hoverY_{};
    std::vector<DWORD> pixels_;
    std::wstring status_;
};
}
