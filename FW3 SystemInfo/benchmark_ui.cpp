#include "disk_benchmark.hpp"
#include "program_ui.hpp"
#include "Fw3Save.hpp"

#include <thread>

namespace sysinfo {
namespace {

namespace ui = fw3::ui;
constexpr int resource = 115, folder_id = 1140, choose_id = 1141, size_id = 1142,
              progress_id = 1143, status_id = 1144;
constexpr UINT_PTR progress_timer = 1;

struct Dialog {
    ui::DialogAppearance appearance;
    fs::path folder;
    Text status;
    std::atomic<unsigned> progress{};
    std::atomic<bool> finished{};
    bool closing = false;
    std::jthread worker;

    explicit Dialog(ui::Theme theme) : appearance(theme) {}
};

void set_busy(HWND hwnd, bool busy) {
    for (const int id : {IDOK, choose_id, size_id}) EnableWindow(GetDlgItem(hwnd, id), !busy);
    SetDlgItemTextW(hwnd, IDCANCEL, busy ? L"측정 취소" : L"닫기");
    EnableWindow(GetDlgItem(hwnd, IDCANCEL), TRUE);
}

INT_PTR CALLBACK benchmark_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<Dialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        ui::style_progress(dialog->appearance.core, GetDlgItem(hwnd, progress_id), L"디스크 측정 진행률");
        (void)ui::style_button(GetDlgItem(hwnd, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(hwnd, choose_id), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, IDCANCEL), ui::Button::secondary);
        for (const auto size : disk_benchmark_sizes) {
            const auto label = std::to_wstring(size) + L" MiB";
            SendDlgItemMessageW(hwnd, size_id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        SendDlgItemMessageW(hwnd, size_id, CB_SETCURSEL, 1, 0);
        SetDlgItemTextW(hwnd, folder_id, dialog->folder.c_str());
        SetDlgItemTextW(hwnd, status_id, L"측정할 드라이브에서 쓰기 가능한 폴더를 선택하세요.");
        return TRUE;
    }
    if (!dialog) return FALSE;
    switch (message) {
    case WM_DPICHANGED:
        dialog->appearance.apply(hwnd, HIWORD(wp));
        ui::style_progress(dialog->appearance.core, GetDlgItem(hwnd, progress_id), L"디스크 측정 진행률");
        ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp));
        return TRUE;
    case WM_TIMER:
        if (wp != progress_timer) break;
        SendDlgItemMessageW(hwnd, progress_id, PBM_SETPOS, dialog->progress.load(std::memory_order_relaxed) / 6, 0);
        if (dialog->finished.load(std::memory_order_acquire)) {
            KillTimer(hwnd, progress_timer);
            dialog->worker.join();
            if (dialog->closing) EndDialog(hwnd, 0);
            else {
                SendDlgItemMessageW(hwnd, progress_id, PBM_SETPOS, dialog->progress.load(std::memory_order_relaxed) / 6, 0);
                SetDlgItemTextW(hwnd, status_id, dialog->status.c_str());
                set_busy(hwnd, false);
            }
        } else if (!dialog->worker.get_stop_token().stop_requested()) {
            constexpr const wchar_t* phases[]{L"1 MiB 순차 쓰기", L"1 MiB 순차 읽기", L"4 KiB 순차 쓰기",
                L"4 KiB 순차 읽기", L"4 KiB 랜덤 쓰기", L"4 KiB 랜덤 읽기"};
            const auto phase = dialog->progress.load(std::memory_order_relaxed) / 100;
            SetDlgItemTextW(hwnd, status_id, phases[phase < 6 ? phase : 5]);
        }
        return TRUE;
    case WM_CLOSE:
        dialog->closing = true;
        SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDCANCEL:
            if (!dialog->worker.joinable()) EndDialog(hwnd, 0);
            else {
                dialog->worker.request_stop();
                EnableWindow(GetDlgItem(hwnd, IDCANCEL), FALSE);
                SetDlgItemTextW(hwnd, status_id, L"측정을 취소하는 중…");
            }
            return TRUE;
        case choose_id:
            if (!dialog->worker.joinable()) {
                fs::path folder;
                const auto result = ui::choose_folder(hwnd, L"디스크 속도를 측정할 폴더", dialog->folder, folder);
                if (result == S_OK) {
                    dialog->folder = std::move(folder);
                    SetDlgItemTextW(hwnd, folder_id, dialog->folder.c_str());
                    SendDlgItemMessageW(hwnd, progress_id, PBM_SETPOS, 0, 0);
                    SetDlgItemTextW(hwnd, status_id, L"측정 시작을 누르세요.");
                } else if (FAILED(result)) SetDlgItemTextW(hwnd, status_id, L"폴더 선택 창을 열 수 없습니다.");
            }
            return TRUE;
        case size_id:
            if (HIWORD(wp) == CBN_SELCHANGE && !dialog->worker.joinable()) {
                SendDlgItemMessageW(hwnd, progress_id, PBM_SETPOS, 0, 0);
                SetDlgItemTextW(hwnd, status_id, L"측정 시작을 누르세요.");
            }
            return TRUE;
        case IDOK:
            if (dialog->worker.joinable()) return TRUE;
            {
                const auto selected = SendDlgItemMessageW(hwnd, size_id, CB_GETCURSEL, 0, 0);
                if (selected < 0 || static_cast<size_t>(selected) >= std::size(disk_benchmark_sizes)) return TRUE;
                if (!SetTimer(hwnd, progress_timer, 100, nullptr)) {
                    SetDlgItemTextW(hwnd, status_id, L"측정을 시작할 수 없습니다.");
                    return TRUE;
                }
                dialog->progress = 0;
                dialog->finished = false;
                set_busy(hwnd, true);
                try {
                    dialog->worker = std::jthread([dialog, selected](std::stop_token stop) {
                        try {
                            const auto size = disk_benchmark_sizes[selected];
                            const auto result = benchmark_disk(dialog->folder, size, stop, &dialog->progress);
                            constexpr const wchar_t* names[]{L"1 MiB 순차", L"4 KiB 순차", L"4 KiB 랜덤"};
                            dialog->status = result.volume.native() + L" · " + std::to_wstring(size) + L" MiB · 읽기 / 쓰기";
                            for (unsigned i = 0; i < result.transfers.size(); ++i) {
                                const auto& transfer = result.transfers[i];
                                wchar_t rates[160]{};
                                if (i == 0) swprintf_s(rates, L"\r\n%s   %.1f / %.1f MB/s", names[i],
                                                       transfer.read_mb_s(), transfer.write_mb_s());
                                else swprintf_s(rates, L"\r\n%s   %.1f / %.1f MB/s   (%.0f / %.0f IOPS)", names[i],
                                                transfer.read_mb_s(), transfer.write_mb_s(), transfer.read_iops(), transfer.write_iops());
                                dialog->status += rates;
                            }
                        } catch (const Failure& error) {
                            dialog->status = error.code == ERROR_CANCELLED ? L"측정이 취소됐습니다." : error.message;
                            dialog->progress = 0;
                        } catch (...) {
                            dialog->status = L"디스크 속도를 측정할 수 없습니다.";
                            dialog->progress = 0;
                        }
                        dialog->finished.store(true, std::memory_order_release);
                    });
                } catch (...) {
                    KillTimer(hwnd, progress_timer);
                    set_busy(hwnd, false);
                    SetDlgItemTextW(hwnd, status_id, L"측정을 시작할 수 없습니다.");
                    return TRUE;
                }
                SetDlgItemTextW(hwnd, status_id, L"순차 쓰기 준비 중…");
            }
            return TRUE;
        }
    }
    return FALSE;
}

} // namespace

void show_disk_benchmark(HWND owner, ui::Theme theme) {
    Dialog dialog(theme);
    try { dialog.folder = default_benchmark_folder(); }
    catch (const Failure&) {}
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource), owner, benchmark_proc,
                    reinterpret_cast<LPARAM>(&dialog));
}

} // namespace sysinfo
