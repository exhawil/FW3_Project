#include "mailbox_conversion.hpp"
#include "Fw3AppLaunch.hpp"
#include "mail.hpp"

#include <commctrl.h>
#include <atomic>
#include <stdexcept>
#include <thread>

namespace mail {
namespace {
using File = std::unique_ptr<void,decltype(&CloseHandle)>;
constexpr wchar_t dialogTitle[] = L"FW3 MailClient 사서함 변환";
constexpr TASKDIALOG_BUTTON closeButton{IDCLOSE,L"닫기"};
enum class Step { waiting, copying, compressing, indexing, rebuilding, publishing };
struct ConversionProgress {
    Step step{Step::waiting};
    Id completed{}, total{}, temporaryBytes{};
    bool operator==(const ConversionProgress&) const = default;
};
struct ConversionWindow {
    fs::path path;
    HANDLE parent;
    bool named;
    std::atomic<ConversionProgress> progress{};
    std::atomic<bool> done{};
    ConversionProgress shown;
    std::optional<StorageConversion> result;
    std::wstring details;
    TASKDIALOGCONFIG completionPage{sizeof(TASKDIALOGCONFIG)};
    bool parentExited{}, cancelled{}, reported{};
    std::jthread worker;
};

Step conversion_step(CompactStage stage) {
    switch (stage) {
    case CompactStage::copying: return Step::copying;
    case CompactStage::compressing: return Step::compressing;
    case CompactStage::indexing: return Step::indexing;
    case CompactStage::rebuilding: return Step::rebuilding;
    case CompactStage::publishing: return Step::publishing;
    }
    return Step::waiting;
}

const wchar_t* caption(Step step) {
    switch (step) {
    case Step::waiting: return L"메일 앱이 종료되기를 기다리는 중…";
    case Step::copying: return L"사서함 데이터를 읽는 중…";
    case Step::compressing: return L"메일 원문을 무손실 압축하는 중…";
    case Step::indexing: return L"검색 인덱스를 변환하는 중…";
    case Step::rebuilding: return L"사서함의 빈 공간을 정리하는 중…";
    case Step::publishing: return L"변환한 사서함 파일을 저장하는 중…";
    }
    return L"사서함을 변환하는 중…";
}

bool reopen(const ConversionWindow& state) {
    const auto args = state.named ? std::vector<std::wstring>{L"--store",state.path.native()} :
        std::vector<std::wstring>{};
    HANDLE process{};
    if (!fw3::app::launch(fw3::app::executable(),args,nullptr,&process)) return false;
    AllowSetForegroundWindow(GetProcessId(process));
    CloseHandle(process);
    return true;
}

HRESULT CALLBACK conversion_dialog(HWND dialog,UINT event,WPARAM wp,LPARAM,LONG_PTR context) noexcept {
    auto& state = *reinterpret_cast<ConversionWindow*>(context);
    if (event == TDN_BUTTON_CLICKED && wp == IDCANCEL && !state.reported) {
        state.worker.request_stop();
        SendMessageW(dialog,TDM_ENABLE_BUTTON,IDCANCEL,FALSE);
        SendMessageW(dialog,TDM_SET_ELEMENT_TEXT,TDE_MAIN_INSTRUCTION,
                     reinterpret_cast<LPARAM>(L"사서함 변환을 취소하는 중…"));
        return S_FALSE;
    }
    if (event == TDN_CREATED) SendMessageW(dialog,TDM_SET_PROGRESS_BAR_MARQUEE,TRUE,35);
    if (event == TDN_NAVIGATED && state.result) SendMessageW(dialog,TDM_SET_PROGRESS_BAR_POS,100,0);
    if (event != TDN_TIMER || state.reported) return S_OK;
    if (!state.done.load(std::memory_order_acquire)) {
        const auto progress = state.progress.load(std::memory_order_relaxed);
        if (!state.worker.get_stop_token().stop_requested() && progress != state.shown) {
            state.shown = progress;
            const auto text = caption(progress.step);
            wchar_t progressText[128]{};
            if (progress.total > 0)
                swprintf_s(progressText,L"%s (%d%%)",text,static_cast<int>(100.0*progress.completed/progress.total));
            else if (progress.temporaryBytes >= 1'000'000'000)
                swprintf_s(progressText,L"%s\n임시 파일 %.2f GB 작성",text,progress.temporaryBytes/1'000'000'000.0);
            else if (progress.temporaryBytes > 0)
                swprintf_s(progressText,L"%s\n임시 파일 %.1f MB 작성",text,progress.temporaryBytes/1'000'000.0);
            else if (progress.completed > 0)
                swprintf_s(progressText,L"%s\n%lld통 처리",text,static_cast<long long>(progress.completed));
            SendMessageW(dialog,TDM_SET_ELEMENT_TEXT,TDE_MAIN_INSTRUCTION,
                         reinterpret_cast<LPARAM>(*progressText ? progressText : text));
        }
        return S_OK;
    }
    state.reported = true;
    try {
        if (state.result) {
            wchar_t size[128]{};
            swprintf_s(size,L"사서함 파일 크기 %.2f MB → %.2f MB",
                       state.result->before / 1'000'000.0,state.result->after / 1'000'000.0);
            state.details = std::wstring(size) + L"\n기존 연결과 표시 순서가 유지됩니다.\n\n원본 보관 파일\n" +
                state.result->backup.native();
        }
        if (state.parentExited)
            state.details += reopen(state) ? L"\n\n메일 앱을 다시 열었습니다." : L"\n\n메일 앱을 직접 다시 열어 주세요.";
    } catch (const std::exception&) {}
    auto& page = state.completionPage;
    page.dwFlags = state.result ? TDF_ALLOW_DIALOG_CANCELLATION | TDF_SHOW_PROGRESS_BAR : TDF_ALLOW_DIALOG_CANCELLATION;
    page.pszWindowTitle = dialogTitle;
    page.pszMainInstruction = state.result ? L"신형 사서함으로 변환했습니다." :
        state.cancelled ? L"사서함 변환을 취소했습니다." : L"사서함을 변환하지 못했습니다.";
    page.pszContent = state.details.c_str();
    page.cButtons = 1;
    page.pButtons = &closeButton;
    page.nDefaultButton = IDCLOSE;
    page.pfCallback = conversion_dialog;
    page.lpCallbackData = context;
    SendMessageW(dialog,TDM_NAVIGATE_PAGE,0,reinterpret_cast<LPARAM>(&page));
    return S_OK;
}
}

void begin_mailbox_conversion(const fs::path& path,bool named) {
    HANDLE parent{};
    if (!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&parent,SYNCHRONIZE,TRUE,0))
        throw std::runtime_error("메일 앱 종료를 확인할 수 없습니다.");
    const File keepParent(parent,CloseHandle);
    const std::wstring args[]{L"--convert-mailbox",path.native(),
        std::to_wstring(reinterpret_cast<UINT_PTR>(parent)),named ? L"named" : L"connected"};
    HANDLE process{};
    if (!fw3::app::launch(fw3::app::executable(),args,parent,&process))
        throw std::runtime_error("사서함 변환 창을 열 수 없습니다.");
    AllowSetForegroundWindow(GetProcessId(process));
    CloseHandle(process);
}

int run_mailbox_conversion(const fs::path& path,HANDLE parent,bool named) {
    const File keepParent(parent,CloseHandle);
    ConversionWindow state{path,parent,named};
    state.worker = std::jthread([&state](std::stop_token stop) {
        try {
            if (WaitForSingleObject(state.parent,INFINITE) != WAIT_OBJECT_0)
                throw std::runtime_error("메일 앱이 종료됐는지 확인할 수 없습니다.");
            state.parentExited = true;
            if (!stop.stop_requested())
                state.result = convert_store_storage(state.path,stop,[&state](CompactProgress update) {
                    state.progress.store({conversion_step(update.stage),update.completed,update.total,update.temporaryBytes},
                                         std::memory_order_relaxed);
                });
        } catch (const std::exception& error) {
            if (!stop.stop_requested()) state.details = wide(error.what());
        }
        state.cancelled = !state.result && stop.stop_requested();
        state.done.store(true,std::memory_order_release);
    });
    const auto filename = path.filename().native();
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = dialogTitle;
    dialog.pszMainInstruction = caption(Step::waiting);
    dialog.pszContent = filename.c_str();
    dialog.pfCallback = conversion_dialog;
    dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(&state);
    if (FAILED(TaskDialogIndirect(&dialog,nullptr,nullptr,nullptr))) {
        state.worker.request_stop();
        state.worker.join();
        if (!state.reported && state.parentExited) (void)reopen(state);
        throw std::runtime_error("사서함 변환 창을 표시할 수 없습니다.");
    }
    return state.result || state.cancelled ? 0 : 1;
}
}
