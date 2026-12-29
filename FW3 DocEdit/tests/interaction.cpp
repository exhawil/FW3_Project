// Exercise the production window, including its native editor, without starting
// the singleton or loading user files. Build only via the FW3DocEditBench target.
#include "../window.cpp"
#include "Fw3Data.hpp"
#include <chrono>
#include <oleacc.h>
#include <psapi.h>

namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
void check(bool ok, const char* reason) {
    if (!ok) {
        std::fprintf(stderr, "FAILED %s\n", reason);
        std::exit(1);
    }
}

bool accessible_name(HWND field, const wchar_t* expected) {
    IAccessible* object{};
    if (FAILED(AccessibleObjectFromWindow(field, OBJID_CLIENT, IID_IAccessible,
                                         reinterpret_cast<void**>(&object)))) return false;
    VARIANT self{};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    BSTR text{};
    object->get_accName(self, &text);
    const bool ok = text && wcscmp(text, expected) == 0;
    SysFreeString(text);
    object->Release();
    return ok;
}

// Compare the visible client surface with a forced complete repaint at the
// same position. This catches missing rows, stale margins and fractional drift.
std::vector<DWORD> capture(HWND view) {
    RECT rect{};
    GetClientRect(view, &rect);
    BITMAPINFO info{};
    auto& head = info.bmiHeader;
    head.biSize = sizeof(head);
    head.biWidth = rect.right;
    head.biHeight = -rect.bottom;
    head.biPlanes = 1;
    head.biBitCount = 32;
    void* data{};
    auto dc = GetDC(view);
    auto buffer = CreateCompatibleDC(dc);
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    check(dc && buffer && bitmap && data, "pixel buffer");
    auto old = SelectObject(buffer, bitmap);
    check(BitBlt(buffer, 0, 0, rect.right, rect.bottom, dc, 0, 0, SRCCOPY) != FALSE, "capture");
    GdiFlush();
    std::vector<DWORD> result(static_cast<size_t>(rect.right)*rect.bottom);
    std::memcpy(result.data(), data, result.size()*sizeof(DWORD));
    SelectObject(buffer, old);
    DeleteObject(bitmap);
    DeleteDC(buffer);
    ReleaseDC(view, dc);
    return result;
}

HWND observedStatus{};
int liveChanges{};
void CALLBACK status_event(HWINEVENTHOOK, DWORD, HWND control, LONG object, LONG child, DWORD, DWORD) {
    if (control == observedStatus && object == OBJID_CLIENT && child == CHILDID_SELF) ++liveChanges;
}

struct InteractionProbe {
    static void run(Clock::time_point start, int glyphPasses) {
        auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.lpfnWndProc = Window::procedure;
        cls.hInstance = instance;
        cls.lpszClassName = L"FW3DocEditInteractionTest";
        check(RegisterClassW(&cls) != 0, "class");
        Window app(instance);
        const auto window = CreateWindowExW(0, cls.lpszClassName, L"", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            0, 0, 1000, 640, nullptr, nullptr, instance, &app);
        check(window != nullptr, "window");
        ShowWindow(window, SW_SHOWNOACTIVATE);
        const auto paint = [&] {
            RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        };
        paint();
        std::printf("first_ms=%.2f dpi=%u\n", elapsed(start), GetDpiForWindow(window));
        const auto sample = [&](const char* label, int count, auto operation) {
            std::vector<double> times;
            times.reserve(count);
            for (int i = 0; i < count; ++i) {
                auto before = Clock::now();
                operation(i);
                paint();
                times.push_back(elapsed(before));
            }
            std::sort(times.begin(), times.end());
            std::printf("%s n=%d median_ms=%.3f p95_ms=%.3f\n", label, count,
                (times[(count-1)/2] + times[count/2])/2, times[(count*95+99)/100-1]);
        };
        std::string source;
        for (int i = 0; i < 50000; ++i) {
            source += std::to_string(i) + " 한글 test 12345 abcdef ";
            source += (i%17 == 0) ? "👩‍💻 🇰🇷\n" : "😀 문서\n";
        }
        auto begin = Clock::now();
        app.start(Action::open, [&source](Result& result) { result.document.text = source; });
        const auto deadline = GetTickCount64() + 10000;
        double longest = 0;
        while (app.action_ && GetTickCount64() < deadline) {
            MSG msg{};
            if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                const auto at = Clock::now();
                DispatchMessageW(&msg);
                longest = std::max(longest, elapsed(at));
            } else Sleep(1);
        }
        paint();
        std::printf("memory_open_ms=%.2f longest_dispatch_ms=%.2f\n", elapsed(begin), longest);
        check(!app.action_ && app.buffer() == source && !app.dirty(), "detached document");
        const auto editor = app.editor_;
        check(sci(editor, SCI_GETLINECOUNT) == 50001 && sci(editor, SCI_GETEOLMODE) == SC_EOL_LF &&
              sci(editor, SCI_GETTABWIDTH) == app.tabWidth_, "lines, EOL and tabs");
        sample("scroll", 100, [&](int) { sci(editor, SCI_LINESCROLL, 0, 3); });
        check(sci(editor, SCI_GETFIRSTVISIBLELINE) >= 300, "scroll");
        RECT client{};
        GetClientRect(editor, &client);
        int partial = 0;
        for (int shift : {1, 6, 19, -8, -18, 75, -75}) {
            sci(editor, SCI_FW3_SCROLLPIXELS, 1, shift);
            RECT dirty{};
            if (GetUpdateRect(editor, &dirty, FALSE) && dirty.bottom-dirty.top < client.bottom) ++partial;
            paint();
            const auto frame = capture(editor);
            InvalidateRect(editor, nullptr, FALSE);
            paint();
            const auto reference = capture(editor);
            check(frame.size() == reference.size() && !frame.empty(), "scroll geometry");
            size_t differences = 0, ink = 0;
            for (size_t i = 0; i < frame.size(); ++i) {
                if ((frame[i] ^ reference[i]) & 0xffffff) ++differences;
                if ((frame[i] ^ frame.front()) & 0xffffff) ++ink;
            }
            if (differences || ink < 100) std::printf("shift=%d different=%zu ink=%zu\n", shift, differences, ink);
            check(!differences && ink >= 100, "scroll paint");
        }
        std::printf("partial_frames=%d/7\n", partial);
        check(partial > 0, "partial scroll");
        const auto originalZoom = app.zoom_;
        const auto originalHeight = sci(editor, SCI_TEXTHEIGHT);
        const auto originalTop = sci(editor, SCI_GETFIRSTVISIBLELINE);
        const auto originalMargin = sci(editor, SCI_GETMARGINWIDTHN, 0);
        const auto originalFrame = capture(editor);
        sample("zoom", 20, [&](int i) { app.command(i % 2 ? zoomOut : zoomIn); });
        check(app.zoom_ == originalZoom && sci(editor, SCI_TEXTHEIGHT) == originalHeight &&
              sci(editor, SCI_GETMARGINWIDTHN, 0) == originalMargin, "zoom");
        sci(editor, SCI_SETFIRSTVISIBLELINE, originalTop);
        paint();
        const auto resetFrame = capture(editor);
        check(resetFrame.size() == originalFrame.size() && std::equal(originalFrame.begin(), originalFrame.end(),
              resetFrame.begin(), [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "zoom reset paint");
        const auto wheelBurst = [&](HWND view, std::initializer_list<int> deltas, bool batch = true) {
            constexpr UINT fence = WM_APP + 0x68a;
            RECT area{};
            GetWindowRect(view, &area);
            for (int delta : deltas)
                check(PostMessageW(view, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, delta),
                                   MAKELPARAM(area.left+10, area.top+10)), "post wheel");
            check(PostMessageW(window, fence, 0, 0), "wheel fence");
            MSG msg{};
            for (;;) {
                const auto ok = batch ? app.next_message(msg) : GetMessageW(&msg, nullptr, 0, 0);
                check(ok > 0, "wheel queue");
                if (msg.hwnd == window && msg.message == fence) break;
                DispatchMessageW(&msg);
            }
        };
        const auto samePixels = [](const auto& a, const auto& b) {
            return !a.empty() && a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                      [](DWORD x, DWORD y) { return !((x^y)&0xffffff); });
        };
        check(originalZoom + 4 <= maximumZoom, "wheel test range");
        std::vector<DWORD> enlarged;
        for (int round = 0; round < 12; ++round) {
            const bool batch = round%4 == 1 || round%4 == 2;
            const auto beginWheel = Clock::now();
            wheelBurst(editor, {120,120,120,120}, batch);
            const double dispatch = elapsed(beginWheel);
            paint();
            const double total = elapsed(beginWheel);
            check(app.zoom_ == originalZoom+4 && sci(editor, SCI_GETZOOM) == app.zoom_, "wheel zoom");
            const auto zoomed = capture(editor);
            if (!round) enlarged = zoomed;
            check(samePixels(enlarged, zoomed), "wheel zoom pixels");
            std::printf("wheel_batch=%d dispatch_ms=%.3f total_ms=%.3f\n", batch, dispatch, total);
            wheelBurst(editor, {-120,-120,-120,-120}, batch);
            sci(editor, SCI_SETFIRSTVISIBLELINE, originalTop);
            paint();
            check(app.zoom_ == originalZoom && samePixels(originalFrame, capture(editor)), "wheel reset pixels");
        }
        wheelBurst(editor, {30, 30, 30});
        check(app.zoom_ == originalZoom, "partial zoom");
        wheelBurst(editor, {30, 240});
        check(app.zoom_ == originalZoom+3, "multiple wheel detents");
        wheelBurst(editor, {3600, -120});
        check(app.zoom_ == maximumZoom-1, "upper zoom reversal");
        wheelBurst(editor, {-3600, 120});
        check(app.zoom_ == minimumZoom+1, "lower zoom reversal");
        app.set_zoom(originalZoom);
        sci(editor, SCI_SETFIRSTVISIBLELINE, originalTop);
        paint();
        // A toolbar command between wheel events must run in its original position.
        for (bool smooth : {true, false}) {
            tv::set_source_smooth_scroll(editor, smooth);
            check(PostMessageW(editor, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, 240), 0) &&
                  PostMessageW(window, WM_COMMAND, resetZoom, 0) &&
                  PostMessageW(editor, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -120), 0), "queued reset");
            wheelBurst(editor, {});
            check(app.zoom_ == -1 && sci(editor, SCI_GETZOOM) == -1, "wheel command ordering");
            app.set_zoom(originalZoom);
        }
        tv::set_source_smooth_scroll(editor, app.smoothScroll_);
        sci(editor, SCI_SETFIRSTVISIBLELINE, originalTop);
        paint();
        std::puts("wheel_zoom=PASS");
        // Toggling the toolbar changes the height without changing the wrap width.
        // Compare retained pixels with an explicit redraw, including the exposed strip.
        for (int i = 0; i < 4; ++i) {
            app.command(toggleFind);
            paint();
            const auto retained = capture(editor);
            InvalidateRect(editor, nullptr, FALSE);
            paint();
            const auto full = capture(editor);
            check(!full.empty() && full.size() == retained.size() &&
                  std::equal(full.begin(), full.end(), retained.begin(),
                      [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "find resize paint");
        }
        // A keyboard switch back to the window must not redirect typing
        // from the search controls into the document.
        const auto secondary = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
            0, 0, 1, 1, window, nullptr, instance, nullptr);
        check(secondary != nullptr, "activation probe");
        ShowWindow(secondary, SW_SHOWNOACTIVATE);
        const auto switchBack = [&](HWND expected) {
            check(GetFocus() == expected, "focus before activation change");
            SetActiveWindow(secondary);
            check(GetActiveWindow() == secondary, "secondary active");
            SetActiveWindow(window);
            std::printf("activation active=%d restored=%d editor=%d\n", GetActiveWindow() == window,
                        GetFocus() == expected, GetFocus() == editor);
            check(GetActiveWindow() == window && GetFocus() == expected, "keyboard return focus");
        };
        app.command(focusFind);
        SetWindowTextW(app.findField_, L"한글 ABC");
        SendMessageW(app.findField_, EM_SETSEL, 1, 4);
        switchBack(app.findField_);
        check(SendMessageW(app.findField_, EM_GETSEL, 0, 0) == MAKELONG(1, 4), "search selection restored");
        app.command(focusReplace);
        switchBack(app.replacement_);
        SetFocus(app.button(findNext));
        switchBack(app.button(findNext));
        app.command(closeFind);
        switchBack(editor);
        DestroyWindow(secondary);
        check(app.buffer(editor) == source, "activation preserves source");
        std::puts("search_reactivate=PASS");
        {
            MarkdownPreview detached(app.core_);
            const auto host = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 10, 10,
                                              window, nullptr, instance, nullptr);
            check(host && detached.canvas.create(host, instance), "preview lifetime host");
            DestroyWindow(host);
            check(!detached.canvas.hwnd(), "destroyed preview handle cleared");
        }
        {
            check(app.add_tab(), "closing tab");
            bool notified = false;
            const SUBCLASSPROC notifyOnClose = [](HWND h, UINT m, WPARAM a, LPARAM b,
                                                  UINT_PTR, DWORD_PTR data) -> LRESULT {
                if (m == WM_DESTROY) {
                    *reinterpret_cast<bool*>(data) = true;
                    SendMessageW(GetParent(h), ui::toolbar_rows_changed, 0, 0);
                    SendMessageW(GetParent(h), WM_COMMAND, zoomIn, 0);
                }
                return DefSubclassProc(h, m, a, b);
            };
            check(SetWindowSubclass(app.editor_, notifyOnClose, 7, reinterpret_cast<DWORD_PTR>(&notified)),
                  "closing notification hook");
            app.close_tab(app.selectedTab_);
            check(notified && app.editor_ == editor && app.zoom_ == originalZoom &&
                  app.buffer(editor) == source, "synchronous notifications during tab teardown");
        }
        std::puts("view_lifetime=PASS");
        // Switching on both optional graphics after painting a plain view
        // must recreate the guides and fold background at the current DPI.
        {
            check(app.add_tab(false), "guide test tab");
            de::Document guideDoc;
            for (int line = 0; line < 100; ++line)
                guideDoc.text += "        한글 abc " + std::to_string(line) + "\n";
            app.reset(std::move(guideDoc), nullptr, {}, {}, false, false);
            const auto pane = app.editor_;
            sci(pane, SCI_SETCARETSTYLE, CARETSTYLE_INVISIBLE);
            sci(pane, SCI_SETINDENT, 4);
            sci(pane, SCI_SETMARGINWIDTHN, 1, 18);
            paint();
            const auto plain = capture(pane);
            sci(pane, SCI_SETINDENTATIONGUIDES, SC_IV_REAL);
            sci(pane, SCI_SETMARGINMASKN, 1, SC_MASK_FOLDERS);
            paint();
            const auto decorated = capture(pane);
            check(!decorated.empty() && !samePixels(plain, decorated), "visible optional graphics");
            app.command(zoomIn);
            paint();
            app.command(zoomOut);
            paint();
            check(samePixels(decorated, capture(pane)), "guide zoom pixels");
            sci(pane, SCI_SETMARGINMASKN, 1, 1);
            sci(pane, SCI_SETINDENTATIONGUIDES, SC_IV_NONE);
            paint();
            check(samePixels(plain, capture(pane)), "plain margin pixels");
            app.close_tab(app.selectedTab_);
            std::puts("optional_graphics=PASS");
        }
        check(app.add_tab(), "tab");
        const auto blank = app.editor_;
        const auto tabFirstLine = sci(editor, SCI_GETFIRSTVISIBLELINE);
        const auto caret = sci(editor, SCI_GETCURRENTPOS);
        const auto checkPane = [&](HWND shown, HWND hidden) {
            check(IsWindowVisible(shown) && !IsWindowVisible(hidden), "single visible document");
            if (GetActiveWindow() == window) check(GetFocus() == shown, "document keyboard focus");
        };
        sample("tabs", 100, [&](int i) {
            app.activate_tab(i % 2);
            checkPane(i % 2 ? blank : editor, i % 2 ? editor : blank);
        });
        check(sci(editor, SCI_GETFIRSTVISIBLELINE) == tabFirstLine &&
              sci(editor, SCI_GETCURRENTPOS) == caret && app.buffer(editor) == source, "retained tab state");
        const auto checkPanePixels = [&](HWND pane) {
            paint();
            const auto switched = capture(pane);
            InvalidateRect(pane, nullptr, FALSE);
            paint();
            const auto full = capture(pane);
            check(!full.empty() && switched.size() == full.size() &&
                  std::equal(switched.begin(), switched.end(), full.begin(),
                      [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "switched pane repaint");
        };
        for (int i = 0; i < 6; ++i) {
            app.activate_tab(i % 2);
            checkPanePixels(app.editor_);
        }
        std::puts("tab_frames=6/6");
        {
            RECT original{};
            GetWindowRect(window, &original);
            const auto resize = [&](int width) {
                SetWindowPos(window, nullptr, 0, 0, width, original.bottom-original.top,
                             SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOZORDER);
                paint();
            };
            resize(app.core_.px(1200));
            RECT before{}, after{};
            GetWindowRect(app.button(toggleWrap), &before);
            check(app.toolbar_.rows() == 1 && IsWindowEnabled(app.button(markdownBold)), "wide markdown tools");
            app.activate_tab(0);
            paint();
            GetWindowRect(app.button(toggleWrap), &after);
            check(EqualRect(&before, &after), "stable wrap command");
            for (const auto& item : inlineFormats)
                check(IsWindowVisible(app.button(item.command)) && !IsWindowEnabled(app.button(item.command)),
                      "unavailable formatting");
            resize(app.core_.px(500));
            check(!IsWindowVisible(app.button(markdownBold)), "compact plain toolbar");
            app.activate_tab(1);
            paint();
            check(IsWindowVisible(app.button(markdownBold)) && IsWindowEnabled(app.button(markdownBold)),
                  "compact markdown toolbar");
            resize(original.right-original.left);
            std::puts("toolbar_switch=PASS");
        }
        sample("find", 30, [&](int) { app.command(toggleFind); });
        check(!app.findOpen_, "find close");
        set_text(blank, "ABC한글😀\nnext");
        const auto seedQuery = [&](int bytes, const wchar_t* expected) {
            sci(blank, SCI_SETSEL, bytes, 0);
            app.command(focusFind);
            check(GetFocus() == app.findField_ && field_text(app.findField_) == expected, "selection query");
            app.command(closeFind);
        };
        seedQuery(1, L"A");
        seedQuery(3, L"ABC");
        seedQuery(6, L"ABC한");
        seedQuery(9, L"ABC한글");
        seedQuery(13, L"ABC한글😀");
        seedQuery(15, L"ABC한글😀"); // Multi-line selection leaves the previous query intact.
        sci(blank, SCI_SETSEL, 3, 9);
        app.command(focusReplace);
        check(GetFocus() == app.replacement_ && field_text(app.findField_) == L"한글" &&
              IsWindowVisible(app.replacement_), "direct replace focus");
        app.command(closeFind);
        set_text(blank, "");
        app.activate_tab(0);
        app.command(focusReplace);
        SetWindowTextW(app.findField_, L"test");
        SetWindowTextW(app.replacement_, L"확인");
        check(accessible_name(app.findField_, L"찾기") &&
              accessible_name(app.replacement_, L"바꿀 내용"), "accessible names");
        SetFocus(app.findField_);
        for (auto next : {app.replacement_, app.button(replaceOne), app.button(replaceAll),
             app.button(findCase), app.button(toggleReplace), app.button(findPrevious),
             app.button(findNext), app.button(closeFind), app.findField_})
            check(app.move_search_focus(GetFocus(), false) && GetFocus() == next, "Tab");
        check(app.move_search_focus(app.findField_, true) && GetFocus() == app.button(closeFind), "Shift+Tab");
        begin = Clock::now();
        app.command(replaceAll);
        const auto dispatch = elapsed(begin);
        double slowest = 0;
        UINT slowestMessage = 0;
        while (app.action_ && elapsed(begin) < 10000) {
            MSG message{};
            if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                const auto at = Clock::now();
                DispatchMessageW(&message);
                const auto duration = elapsed(at);
                if (duration > slowest) { slowest = duration; slowestMessage = message.message; }
            } else Sleep(1);
        }
        check(!app.action_, "replace timeout");
        paint();
        std::printf("replace_50000_ms=%.2f dispatch_ms=%.2f longest_ms=%.2f message=%u\n",
                    elapsed(begin), dispatch, slowest, slowestMessage);
        check(app.dirty() && app.buffer().find("test") == std::string::npos, "replace");
        sci(editor, SCI_UNDO);
        check(!app.dirty() && app.buffer() == source, "undo");
        app.command(closeFind);
        check(GetFocus() == editor, "focus");
        // Check batch folding against the editor's own literal search, including
        // repeated prefixes, expanding folds and non-BMP characters.
        const std::string corpus = "가나 TEST tEsT ssßs Straße KK 😀 Σςσ ABC abc ababababc İ i 한글";
        set_text(editor, corpus);
        for (const auto query : {"test","st","S","ss","ssS","ß","STRASSE","k","😀","Σ","가","한글","abc","abababc","i"}) {
            for (const bool exact : {false, true}) {
                const auto result = de::ReplacePlan(query, "☆", exact)(corpus);
                std::string expected, actual = corpus;
                actual.replace(result.first, result.end-result.first, result.text);
                size_t cursor = 0, count = 0;
                while (cursor < corpus.size()) {
                    Sci_TextToFindFull find{{static_cast<Sci_Position>(cursor), static_cast<Sci_Position>(corpus.size())}, query, {}};
                    const auto at = sci(editor, SCI_FINDTEXTFULL, exact ? SCFIND_MATCHCASE : 0, reinterpret_cast<LPARAM>(&find));
                    if (at < 0) break;
                    expected += corpus.substr(cursor, at-cursor) + "☆";
                    cursor = find.chrgText.cpMax;
                    ++count;
                }
                expected += corpus.substr(cursor);
                check(expected == actual && count == result.count, query);
            }
        }
        set_text(editor, source);
        const auto editorName = app.document_name() + L" 편집";
        const auto previewName = app.document_name() + L" 보기, 읽기 전용";
        check(accessible_name(editor, editorName.c_str()), "editor accessible name");
        const auto editCaret = sci(editor, SCI_GETCURRENTPOS);
        app.command(previewView);
        check(app.active().previewing && app.preview_ && app.active().shares_source(), "shared text preview");
        check(accessible_name(app.preview_, previewName.c_str()), "preview accessible name");
        check(sci(app.preview_, SCI_GETREADONLY) && sci(editor, SCI_GETREADONLY), "source locked");
        sci(app.preview_, SCI_SETSEL, 0, 1);
        sci(app.preview_, SCI_REPLACESEL, 0, reinterpret_cast<LPARAM>("wrong"));
        check(!app.dirty() && app.buffer() == source, "read only source");
        sci(app.preview_, SCI_SETSEL, 2, 1);
        sci(app.preview_, SCI_SETFIRSTVISIBLELINE, 200);
        const auto firstLine = sci(app.preview_, SCI_GETFIRSTVISIBLELINE);
        app.activate_tab(1);
        app.activate_tab(0);
        check(app.active().shares_source() && sci(app.preview_, SCI_GETREADONLY), "tab lock");
        app.command(editView);
        check(!sci(editor, SCI_GETREADONLY) && !app.active().shares_source() &&
              sci(editor, SCI_GETCURRENTPOS) == editCaret && !sci(app.preview_, SCI_GETLENGTH), "detach");
        app.command(previewView);
        check(sci(app.preview_, SCI_GETANCHOR) == 2 && sci(app.preview_, SCI_GETCURRENTPOS) == 1 &&
              sci(app.preview_, SCI_GETFIRSTVISIBLELINE) == firstLine, "preview position");
        app.command(zoomIn);
        app.command(editView);
        check(sci(editor, SCI_GETZOOM) == originalZoom+1, "view to edit zoom");
        app.command(zoomOut);
        app.command(previewView);
        check(sci(app.preview_, SCI_GETZOOM) == originalZoom, "edit to view zoom");
        wheelBurst(app.preview_, {60, 60, 120});
        check(sci(app.preview_, SCI_GETZOOM) == originalZoom+2, "source preview wheel");
        wheelBurst(app.preview_, {-240});
        app.command(editView);
        sci(editor, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("changed"));
        const auto gapBeforeView = sci(editor, SCI_GETGAPPOSITION);
        app.command(previewView);
        check(sci(editor, SCI_GETGAPPOSITION) == gapBeforeView, "preview retains edit gap");
        check(app.active().shares_source() && sci(app.preview_, SCI_GETLENGTH) == source.size()+7, "latest text");
        app.command(editView);
        sci(editor, SCI_UNDO);
        check(!app.dirty() && app.buffer() == source, "undo across preview");
        app.result_.rendered = "rendered only";
        app.display_preview(false);
        check(!app.active().shares_source() && app.buffer(app.preview_) == "rendered only" &&
              app.buffer() == source && sci(app.preview_, SCI_GETREADONLY), "render isolation");
        app.command(editView);
        const auto resources = [](DWORD category) { return GetGuiResources(GetCurrentProcess(), category); };
        const auto gdi = resources(GR_GDIOBJECTS), user = resources(GR_USEROBJECTS);
        for (int i = 0; i < 30; ++i) {
            app.command(focusReplace);
            app.command(closeFind);
            paint();
        }
        const long gdiGrowth = static_cast<long>(resources(GR_GDIOBJECTS))-gdi;
        const long userGrowth = static_cast<long>(resources(GR_USEROBJECTS))-user;
        std::printf("gdi_growth=%ld user_growth=%ld\n", gdiGrowth, userGrowth);
        check(gdiGrowth <= 2 && userGrowth <= 2, "GUI resource growth");
        const auto idle = [](int ms) {
            FILETIME created{}, exited{}, kernel{}, user{};
            const auto cpu = [&] {
                GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
                ULARGE_INTEGER u{}, k{};
                u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
                k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
                return u.QuadPart + k.QuadPart;
            };
            const auto before = cpu();
            const auto end = GetTickCount64() + ms;
            size_t messages{}, timers{};
            double timerWork = 0, longestTimer = 0;
            for (;;) {
                MSG message{};
                while (GetTickCount64() < end && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    ++messages;
                    const auto started = Clock::now();
                    DispatchMessageW(&message);
                    if (message.message == WM_TIMER) {
                        const auto spent = elapsed(started);
                        ++timers;
                        timerWork += spent;
                        longestTimer = std::max(longestTimer, spent);
                    }
                }
                const auto now = GetTickCount64();
                if (now >= end) break;
                MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(end-now), QS_ALLINPUT);
            }
            const auto used = static_cast<double>(cpu() - before) / 10000;
            if (ms >= 2000)
                std::printf("idle_messages=%zu timers=%zu timer_ms=%.2f longest_timer_ms=%.2f\n",
                            messages, timers, timerWork, longestTimer);
            return used;
        };
        idle(500);
        const auto idleCpu = idle(2000);
        std::printf("idle_2000_cpu_ms=%.2f\n", idleCpu);
        check(idleCpu < 500, "idle CPU");
        PROCESS_MEMORY_COUNTERS_EX mem{sizeof(mem)};
        check(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),
                                  sizeof(mem)) != 0, "memory");
        std::printf("private_bytes=%zu\n", static_cast<size_t>(mem.PrivateUsage));
        // Hidden documents must not finish a large rewrap while a different
        // tab is in use. A visible tab must resume from its saved state.
        const auto prior = app.selectedTab_;
        check(app.add_tab(false), "idle test tab");
        auto& tab = app.active();
        de::Document hidden;
        hidden.text = source;
        app.reset(std::move(hidden), nullptr, {}, {}, false, false);
        const auto inactive = tab.editor;
        sci(inactive, SCI_SETWRAPMODE, SC_WRAP_WORD);
        sci(inactive, SCI_SETIDLESTYLING, SC_IDLESTYLING_TOVISIBLE);
        paint();
        const auto index = app.selectedTab_;
        const auto beforeHide = capture(inactive);
        app.activate_tab(prior);
        paint();
        const auto styled = sci(inactive, SCI_GETENDSTYLED);
        check(styled < sci(inactive, SCI_GETLENGTH), "pending background layout");
        const auto background = idle(1600);
        const auto after = sci(inactive, SCI_GETENDSTYLED);
        std::printf("hidden_cpu_ms=%.2f styled=%lld->%lld\n", background,
                    static_cast<long long>(styled), static_cast<long long>(after));
        check(after == styled, "hidden tab deferred");
        const auto resumeStart = Clock::now();
        app.activate_tab(index);
        const auto activated = elapsed(resumeStart);
        UpdateWindow(inactive);
        const auto bodyPainted = elapsed(resumeStart);
        paint();
        std::printf("resume_activate_ms=%.3f body_ms=%.3f total_ms=%.3f\n",
                    activated, bodyPainted-activated, elapsed(resumeStart));
        const auto afterShow = capture(inactive);
        check(beforeHide.size() == afterShow.size() && !afterShow.empty() &&
              std::equal(beforeHide.begin(), beforeHide.end(), afterShow.begin(),
                         [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "resume paint");
        idle(300);
        check(sci(inactive, SCI_GETENDSTYLED) > styled, "resumed layout");
        sci(inactive, SCI_GOTOLINE, 49990);
        paint();
        check(sci(inactive, SCI_GETFIRSTVISIBLELINE) > 49000 && app.buffer() == source, "resumed scroll");
        app.activate_tab(prior);
        app.close_tab(index);
        check(app.selectedTab_ == prior, "return from hidden tab");

        // Check byte positions inside UTF-8 characters, including after an
        // edit before the saved column, line splitting, undo and tab changes.
        const auto probe = app.create_view(true);
        check(probe != nullptr, "column probe");
        // Make a gap near the beginning, middle or end and check both sides
        // against an independent contiguous reference, including split UTF-8.
        for (const auto* sampleText : {"", "a", "WEBVTT\n", "WEBVTT\r\n한글", "  <?xml", "한글😀abc\tA"}) {
            const std::string reference(sampleText);
            const auto bytes = static_cast<LRESULT>(reference.size());
            set_text(probe, reference);
            for (LRESULT at = 0; at <= bytes; ++at) {
                sci(probe, SCI_INSERTTEXT, at, reinterpret_cast<LPARAM>("x"));
                sci(probe, SCI_DELETERANGE, at, 1);
                const auto gap = sci(probe, SCI_GETGAPPOSITION);
                check(Window::buffer(probe) == reference, "split buffer copy");
                for (auto path : {L"draft.txt", L"file.csv", L"doc.fw3doc", L"script.ps1", L"data.json"})
                    check(needs_preview(probe, path) == tv::has_preview(tv::source_format(path, reference)),
                          "preview signature");
                for (LRESULT a = 0; a <= bytes; ++a)
                    for (LRESULT b = a; b <= bytes; ++b) {
                        const auto range = source_range(probe, a, b);
                        const auto expected = std::string_view(reference).substr(a, b-a);
                        check(range.copy() == expected && range.equals(expected) && !range.equals("wrong"),
                              "split range");
                    }
                check(sci(probe, SCI_GETGAPPOSITION) == gap, "undisturbed split buffer");
            }
        }
        for (const std::string& bytes : {std::string("#!/usr/bin/python\n한글"), std::string("  <?xml version='1.0'?>"),
                                         std::string(1200, ' ') + "<?xml", std::string("<") + std::string(1022, 'x') + "😀"}) {
            const auto expected = source_syntax(L"draft", bytes);
            const std::string_view text(bytes);
            for (size_t at = 0; at <= text.size(); ++at)
                check(source_syntax(L"draft", text.substr(0, at), text.substr(at)) == expected, "split syntax");
        }
        std::puts("split_ranges=PASS");
        std::string queryLimit;
        for (int i = 0; i <= maxQueryUnits; ++i) queryLimit += "한";
        set_text(probe, queryLimit);
        sci(probe, SCI_SETSEL, 0, 3 * maxQueryUnits);
        check(selected_query(probe) == std::wstring(maxQueryUnits, L'한'), "UTF-16 query limit");
        sci(probe, SCI_SELECTALL);
        check(selected_query(probe).empty(), "oversized query");
        set_text(probe, std::string(maxQueryUnits+1, 'a'));
        sci(probe, SCI_SELECTALL);
        check(selected_query(probe).empty(), "oversized ASCII query");
        std::string largeLine;
        for (int i = 0; i < 65536; ++i) largeLine += "한글\tabc😀xyz ";
        set_text(probe, largeLine);
        const auto endByte = static_cast<LRESULT>(largeLine.size());
        const auto column = [&](LRESULT at) { return sci(probe, SCI_GETCOLUMN, at); };
        sci(probe, SCI_SETTABWIDTH, 4);
        constexpr LRESULT endColumn = 65536 * 12;
        check(column(endByte) == endColumn, "long line column");
        sample("column_near_end", 64, [&](int i) {
            const auto back = i % 4;
            check(column(endByte - back) == endColumn - back, "nearby column");
        });
        check(column(endByte - 5) == endColumn - 5 &&
              column(endByte - 8) == endColumn - 5, "inside surrogate");
        sci(probe, SCI_SETTABWIDTH, 8);
        check(column(endByte) == 65536 * 16, "changed tab stops");
        sci(probe, SCI_SETTABWIDTH, 4);
        check(column(endByte) == endColumn, "restored tab stops");
        sci(probe, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("ABCD"));
        check(column(endByte + 4) == endColumn + 4, "insert before cached column");
        sci(probe, SCI_UNDO);
        check(column(endByte) == endColumn, "undo before cached column");
        sci(probe, SCI_REDO);
        check(column(endByte + 4) == endColumn + 4, "redo before cached column");
        sci(probe, SCI_DELETERANGE, 0, 4);
        check(column(endByte) == endColumn, "delete before cached column");
        sci(probe, SCI_INSERTTEXT, endByte/2, reinterpret_cast<LPARAM>("\r\n"));
        check(column(endByte + 2) == endColumn/2, "line split");
        sci(probe, SCI_DELETERANGE, endByte/2, 2);
        check(column(endByte) == endColumn, "line join");
        DestroyWindow(probe);

        // Type at both ends and in the middle of a large document. A short
        // dirty strip must not survive a resize, a tab switch or a full paint.
        check(app.add_tab(false), "typing tab");
        de::Document typing;
        typing.text = source;
        app.reset(std::move(typing), nullptr, {}, {}, false, false);
        const auto typingTab = app.selectedTab_;
        const auto typingView = app.editor_;
        sci(typingView, SCI_SETCARETSTYLE, CARETSTYLE_INVISIBLE);
        const auto checkTypingFrame = [&] {
            paint();
            const auto changed = capture(typingView);
            InvalidateRect(typingView, nullptr, FALSE);
            paint();
            const auto full = capture(typingView);
            check(!full.empty() && full.size() == changed.size() &&
                  std::equal(full.begin(), full.end(), changed.begin(),
                      [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "typing repaint");
        };
        RECT initialWindow{};
        GetWindowRect(window, &initialWindow);
        const auto resize = [&](LONG delta) {
            SetWindowPos(window, nullptr, 0, 0, initialWindow.right-initialWindow.left + delta,
                         initialWindow.bottom-initialWindow.top + delta,
                         SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        };
        paint();
        idle(150);
        for (int line : {0, 25000, 49999}) {
            sci(typingView, SCI_GOTOLINE, line);
            paint();
            const auto at = sci(typingView, SCI_GETCURRENTPOS);
            sample("typing", 20, [&](int i) {
                SendMessageW(typingView, WM_CHAR, i%2 ? L'한' : L'A', 1);
            });
            check(sci(typingView, SCI_GETCURRENTPOS) == at+40, "UTF-8 input");
            checkTypingFrame();
            sci(typingView, SCI_DELETERANGE, at, 40);
            paint();
            app.activate_tab(prior);
            paint();
            app.activate_tab(typingTab);
            checkTypingFrame();
            sci(typingView, SCI_SETSEL, at, at+1);
            paint();
            resize(-65);
            checkTypingFrame();
            resize(0);
            checkTypingFrame();
            check(app.buffer() == source, "typing round trip");
        }
        const auto fields = largeLine.substr(0, 8192 * 18);
        set_text(typingView, fields);
        sci(typingView, SCI_SETWRAPMODE, SC_WRAP_NONE);
        sci(typingView, SCI_SETXOFFSET, 0);
        paint();
        const auto right = sci(typingView, SCI_POINTXFROMPOSITION, 0, fields.size()) - 750;
        check(right > 10000, "long tabbed line width");
        sci(typingView, SCI_SETSCROLLWIDTH, right + 1000);
        sci(typingView, SCI_SETSEL, 0, fields.size() - 7);
        for (const auto x : {right/2, right-20, right}) {
            sci(typingView, SCI_SETXOFFSET, x);
            checkTypingFrame();
            check(sci(typingView, SCI_GETXOFFSET) == x, "horizontal scroll position");
        }
        std::puts("horizontal_frames=3/3");
        sci(typingView, SCI_SETSAVEPOINT);
        app.activate_tab(prior);
        app.close_tab(typingTab);
        std::puts("typing_frames=12/12");

        // Repaint repeated isolated emoji, joined clusters, and more colours
        // than the renderer can retain. Changing the target must discard tiles.
        for (int pass = 0; pass < glyphPasses; ++pass) {
            check(app.add_tab(false), "colour glyph tab");
            de::Document glyphs;
            for (int i = 0; i < 100; ++i) {
                glyphs.text += "한글 😀 abcdef 中文\n한글 😀 abcdef 中文\n";
                glyphs.text += "👩‍💻 🇰🇷 👍🏽\n";
                for (auto token : {"🙂", "😎", "🚀", "🍊", "🌳", "🐳", "🍒", "🎈", "🎁"})
                    glyphs.text += std::string("test ") + token + " 글자\n";
            }
            app.reset(std::move(glyphs), nullptr, {}, {}, false, false);
            const auto colourView = app.editor_;
            sci(colourView, SCI_SETCARETSTYLE, CARETSTYLE_INVISIBLE);
            for (int step : {0, 1, -1}) {
                if (step) app.command(step > 0 ? zoomIn : zoomOut);
                for (int line : {0, 3, 9, 18, 0}) {
                    sci(colourView, SCI_SETFIRSTVISIBLELINE, line);
                    paint();
                    const auto visible = capture(colourView);
                    InvalidateRect(colourView, nullptr, FALSE);
                    paint();
                    const auto full = capture(colourView);
                    check(!full.empty() && full.size() == visible.size() &&
                          std::equal(full.begin(), full.end(), visible.begin(),
                              [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "colour glyph paint");
                }
            }
            app.command(zoomIn);
            sci(colourView, SCI_STYLESETITALIC, 0, TRUE);
            app.command(zoomOut);
            paint();
            const auto styledZoom = capture(colourView);
            SendMessageW(colourView, WM_FONTCHANGE, 0, 0);
            paint();
            const auto coldZoom = capture(colourView);
            check(!coldZoom.empty() && coldZoom.size() == styledZoom.size() &&
                  std::equal(coldZoom.begin(), coldZoom.end(), styledZoom.begin(),
                             [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "zoom font change");
            app.close_tab(app.selectedTab_);
            std::puts("colour_glyph_frames=15/15");
        }

        // Recycle layout slots with distinct fragments around the same glyph.
        // A warm frame must match a fresh render after discarding font state.
        check(app.add_tab(false), "fragment test tab");
        de::Document fragments;
        for (int i = 0; i < 240; ++i) {
            const auto n = std::to_string(i);
            fragments.text += n + " 한글 😀 끝 " + n + "\n";
            fragments.text += "😀 문서 " + n + "\n";
            fragments.text += n + " 제목 😀\n";
        }
        app.reset(std::move(fragments), nullptr, {}, {}, false, false);
        const auto fragmentView = app.editor_;
        sci(fragmentView, SCI_SETCARETSTYLE, CARETSTYLE_INVISIBLE);
        for (const int line : {0, 72, 300, 540, 0}) {
            sci(fragmentView, SCI_SETFIRSTVISIBLELINE, line);
            paint();
            InvalidateRect(fragmentView, nullptr, FALSE);
            paint();
            const auto warm = capture(fragmentView);
            SendMessageW(fragmentView, WM_FONTCHANGE, 0, 0);
            paint();
            const auto fresh = capture(fragmentView);
            check(!warm.empty() && warm.size() == fresh.size() &&
                  std::equal(warm.begin(), warm.end(), fresh.begin(),
                      [](DWORD a, DWORD b) { return !((a^b)&0xffffff); }), "reused colour fragments");
        }
        app.close_tab(app.selectedTab_);
        std::puts("fragment_frames=5/5");

        // Use unique files in the isolated benchmark profile. The saved source
        // and recovery copy must agree even if a save finishes in read-only view.
        observedStatus = app.statusLabel_;
        check(IsWindowVisible(observedStatus) && !(GetWindowLongPtrW(observedStatus, GWL_STYLE) & WS_TABSTOP),
              "visible status without tab stop");
        const auto hook = SetWinEventHook(EVENT_OBJECT_LIVEREGIONCHANGED, EVENT_OBJECT_LIVEREGIONCHANGED,
            nullptr, status_event, GetCurrentProcessId(), GetCurrentThreadId(), WINEVENT_OUTOFCONTEXT);
        check(hook != nullptr, "live event hook");
        check(app.add_tab(), "status tab");
        const auto statusTab = app.selectedTab_;
        set_text(app.editor_, "abc 한글\n한글");
        sci(app.editor_, SCI_GOTOPOS, 0);
        app.command(focusFind);
        SetWindowTextW(app.findField_, L"없는 검색어");
        app.command(findNext);
        paint();
        idle(60);
        check(accessible_name(observedStatus, L"일치하는 항목이 없습니다.") && liveChanges == 1,
              "accessible empty result");
        for (int i = 0; i < 100; ++i) app.status();
        app.command(findNext);
        idle(60);
        const bool keptSearchFocus = GetFocus() == app.findField_;
        std::printf("search_live_events=%d field_focus=%d active_window=%d\n",
                    liveChanges, int(keptSearchFocus), int(GetActiveWindow() == window));
        check(liveChanges == 1, "no duplicate announcements");
        check(keptSearchFocus, "repeated search retains keyboard focus");
        SetWindowTextW(app.findField_, L"한글");
        app.command(findNext);
        paint();
        idle(60);
        check(accessible_name(observedStatus, L"검색 결과  ·  1행, 5열") && liveChanges == 2, "first hit");
        app.command(findNext);
        paint();
        idle(60);
        check(accessible_name(observedStatus, L"검색 결과  ·  2행, 1열") && liveChanges == 3, "next hit");
        app.command(closeFind);
        check(GetFocus() == app.editor_ && field_text(observedStatus).starts_with(L"편집"), "restore editor status");
        check(UnhookWinEvent(hook), "unhook");
        const auto longStatus = std::wstring(12, L'한') + L"  ·  긴 알림의 마지막 글자";
        app.searchNote_ = longStatus;
        const auto statusWidth = initialWindow.right - initialWindow.left;
        SetWindowPos(window, nullptr, 0, 0, app.core_.px(340), 640,
                     SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        app.status();
        paint();
        RECT label{};
        GetWindowRect(observedStatus, &label);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&label), 2);
        check(label.left >= 0 && label.right <= app.status_.right - app.core_.px(150) &&
              label.top >= app.status_.top && label.bottom == app.status_.bottom &&
              label.right > label.left && accessible_name(observedStatus, longStatus.c_str()),
              "narrow status geometry and full name");
        app.searchNote_.clear();
        SetWindowPos(window, nullptr, 0, 0, statusWidth, initialWindow.bottom - initialWindow.top,
                     SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        paint();
        app.close_tab(statusTab);
        std::puts("accessible_search_status=PASS");
        {
            // Verify the exact-search shortcut against the ordinal Windows
            // implementation, including non-ASCII case mapping and NUL data.
            std::wstring corpus;
            for (unsigned ch = 0; ch <= 0xffff; ++ch) corpus += static_cast<wchar_t>(ch);
            corpus += L"한글 한글 한글 2026-12-29 10.25\t문서/번호_01 漢字 中文 😀 한글a 한글A abc ABC";
            corpus += std::wstring(66, L'가') + L"나";
            const auto compareOrdinal = [&](const std::wstring& needle) {
                const tv::TextQuery query(needle, false);
                for (size_t from = 0; from < corpus.size();) {
                    const auto expected = FindStringOrdinal(FIND_FROMSTART, corpus.data() + from,
                        static_cast<int>(corpus.size() - from), needle.data(), static_cast<int>(needle.size()), TRUE);
                    const auto position = query.next(corpus, from);
                    check(position == (expected < 0 ? corpus.npos : from + expected), "ordinal search offset");
                    if (position == corpus.npos) break;
                    from = position + 1;
                }
            };
            for (auto needle : {L"가", L"힣", L"一", L"鿿", L"한글", L"한글 한글", L"2026-12-29",
                                L"10.25", L"\t문서/번호_01", L"漢字", L"中文", L"😀", L"한글A",
                                L"ABC", L"i", L"Σ", L"결과 없음", L"0", L"9", L"/", L" ", L"_"})
                compareOrdinal(needle);
            compareOrdinal(std::wstring(32, L'가'));
            compareOrdinal(std::wstring(33, L'가'));
            std::puts("ordinal_search=PASS");
            tv::Document boundary;
            boundary.text = std::wstring(65535, L'x') + L"😀한글" + std::wstring(65535, L'y') + L"AbC";
            std::stop_source stop;
            for (auto term : {L"😀한글", L"한글", L"yabc", L"ABC", L"없음"}) {
                const tv::TextQuery query(term, false);
                const tv::FindIndex single(boundary, query, false, {});
                const tv::FindIndex chunks(boundary, query, false, stop.get_token());
                check(chunks.count() == single.count() && (!single.count() ||
                      chunks.match(boundary, 0) == single.match(boundary, 0)), "search chunk boundary");
            }
        }
        const auto draft = de::new_backup_path();
        auto path = draft;
        path.replace_extension(L".txt");
        fs::create_directories(draft.parent_path());
        const std::string initial = "한글 😀\r\n\tline 2\r\n";
        const std::string updated = "edited " + initial;
        (void)de::save(path, initial, {CP_UTF8, true}, false);
        check(app.add_tab(), "save test tab");
        auto& rendered = app.result_.markdown.emplace();
        rendered.format = tv::Format::markdown;
        rendered.preview.rows.emplace_back(1).cells.push_back({{L"ABC"}, {L"한글😀"}});
        rendered.preview.rows.emplace_back(2).cells.push_back({{L"한글"}});
        app.display_preview(false);
        paint();
        auto& canvas = app.active().markdown->canvas;
        const auto surface = canvas.hwnd();
        wheelBurst(surface, {120, 120});
        paint();
        check(app.zoom_ == originalZoom+2, "markdown wheel zoom");
        wheelBurst(surface, {-240});
        paint();
        check(app.zoom_ == originalZoom, "markdown wheel reset");
        RECT page{};
        GetClientRect(surface, &page);
        SendMessageW(surface, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(page.right - 5, 10));
        SendMessageW(surface, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(0, 10));
        SendMessageW(surface, WM_LBUTTONUP, 0, MAKELPARAM(0, 10));
        check(canvas.selected_content(6).empty() && canvas.selected_content(7) == L"ABC한글😀",
              "markdown selection limit across runs");
        app.command(focusFind);
        check(field_text(app.findField_) == L"ABC한글😀", "markdown selection query");
        SetWindowTextW(app.findField_, L"한글");
        app.command(findNext);
        check(accessible_name(observedStatus, L"검색 결과 1 / 2"), "markdown first result");
        app.command(findPrevious);
        check(accessible_name(observedStatus, L"검색 결과 2 / 2"), "markdown wrapped result");
        app.command(closeFind);
        std::puts("selection_queries=PASS");
        check(accessible_name(app.active().display(), (app.document_name() + L" 보기, 읽기 전용").c_str()),
              "markdown accessible name");
        app.command(editView);
        app.result_.markdown.reset();
        {
            std::wstring body;
            for (int i = 0; i < 50000; ++i) {
                body += L"한글 **Match** abcdefghijklmnopqrstuvwxyz 😀";
                if (i == 24005) body += L" 유일한 **결과**";
                if (i == 49999) body += L" 마지막 **항목**";
                body += L"\n";
            }
            app.result_.markdown = tv::markdown_draft(std::move(body), L".fw3doc");
            app.display_preview(false);
            paint();
            const auto tabIndex = app.selectedTab_;
            auto& md = *app.active().markdown;
            app.command(focusFind);
            const auto waitForQuery = [&] {
                const auto deadline = GetTickCount64() + 10000;
                while (app.markdownSearch_ && GetTickCount64() < deadline) idle(5);
                check(!app.markdownSearch_ && md.matches.has_value(), "background query completion");
            };
            SetWindowTextW(app.findField_, L"Match");
            const auto beforeIndex = Clock::now();
            const tv::FindIndex reference(*md.document, tv::TextQuery(L"Match", false), true, {});
            const auto syncMs = elapsed(beforeIndex);
            check(reference.count() == 50000, "markdown reference count");
            const auto beforeQuery = Clock::now();
            app.command(findNext);
            const auto dispatchMs = elapsed(beforeQuery);
            check(app.markdownSearch_ && !app.action_, "independent markdown query");
            app.command(findNext);
            waitForQuery();
            check(md.matches->count() == reference.count() && md.match == 1, "pending forward navigation");
            std::printf("markdown_find_sync_ms=%.3f dispatch_ms=%.3f ready_ms=%.3f\n",
                        syncMs, dispatchMs, elapsed(beforeQuery));
            const auto originalRow = md.canvas.first_row();
            // Alternate the first-result notification and waiting for the full
            // index, using the same worker, document, query and window.
            for (int round = 0; round < 8; ++round) for (const bool backwards : {false, true}) {
                const bool waitForIndex = round % 4 == 0 || round % 4 == 3;
                md.canvas.go_to_preview_row(backwards ? 24010 : 24000);
                SetWindowTextW(app.findField_, backwards ? L"결과" : L"유일한 결과");
                paint();
                const auto started = Clock::now();
                app.command(backwards ? findPrevious : findNext);
                auto task = app.markdownSearch_;
                check(task != nullptr, "first result task");
                const auto until = GetTickCount64() + 10000;
                while (!app.pendingHighlight_ && app.markdownSearch_ && GetTickCount64() < until) {
                    MSG msg{};
                    if (PeekMessageW(&msg, window, markdownFindReady, markdownFindReady, PM_REMOVE)) {
                        if (!waitForIndex || task->ready.load(std::memory_order_acquire)) DispatchMessageW(&msg);
                    } else MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_POSTMESSAGE);
                }
                paint();
                const double firstMs = elapsed(started);
                const auto partial = app.pendingHighlight_;
                check((partial || md.matches) && md.canvas.first_row() == task->first.row, "first result visible");
                const auto firstFrame = capture(md.canvas.hwnd());
                waitForQuery();
                paint();
                const double completeMs = elapsed(started);
                // Force the indexed path even when promotion needs no repaint.
                InvalidateRect(md.canvas.hwnd(), nullptr, FALSE);
                paint();
                const auto finalFrame = capture(md.canvas.hwnd());
                md.canvas.set_find(nullptr);
                paint();
                const auto clearFrame = capture(md.canvas.hwnd());
                check(clearFrame.size() == firstFrame.size() && !std::equal(firstFrame.begin(), firstFrame.end(),
                      clearFrame.begin(), [](DWORD a,DWORD b){ return !((a^b)&0xffffff); }), "visible highlight");
                check(task->firstReady.load() && md.matches->count() == 1 &&
                      task->first == md.matches->match(*md.document, 0) &&
                      (!partial || *partial == task->first), "early match and final index agree");
                check(!firstFrame.empty() && firstFrame.size() == finalFrame.size() &&
                      std::equal(firstFrame.begin(),firstFrame.end(),finalFrame.begin(),
                                 [](DWORD a,DWORD b){ return !((a^b)&0xffffff); }), "first highlight pixels");
                check(!app.pendingHighlight_ && accessible_name(observedStatus, L"검색 결과 1 / 1"),
                      "final result announced");
                std::printf("markdown_first reverse=%d wait=%d early=%d paint_ms=%.3f complete_with_capture_ms=%.3f\n",
                            backwards, waitForIndex, partial.has_value(), firstMs, completeMs);
            }
            md.canvas.go_to_preview_row(0);
            SetWindowTextW(app.findField_, L"마지막 항목");
            const auto farStart = Clock::now();
            app.command(findNext);
            const auto distant = app.markdownSearch_;
            waitForQuery();
            paint();
            std::printf("markdown_last_ms=%.3f\n", elapsed(farStart));
            check(distant && !distant->firstReady.load() && md.matches->count() == 1 &&
                  md.matches->match(*md.document, 0).row == reference.match(*md.document, 49999).row,
                  "last row across formatting");
            md.canvas.go_to_preview_row(0);
            SetWindowTextW(app.findField_, L"유일한");
            app.command(findNext);
            waitForQuery();
            check(md.matches->count() == 1 &&
                  md.canvas.first_row() == md.matches->match(*md.document, 0).row, "distant fallback");
            md.canvas.go_to_preview_row(0);
            SetWindowTextW(app.findField_, L"한글");
            app.command(findPrevious);
            const auto wrapped = app.markdownSearch_;
            waitForQuery();
            check(wrapped && wrapped->firstReady.load() && md.match == 49999 &&
                  wrapped->first == md.matches->match(*md.document, md.match), "reverse wrap");
            SetWindowTextW(app.findField_, L"존재하지 않는 문자열");
            app.command(findNext);
            waitForQuery();
            check(!md.matches->count() && app.noMatch_ && !app.pendingHighlight_, "no early or final match");
            md.canvas.go_to_preview_row(originalRow);
            for (int i = 0; i < 24; ++i) {
                const auto stale = L"취소할 검색어 " + std::to_wstring(i);
                SetWindowTextW(app.findField_, stale.c_str());
                app.command(findNext);
            }
            SetWindowTextW(app.findField_, L"old query");
            app.command(findNext);
            auto obsolete = app.markdownSearch_;
            SetWindowTextW(app.findField_, L"한글");
            check(obsolete && obsolete->cancellation.stop_requested() && !md.matches, "edit cancels old query");
            const auto firstRow = md.canvas.first_row();
            app.command(findPrevious);
            waitForQuery();
            check(md.matches->count() == 50000 && md.match == (firstRow+49999)%50000 &&
                  md.matches->match(*md.document, md.match).offset == 0, "replacement query and reverse navigation");
            SetWindowTextW(app.findField_, L"abcdefghijklmnopqrstuvwxyz");
            app.command(findNext);
            auto switched = app.markdownSearch_;
            app.activate_tab(0);
            check(switched && switched->cancellation.stop_requested() && !app.markdownSearch_,
                  "tab switch cancels query");
            app.activate_tab(tabIndex);
            app.command(findNext);
            app.command(closeFind);
            idle(50);
            check(!app.markdownSearch_ && !md.matches && app.searchNote_.empty(), "no late result");
            app.command(focusFind);
            SetWindowTextW(app.findField_, L"Match");
            app.command(findNext);
            auto editing = app.markdownSearch_;
            app.command(editView);
            check(editing && editing->cancellation.stop_requested() && !app.markdownSearch_,
                  "editing cancels preview query");
            app.command(closeFind);
            app.result_.markdown.reset();
            std::puts("markdown_async=PASS");
        }
        de::BackupInfo backup{};
        backup.copy = draft;
        backup.original = path;
        app.reset(de::load(path), nullptr, std::move(backup), {}, false, false);
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("edited "));
        app.command(previewView);
        check(app.active().shares_source() && app.dirty(), "dirty shared preview");
        check(accessible_name(app.editor_, (path.filename().native() + L" 편집").c_str()) &&
              accessible_name(app.preview_, (path.filename().native() + L" 보기, 읽기 전용").c_str()),
              "updated document names");
        const auto sharedTab = app.selectedTab_;
        const auto sharedView = app.preview_;
        app.activate_tab(0);
        checkPane(app.editor_, sharedView);
        app.activate_tab(sharedTab);
        checkPane(sharedView, app.editor_);
        checkPanePixels(sharedView);
        sci(sharedView, SCI_SETSEL, 7, 13);
        app.command(focusFind);
        check(field_text(app.findField_) == L"한글", "shared preview selection query");
        app.command(closeFind);
        check(app.active().shares_source() && app.dirty() && app.buffer(sharedView) == updated,
              "shared preview after switching tabs");
        app.flush_backup(app.active());
        app.backupWriter_.finish();
        app.collect_backups();
        {
            const auto recovered = de::read_backup(draft);
            check(recovered.info.edited && recovered.text == updated &&
                  de::load(path).text == initial, "preview draft before save");
        }
        app.save(false);
        const auto timeout = GetTickCount64() + 10000;
        while (app.action_ && GetTickCount64() < timeout) idle(10);
        check(!app.action_ && !app.dirty() && app.active().shares_source() &&
              sci(app.preview_, SCI_GETREADONLY), "saved preview lock");
        app.backupWriter_.finish();
        app.collect_backups();
        const auto saved = de::load(path);
        const auto recovered = de::read_backup(draft);
        check(saved.text == updated && saved.encoding.bom && !recovered.info.edited &&
              recovered.text == updated && recovered.info.originalStamp.has_value(), "saved preview bytes");
        app.command(editView);
        sci(app.editor_, SCI_UNDO);
        check(app.dirty() && app.buffer() == initial && de::load(path).text == updated, "undo after preview save");
        sci(app.editor_, SCI_REDO);
        check(!app.dirty() && app.buffer() == updated, "redo to save point");
        // Lock the old draft, deliver the real timer, then advance only its
        // deadline to exercise the retry without sleeping for 30 seconds.
        const HANDLE blocked = CreateFileW(draft.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(blocked != INVALID_HANDLE_VALUE, "locked recovery file");
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("retry "));
        const auto attempt = GetTickCount64();
        app.active().backupDeadline = attempt;
        SendMessageW(window, WM_TIMER, backupTimer, 0);
        app.backupWriter_.wait_for_copy(draft);
        app.collect_backups();
        CloseHandle(blocked);
        check(app.active().backupFailed && app.active().backupDeadline >= attempt + backupRetryDelay &&
              app.active().savedRevision != app.active().revision && !app.active().queuedRevision &&
              de::read_backup(draft).text == updated, "failed automatic backup scheduled");
        app.command(previewView);
        app.command(editView);
        check(app.active().backupFailed && accessible_name(app.statusLabel_, L"복구본을 자동 저장할 수 없습니다."),
              "accessible warning survives view change");
        app.active().backupDeadline = GetTickCount64();
        SendMessageW(window, WM_TIMER, backupTimer, 0);
        app.backupWriter_.wait_for_copy(draft);
        app.collect_backups();
        check(!app.active().backupFailed && app.active().savedRevision == app.active().revision &&
              !app.active().backupDeadline && de::read_backup(draft).text == "retry " + updated &&
              de::load(path).text == updated, "automatic backup retry completed");
        check(field_text(app.statusLabel_).starts_with(L"편집"), "retry clears accessible warning");
        std::puts("backup_timer_retry=PASS");

        std::puts("shared_preview_save=PASS");

        // A failed write must leave the last readable revision intact. Issue
        // the read immediately after queueing, without stopping the writer.
        {
            de::BackupWriter writer;
            const auto copy = de::new_backup_path();
            const auto original = copy.parent_path() / L"새 문서.txt";
            const auto submit = [&](uint64_t revision, std::string bytes, bool baseline = false) {
                writer.submit(window, WM_NULL, {{copy, original, L"새 문서.txt", {}, true},
                                                std::move(bytes), baseline, revision});
            };
            const auto checkResult = [&](uint64_t revision, bool expected) {
                writer.wait_for_copy(copy);
                const auto results = writer.take_results();
                check(!results.empty() && results.back().revision == revision &&
                      results.back().saved == expected, "backup revision result");
            };
            submit(1, initial);
            checkResult(1, true);
            submit(2, std::string("A\0B", 3));
            checkResult(2, false);
            submit(3, std::string("\xf0\x9f\x98", 3));
            checkResult(3, false);
            check(de::read_backup(copy).text == initial, "invalid backup preserved previous draft");
            for (int i = 4; i <= 35; ++i) submit(i, std::to_string(i) + updated);
            checkResult(35, true);
            submit(0, "baseline", true);
            writer.wait_for_copy(copy);
            check(writer.take_results().empty() && de::read_backup(copy).text == "35" + updated,
                  "baseline does not overwrite latest draft");
            {
                const HANDLE locked = CreateFileW(copy.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                check(locked != INVALID_HANDLE_VALUE, "lock isolated draft");
                submit(36, "locked");
                checkResult(36, false);
                CloseHandle(locked);
            }
            check(de::read_backup(copy).text == "35" + updated, "locked draft preserved");
            submit(37, updated);
            checkResult(37, true);
            check(de::read_backup(copy).text == updated, "backup retry");
            writer.finish();
            check(de::named_backup_path(original) == copy, "first save retains GUID recovery path");
            const auto fresh = copy.parent_path() / L"다른 파일.txt";
            const auto named = de::named_backup_path(fresh);
            check(named != copy && named.stem().native().size() == 64, "new named recovery path");
            check(fs::remove(copy), "backup cleanup");
            std::puts("backup_validation_retry=PASS");
        }
        // The other tabs contain synthetic rendering fixtures, not recovery data.
        for (auto& tab : app.documents_) {
            if (&tab == &app.active()) continue;
            tab.discardedRevision = tab.revision;
            tab.backupDeadline = 0;
            sci(tab.editor, SCI_SETSAVEPOINT);
        }
        const auto session = fw3::data::directory(de::settings) / (de::test_session_name() + L".bin");
        check(!fs::exists(session) && de::write_session({}), "isolated empty session");
        const auto lockFile = [](const fs::path& file) {
            const auto handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            check(handle != INVALID_HANDLE_VALUE, "lock close fixture");
            return handle;
        };
        static int warnings{};
        const auto dismiss = [](HWND owner, UINT, UINT_PTR, DWORD) {
            const auto dialog = GetLastActivePopup(owner);
            wchar_t type[32]{};
            if (dialog != owner && GetWindow(dialog, GW_OWNER) == owner &&
                GetClassNameW(dialog, type, 32) && wcscmp(type, L"#32770") == 0) {
                ++warnings;
                SendMessageW(dialog, WM_CLOSE, 0, 0);
            }
        };
        const auto attemptClose = [&](int expectedBlocks) {
            const auto before = Clock::now();
            SendMessageW(window, WM_CLOSE, 0, 0);
            const double returned = elapsed(before);
            check(IsWindow(window) && app.action_ == Action::exit && sci(app.editor_, SCI_GETREADONLY),
                  "asynchronous close gate");
            SendMessageW(window, WM_CLOSE, 0, 0);
            check(SetTimer(window, 41542, 20, dismiss) != 0, "warning timer");
            double finishMs = 0, longestBlock = 0;
            int blocks = 0;
            bool yieldedPaint = false;
            MSG msg{};
            if (app.closeCopy_) InvalidateRect(window, nullptr, FALSE);
            while (IsWindow(window) && app.action_) {
                check(elapsed(before) < 10000, "close timeout");
                if (app.closeCopy_) {
                    check(app.next_message(msg) > 0, "close copy message");
                    const auto begin = Clock::now();
                    DispatchMessageW(&msg);
                    if (msg.message == copyCloseBlock) {
                        longestBlock = std::max(longestBlock, elapsed(begin));
                        ++blocks;
                    } else if (msg.message == WM_PAINT && blocks < 32) yieldedPaint = true;
                } else if (PeekMessageW(&msg, window, completed, completed, PM_REMOVE)) {
                    const auto begin = Clock::now();
                    DispatchMessageW(&msg);
                    finishMs += elapsed(begin);
                } else Sleep(1);
            }
            if (IsWindow(window)) KillTimer(window, 41542);
            if (IsWindow(window)) {
                check(blocks == expectedBlocks && yieldedPaint, "large close yields before snapshot completes");
                std::printf("close blocks=%d longest_ms=%.3f paint=%d\n", blocks, longestBlock, yieldedPaint);
            } else check(blocks == 0, "unchanged retry reuses saved draft");
            std::printf("close dispatch_ms=%.3f finish_ms=%.3f total_ms=%.3f warnings=%d\n",
                        returned, finishMs, elapsed(before), warnings);
        };
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("close "));
        std::string large;
        for (size_t i = 0; i < 32 * 1024; ++i) {
            large.append(1023, 'x');
            large += '\n';
        }
        // A four-byte scalar straddles a 1 MiB boundary. Put the edit gap
        // inside the following block, away from either end of the document.
        large.replace(1024 * 1024 - 1, 4, "😀");
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>(large.c_str()));
        sci(app.editor_, SCI_INSERTTEXT, 1500000, reinterpret_cast<LPARAM>("한글"));
        large.insert(1500000, "한글");
        const auto finalText = large + "close retry " + updated;
        check(app.buffer() == finalText, "large draft fixture");
        {
            const auto testDraft = de::new_backup_path();
            auto& tab = app.active();
            tab.backupPath = testDraft;
            const auto replaceFirst = [&](const char* value) {
                sci(tab.editor, SCI_SETTARGETRANGE, 0, 1);
                sci(tab.editor, SCI_REPLACETARGET, 1, reinterpret_cast<LPARAM>(value));
            };
            const auto tick = [&] {
                tab.backupDeadline = GetTickCount64();
                SendMessageW(window, WM_TIMER, backupTimer, 0);
            };
            const auto step = [&] {
                MSG msg{};
                check(PeekMessageW(&msg, window, copyAutoBlock, copyAutoBlock, PM_REMOVE), "autosave continuation");
                const auto startBlock = Clock::now();
                DispatchMessageW(&msg);
                return elapsed(startBlock);
            };
            tick();
            check(app.autoCopy_ && !app.action_ && !sci(tab.editor, SCI_GETREADONLY), "autosave permits editing");
            step();
            check(app.autoCopy_ && app.autoCopy_->bytes.size() == backupBlockBytes, "first autosave block");
            replaceFirst("A");
            step();
            check(!app.autoCopy_ && tab.backupDeadline && !fs::exists(testDraft) && !tab.queuedRevision,
                  "same-length edit cancels partial draft");
            for (int i = 0; i < 8; ++i) {
                const bool blocked = i % 4 == 0 || i % 4 == 3;
                const char first[] = {static_cast<char>('B' + i), 0};
                replaceFirst(first);
                tab.backupLimit = GetTickCount64() + backupMaxDelay;
                if (blocked) tab.backupLimit = GetTickCount64();
                const auto before = Clock::now();
                tick();
                const auto dispatch = elapsed(before);
                check(app.autoCopy_.has_value() != blocked, "backup deadline mode");
                const auto current = app.selectedTab_;
                if (i == 1) app.activate_tab(0);
                double longest = dispatch;
                int blocks = 0;
                while (app.autoCopy_) {
                    longest = std::max(longest, step());
                    ++blocks;
                }
                const auto queued = elapsed(before);
                if (i == 1) app.activate_tab(current);
                check(blocks == (blocked ? 0 : 33) && tab.queuedRevision == tab.revision &&
                      !tab.backupDeadline, "complete automatic snapshot");
                app.backupWriter_.wait_for_copy(testDraft);
                app.collect_backups();
                const auto stored = de::read_backup(testDraft);
                check(tab.savedRevision == tab.revision && stored.text.size() == finalText.size() &&
                      stored.text.front() == first[0] &&
                      std::string_view(stored.text).substr(1) == std::string_view(finalText).substr(1),
                      "automatic draft exact bytes");
                std::printf("autosave blocks=%d dispatch_ms=%.3f longest_ms=%.3f queued_ms=%.3f\n",
                            blocks, dispatch, longest, queued);
            }
            replaceFirst("x");
            tab.backupPath = draft;
            check(fs::remove(testDraft) && app.buffer() == finalText, "restore large fixture");
            tick();
            step();
            check(app.autoCopy_.has_value(), "interrupted autosave before close");
            std::puts("autosave_revision=PASS");
        }
        auto lock = lockFile(draft);
        attemptClose(32); // Reuse the first block already copied by autosave.
        CloseHandle(lock);
        check(warnings == 1 && IsWindow(window) && !sci(app.editor_, SCI_GETREADONLY) &&
              app.buffer() == finalText && app.active().backupDeadline && de::read_session().empty() &&
              de::read_backup(draft).text == "retry " + updated, "failed recovery prevented close");
        const auto primary = app.selectedTab_;
        check(app.add_tab(), "autosave tab close fixture");
        const auto retiring = de::new_backup_path();
        app.active().backupPath = retiring;
        const auto retiringText = large.substr(0, 2 * 1024 * 1024) + "retiring";
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>(retiringText.c_str()));
        sci(app.editor_, SCI_SETSAVEPOINT);
        app.active().backupDeadline = GetTickCount64();
        SendMessageW(window, WM_TIMER, backupTimer, 0);
        MSG pendingBlock{};
        check(PeekMessageW(&pendingBlock, window, copyAutoBlock, copyAutoBlock, PM_REMOVE), "tab close block");
        DispatchMessageW(&pendingBlock);
        check(app.autoCopy_ && app.autoCopy_->bytes.size() == backupBlockBytes, "tab close partial copy");
        app.close_tab(app.selectedTab_);
        check(!app.autoCopy_ && app.selectedTab_ == primary, "tab close cancels continuation");
        check(PeekMessageW(&pendingBlock, window, copyAutoBlock, copyAutoBlock, PM_REMOVE), "stale block");
        DispatchMessageW(&pendingBlock);
        app.backupWriter_.wait_for_copy(retiring);
        app.collect_backups();
        check(de::read_backup(retiring).text == retiringText && app.buffer() == finalText,
              "tab close finishes suffix before destroying editor");
        std::puts("autosave_tab_close=PASS");
        check(app.add_tab(), "second unsaved draft");
        const auto extraDraft = de::new_backup_path();
        app.active().backupPath = extraDraft;
        const auto extra = large.substr(0, 2 * 1024 * 1024) + "second";
        sci(app.editor_, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>(extra.c_str()));
        app.activate_tab(primary);
        lock = lockFile(session);
        attemptClose(36);
        CloseHandle(lock);
        check(warnings == 2 && IsWindow(window) && !sci(app.editor_, SCI_GETREADONLY) &&
              app.buffer() == finalText && de::read_session().empty() &&
              de::read_backup(draft).text == finalText, "failed session prevented close");
        sci(app.editor_, SCI_SETSEL, 2, 7);
        attemptClose(0);
        const auto tabs = de::read_session();
        check(std::count_if(tabs.begin(), tabs.end(), [&](const auto& tab) {
            return !tab.selected && tab.recovery && tab.backup == extraDraft && tab.original.empty();
        }) == 1 && de::read_backup(extraDraft).text == extra, "second draft roundtrip");
        check(!IsWindow(window) && warnings == 2 && std::count_if(tabs.begin(), tabs.end(), [&](const auto& tab) {
            return tab.selected && tab.recovery && tab.backup == draft && tab.original == path &&
                   tab.caret == 7 && tab.anchor == 2;
        }) == 1 && de::read_backup(draft).text == finalText && de::load(path).text == updated,
              "session and recovery after close retry");
        check(fs::remove(session) && fs::remove(path) && fs::remove(draft), "isolated fixture cleanup");
        std::puts("close_failure_retry=PASS");
        // Synthetic tabs can create their own timed backups during a long run.
        for (const auto& info : de::read_history()) {
            check(info.copy.parent_path() == draft.parent_path() && info.available &&
                  fs::remove(info.copy), "isolated timed backup cleanup");
        }
        check(fs::remove(draft.parent_path()), "empty fixture directory");
    }
};
}

int main(int argc, char** argv) {
    std::setbuf(stdout, nullptr);
    const auto start = Clock::now();
    check(SUCCEEDED(OleInitialize(nullptr)), "OLE");
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES |
        ICC_TAB_CLASSES | ICC_TREEVIEW_CLASSES};
    check(InitCommonControlsEx(&controls) != FALSE, "common controls");
    InteractionProbe::run(start, argc == 2 && std::string_view(argv[1]) == "--stress-glyphs" ? 16 : 1);
    OleUninitialize();
    std::puts("PASS");
}
