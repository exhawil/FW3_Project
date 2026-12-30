#include "html_preview.hpp"
#include "external_images.hpp"
#include "mail.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3Ui.hpp"
#include <objbase.h>
#include "Fw3WebView.hpp"
#include <wrl.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cwchar>
#include <deque>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string_view>

namespace mail {
namespace {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
constexpr std::wstring_view previewOrigin = L"https://fw3-mail.invalid/";

struct PendingImageSave {
    // Leave room for the disk queue's single reader, record metadata and streaming buffer.
    static constexpr size_t byteLimit = 47 * 1024 * 1024;
    static constexpr size_t jobLimit = 15;
    static inline std::atomic_size_t bytes{}, jobs{};

    std::string key, type;
    std::vector<std::wstring> urls;
    std::unique_ptr<char[]> payload;
    size_t capacity{}, size{};

    bool reserve(size_t amount) noexcept {
        if (!amount || amount > external_images::maxImageBytes) return false;
        if (jobs.fetch_add(1,std::memory_order_relaxed) >= jobLimit) {
            jobs.fetch_sub(1,std::memory_order_relaxed);
            return false;
        }
        auto used = bytes.load(std::memory_order_relaxed);
        while (amount <= byteLimit-used) {
            if (bytes.compare_exchange_weak(used,used+amount,std::memory_order_relaxed)) {
                capacity = amount;
                return true;
            }
        }
        jobs.fetch_sub(1,std::memory_order_relaxed);
        return false;
    }

    ~PendingImageSave() {
        if (!capacity) return;
        payload.reset();
        bytes.fetch_sub(capacity,std::memory_order_relaxed);
        jobs.fetch_sub(1,std::memory_order_relaxed);
    }
};

std::string fit_media(std::string_view html) {
    constexpr std::string_view styles =
        "<style>@media(forced-colors:none){:root{color-scheme:only light!important}}"
        ":root :is(img,svg,video,canvas,object,embed){"
        "max-width:min(100%,calc(100vw - 16px))!important;height:auto!important}"
        ":root table{max-width:100%}"
        "img:focus{outline:2px solid Highlight!important;outline-offset:-2px}"
        ".fw3-quote-headers .fw3-quote-recipients>summary{cursor:pointer}"
        ".fw3-quote-headers .fw3-quote-recipients>summary::marker,"
        ".fw3-quote-headers .fw3-quote-expand,.fw3-quote-headers .fw3-quote-collapse{color:#2452cd}"
        ".fw3-quote-headers .fw3-quote-expand,.fw3-quote-headers .fw3-quote-collapse{"
        "background:#edf3ff;font-weight:600;text-decoration:underline;border-radius:2px;padding:0 .2em}"
        ".fw3-quote-headers details:not([open]) .fw3-quote-collapse,"
        ".fw3-quote-headers details[open] :is(.fw3-quote-short,.fw3-quote-expand){display:none}</style>";
    auto start = fw3::maildoc::html_body_start(html);
    if (!start) {
        const auto first = html.find_first_not_of(" \r\n\t",html.starts_with("\xef\xbb\xbf") ? 3 : 0);
        if (first != html.npos && html.size()-first >= 9 && _strnicmp(html.data()+first,"<!doctype",9) == 0) {
            const auto end = html.find('>',first + 9);
            if (end != html.npos) start = end + 1;
        }
    }
    std::string result;
    result.reserve(html.size()+styles.size());
    result.append(html.substr(0,start));
    result.append(styles);
    result.append(html.substr(start));
    return result;
}

bool web_address(std::wstring_view uri) {
    return uri.starts_with(L"https://") || uri.starts_with(L"http://");
}

bool external_image_reference(std::string_view source) {
    constexpr std::string_view padding = " \t\r\n\f";
    const auto start = source.find_first_not_of(padding);
    if (start == source.npos) return false;
    source.remove_prefix(start);
    // Only inspect the scheme, including HTML escapes. The document still goes through WebView's
    // actual resource policy, so this detection only determines whether to offer the image controls.
    auto prefix = source.substr(0,96);
    std::string decoded;
    if (prefix.find_first_of("&\t\r\n") != prefix.npos) {
        const auto unfold = [&] {
            std::string result;
            for (const auto ch : prefix)
                if (ch != '\t' && ch != '\r' && ch != '\n') result += ch;
            return result;
        }();
        decoded = unfold.find('&') == unfold.npos ? unfold : html_image_text(unfold,{});
        const auto pos = decoded.find_first_not_of(padding);
        if (pos == decoded.npos) return false;
        prefix = std::string_view(decoded).substr(pos);
    }
    return prefix.starts_with("//") ||
        (prefix.size() >= 7 && _strnicmp(prefix.data(),"http://",7) == 0) ||
        (prefix.size() >= 8 && _strnicmp(prefix.data(),"https://",8) == 0);
}

bool raster_image(std::string_view type) {
    return type == "image/png" || type == "image/jpeg" || type == "image/gif" ||
        type == "image/webp" || type == "image/bmp" || type == "image/x-icon" ||
        type == "image/vnd.microsoft.icon" || type == "image/avif";
}

void open_link(HWND owner,PCWSTR uri) {
    if (!uri || !web_address(uri) || std::wstring_view(uri).starts_with(previewOrigin)) return;
    ShellExecuteW(owner,L"open",uri,nullptr,nullptr,SW_SHOWNORMAL);
}
}

HtmlMail prepare_html_mail(Message& message,std::string_view html,
                           std::vector<HtmlImageReference> references) {
    HtmlMail result;
    constexpr size_t maxImages = 20 * 1024 * 1024;
    if (html.empty()) return result;
    std::map<size_t,size_t> images;
    size_t remaining = maxImages;
    static std::atomic_uint64_t nextImageRoot{};
    const auto replace_image = [&](size_t partIndex,size_t begin,size_t end,size_t& copied,
                                   std::string_view source,std::string& target) {
        if (partIndex == message.attachments.size()) return false;
        auto& part = message.attachments[partIndex];
        auto entry = images.find(partIndex);
        if (entry == images.end() && raster_image(part.type) && !part.data.empty() && part.data.size() <= remaining) {
            entry = images.emplace(partIndex,result.images.size()).first;
            remaining -= part.data.size();
            result.images.push_back({part.type,std::move(part.data)});
        }
        if (entry == images.end()) return false;
        target.append(source.substr(copied,begin-copied));
        if (result.imageRoot.empty()) {
            do {
                result.imageRoot = "/inline/" + std::to_string(++nextImageRoot) + "/";
            } while (html.find(result.imageRoot) != html.npos);
        }
        target += result.imageRoot + std::to_string(entry->second);
        copied = end;
        return true;
    };
    std::string rewritten;
    size_t copied = 0;
    std::ranges::sort(references,{},&HtmlImageReference::offset);
    for (const auto& ref : references) {
        if (replace_image(ref.part,ref.offset,ref.offset+ref.length,copied,html,rewritten)) continue;
        const auto uri = html.substr(ref.offset,ref.length);
        if (!result.externalImages) result.externalImages = external_image_reference(uri);
    }
    rewritten.append(html.substr(copied));
    auto folded = rewritten;
    for (auto& ch : folded) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a'-'A'));
    // Preserve CID resources used in inline styles and other image attributes.
    constexpr std::string_view delimiters = " \t\r\n\f\"'<>\\)";
    size_t pos = 0;
    copied = 0;
    for (; (pos = folded.find("cid:",pos)) != folded.npos;) {
        const auto delimiter = rewritten.find_first_of(delimiters,pos+4);
        const auto end = delimiter == rewritten.npos ? rewritten.size() : delimiter;
        if (pos && std::string_view("\"'(=").find(rewritten[pos-1]) != std::string_view::npos)
            replace_image(image_part_index(message,std::string_view(rewritten).substr(pos,end-pos)),
                pos,end,copied,rewritten,result.body);
        pos = end;
    }
    result.body.append(std::string_view(rewritten).substr(copied));

    // Word combines xmlns="http://..." with url(#default#VML). Inspect
    // the resource value itself instead of combining unrelated substrings.
    const auto has_remote = [&](std::string_view token, bool attribute) {
        constexpr std::string_view space = " \t\r\n\f";
        for (size_t i = 0; (i = folded.find(token,i)) != folded.npos;) {
            i += token.size();
            auto value = folded.find_first_not_of(space,i);
            if (value == folded.npos) break;
            if (attribute) {
                if (folded[value] != '=') continue;
                value = folded.find_first_not_of(space,value+1);
                if (value == folded.npos) break;
            }
            if (folded[value] == '\'' || folded[value] == '"') ++value;
            if (external_image_reference(std::string_view(folded).substr(value))) return true;
        }
        return false;
    };
    result.externalImages = result.externalImages || has_remote("url(",false) ||
        has_remote("background",true) || (folded.find("<base") != folded.npos && folded.find("//") != folded.npos);
    // Send small CID images with the selected document, avoiding a WebView
    // round trip per image. Bound aggregate expansion even for repeated CIDs.
    // The policy key must be independent of the view's unique resource
    // paths and of whether Chromium receives each image inline or as a stream.
    if (result.externalImages) {
        if (result.imageRoot.empty()) result.permissionDigest = sha256(result.body);
        else {
            const std::string_view body = result.body;
            std::string canonical;
            canonical.reserve(body.size());
            size_t from = 0;
            for (auto at = body.find(result.imageRoot); at != body.npos; at = body.find(result.imageRoot,from)) {
                canonical.append(body.substr(from,at-from)).append("image/");
                from = at + result.imageRoot.size();
            }
            canonical.append(body.substr(from));
            result.permissionDigest = sha256(canonical);
        }
    }
    if (!result.imageRoot.empty()) {
        const std::string_view body = result.body;
        std::string output;
        size_t budget = 96 * 1024, from = 0;
        bool streamed = false;
        for (size_t at = 0; (at = body.find(result.imageRoot,at)) != body.npos;) {
            const auto begin = at;
            at += result.imageRoot.size();
            size_t index{};
            const auto parsed = std::from_chars(body.data()+at,body.data()+body.size(),index);
            if (parsed.ec != std::errc{} || index >= result.images.size() ||
                result.images[index].bytes.size() > budget) {
                streamed = true;
                continue;
            }
            const auto& image = result.images[index];
            budget -= image.bytes.size();
            output.append(body.substr(from,begin-from)).append("data:").append(image.type)
                .append(";base64,").append(base64(image.bytes));
            from = at = parsed.ptr - body.data();
        }
        if (from) {
            output.append(body.substr(from));
            result.body = std::move(output);
        }
        if (!streamed) {
            result.images.clear();
            result.imageRoot.clear();
        }
    }
    // Remote references alone do not grant permission. The renderer checks
    // authorization separately and only reuses a frame with a local-only CSP.
    result.isolatedNavigation = folded.find("<base") != folded.npos;
    // A charset declaration is local metadata. Isolate refresh, CSP and unknown directives.
    for (size_t at = 0; !result.isolatedNavigation && (at = folded.find("http-equiv",at)) != folded.npos;) {
        const auto directive = std::string_view(folded).substr(at);
        result.isolatedNavigation = !directive.starts_with("http-equiv=\"content-type\"") &&
            !directive.starts_with("http-equiv='content-type'");
        at += 10;
    }
    result.organizedBody = organized_html_mail(result.body);
    return result;
}

struct HtmlPreview::State : std::enable_shared_from_this<HtmlPreview::State> {
    HWND parent{}, cover{};
    UINT shortcutMessage{};
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    ComPtr<ICoreWebView2Find> finder;
    std::wstring findText;
    unsigned findRevision{};
    bool findReady{};
    const HtmlMail* mail{};
    bool organized{};
    std::function<void(bool)> ready;
    RECT bounds{};
    std::wstring document;
    std::string localFrame;
    std::wstring assets;
    UINT64 navigationId{};
    unsigned generation{};
    bool initializing{}, blankFrame{}, inPlace{};
    bool external{}, visible{}, loaded{}, serving{}, failed{}, controllerVisible{};
    double fitWidth{}, fitZoom{1};
    bool fitting{}, fitAgain{}, navigating{}, switchingMessage{}, capturing{};
    fw3::ui::PaneFrameRequest revealFrame;
    std::string messageKey;
    struct CopyMenu {
        ComPtr<ICoreWebView2ContextMenuRequestedEventArgs> args;
        ComPtr<ICoreWebView2Deferral> deferral;
        POINT location{};
        INT32 command{};
        bool enabled{};
        unsigned generation{};
        ~CopyMenu() { if (deferral) deferral->Complete(); }
    };
    std::unique_ptr<CopyMenu> copyMenu;
    struct ImageResult { size_t id; std::optional<HtmlImage> image; };
    struct ImagePipe {
        std::mutex mutex;
        HWND parent{};
        UINT message{};
        std::vector<ImageResult> completed;
    };
    struct ImageRequest {
        ComPtr<ICoreWebView2WebResourceRequestedEventArgs> args;
        ComPtr<ICoreWebView2Deferral> deferral;
        std::wstring url;
    };
    struct ImageLookup {
        std::shared_ptr<ImagePipe> pipe;
        size_t id;
        std::string messageKey;
        std::wstring url;
    };
    std::shared_ptr<ImagePipe> imagePipe = std::make_shared<ImagePipe>();
    std::map<size_t,ImageRequest> requests;
    std::deque<size_t> queuedImages;
    std::map<std::wstring,std::vector<std::wstring>,std::less<>> remoteImages;
    size_t nextRequest{}, activeImageLookups{};

    static void CALLBACK lookup_image(PTP_CALLBACK_INSTANCE,void* context) {
        const std::unique_ptr<ImageLookup> lookup(static_cast<ImageLookup*>(context));
        try {
            auto image = external_images::load(lookup->messageKey,lookup->url);
            auto& pipe = *lookup->pipe;
            const std::lock_guard lock(pipe.mutex);
            if (!pipe.parent) return;
            const bool post = pipe.completed.empty();
            pipe.completed.push_back({lookup->id,std::move(image)});
            if (post) PostMessageW(pipe.parent,pipe.message,0,0);
        } catch (...) {}
    }

    static void CALLBACK save_image(PTP_CALLBACK_INSTANCE,void* context) {
        const std::unique_ptr<std::shared_ptr<PendingImageSave>> owner(
            static_cast<std::shared_ptr<PendingImageSave>*>(context));
        const auto& save = **owner;
        const std::string_view bytes(save.payload.get(),save.size);
        if (!external_images::save(save.key,save.urls,save.type,bytes))
            external_images::defer_save(save.key,save.urls,save.type,bytes);
    }

    void allow_remote(std::wstring_view url) {
        remoteImages.try_emplace(std::wstring(url),std::vector<std::wstring>{std::wstring(url)});
    }

    void start_image_lookups() {
        constexpr size_t maxConcurrentLookups = 8;
        while (!queuedImages.empty() && activeImageLookups < maxConcurrentLookups) {
            const auto id = queuedImages.front();
            const auto pending = requests.find(id);
            auto lookup = std::make_unique<ImageLookup>(ImageLookup{imagePipe,id,messageKey,pending->second.url});
            queuedImages.pop_front();
            if (TrySubmitThreadpoolCallback(lookup_image,lookup.get(),nullptr)) {
                (void)lookup.release();
                ++activeImageLookups;
            } else {
                auto request = std::move(pending->second);
                requests.erase(pending);
                respond(request.args.Get(),{},L"Cache-Control: no-store",403);
                request.deferral->Complete();
            }
        }
    }

    void finish_image_requests() {
        std::vector<ImageResult> completed;
        {
            const std::lock_guard lock(imagePipe->mutex);
            completed.swap(imagePipe->completed);
        }
        activeImageLookups -= completed.size();
        for (auto& result : completed) {
            const auto pending = requests.find(result.id);
            if (pending == requests.end()) continue;
            auto request = std::move(pending->second);
            requests.erase(pending);
            try {
                if (result.image) {
                    const auto header = L"Content-Type: " + wide(result.image->type) +
                        L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
                    if (FAILED(respond(request.args.Get(),result.image->bytes,header.c_str())))
                        respond(request.args.Get(),{},L"Cache-Control: no-store",403);
                } else allow_remote(request.url);
            } catch (...) {}
            request.deferral->Complete();
        }
        start_image_lookups();
    }

    void cancel_image_requests() {
        pendingCopy.reset();
        auto pending = std::move(requests);
        requests.clear();
        queuedImages.clear();
        remoteImages.clear();
        for (auto& item : pending) {
            respond(item.second.args.Get(),{},L"Cache-Control: no-store",403);
            item.second.deferral->Complete();
        }
    }

    HRESULT external_image(ICoreWebView2WebResourceRequestedEventArgs* args,std::wstring_view url) {
        if (messageKey.empty()) {
            allow_remote(url);
            return S_OK;
        }
        ComPtr<ICoreWebView2Deferral> deferral;
        if (FAILED(args->GetDeferral(&deferral)) || !deferral)
            return respond(args,{},L"Cache-Control: no-store",403);
        const auto id = ++nextRequest;
        requests.emplace(id,ImageRequest{args,deferral,std::wstring(url)});
        queuedImages.push_back(id);
        start_image_lookups();
        return S_OK;
    }

    HRESULT image_response(ICoreWebView2WebResourceResponseReceivedEventArgs* args) {
        if (!external || !serving || messageKey.empty() || remoteImages.empty()) return S_OK;
        ComPtr<ICoreWebView2WebResourceRequest> request;
        ComPtr<ICoreWebView2WebResourceResponseView> response;
        LPWSTR raw{};
        int status{};
        if (FAILED(args->get_Request(&request)) || FAILED(args->get_Response(&response)) ||
            FAILED(response->get_StatusCode(&status)) || FAILED(request->get_Uri(&raw)) || !raw) return S_OK;
        const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> url(raw,CoTaskMemFree);
        const auto allowed = remoteImages.find(std::wstring_view(raw));
        if (allowed == remoteImages.end()) return S_OK;
        auto aliases = std::move(allowed->second);
        remoteImages.erase(allowed);
        ComPtr<ICoreWebView2HttpResponseHeaders> headers;
        if (FAILED(response->get_Headers(&headers))) return S_OK;
        const auto header = [&](PCWSTR name) {
            LPWSTR value{};
            (void)headers->GetHeader(name,&value);
            return std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)>(value,CoTaskMemFree);
        };
        if (status >= 300 && status < 400) {
            const auto location = header(L"Location");
            if (!location) return S_OK;
            wchar_t target[8192]{};
            DWORD capacity = static_cast<DWORD>(std::size(target));
            if (SUCCEEDED(UrlCombineW(raw,location.get(),target,&capacity,0)) && web_address(target) &&
                !std::wstring_view(target).starts_with(previewOrigin)) {
                auto& sources = remoteImages[target];
                for (auto& alias : aliases)
                    if (std::ranges::find(sources,alias) == sources.end()) sources.push_back(std::move(alias));
            }
            return S_OK;
        }
        if (status != 200) return S_OK;
        const auto kind = header(L"Content-Type");
        if (!kind) return S_OK;
        auto type = utf8(kind.get());
        type.resize(type.find(';') == type.npos ? type.size() : type.find(';'));
        while (!type.empty() && (type.back() == ' ' || type.back() == '\t')) type.pop_back();
        for (auto& ch : type) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch+'a'-'A');
        if (!type.starts_with("image/") || type.size() <= 6 || type.size() > 80 ||
            type.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.+-",6) != type.npos) return S_OK;
        size_t capacity = external_images::maxImageBytes;
        const auto encoding = header(L"Content-Encoding");
        if (!encoding || !*encoding || _wcsicmp(encoding.get(),L"identity") == 0) {
            if (const auto length = header(L"Content-Length")) {
                wchar_t* end{};
                const auto declared = std::wcstoull(length.get(),&end,10);
                if (end != length.get() && !*end) {
                    if (!declared || declared > capacity) return S_OK;
                    capacity = std::min(capacity,static_cast<size_t>(declared)+1);
                }
            }
        }
        auto pending = std::make_shared<PendingImageSave>();
        pending->reserve(capacity);
        pending->key = messageKey;
        pending->urls = std::move(aliases);
        pending->type = std::move(type);
        return response->GetContent(Callback<ICoreWebView2WebResourceResponseViewGetContentCompletedHandler>(
            [pending=std::move(pending)]
            (HRESULT hr,IStream* stream) mutable -> HRESULT {
                auto save = std::move(pending);
                if (!save || FAILED(hr) || !stream) return S_OK;
                if (!save->capacity) {
                    external_images::defer_save(save->key,save->urls,save->type,{},stream);
                    return S_OK;
                }
                try {
                    save->payload = std::make_unique_for_overwrite<char[]>(save->capacity);
                    for (;;) {
                        const auto remaining = save->capacity-save->size;
                        if (!remaining && save->capacity != external_images::maxImageBytes) {
                            external_images::defer_save(save->key,save->urls,save->type,
                                {save->payload.get(),save->size},stream);
                            return S_OK;
                        }
                        char probe{};
                        auto* buffer = remaining ? save->payload.get()+save->size : &probe;
                        const auto chunk = static_cast<ULONG>(remaining ? std::min<size_t>(remaining,32768) : 1);
                        ULONG read{};
                        if (FAILED(stream->Read(buffer,chunk,&read)) || read > remaining) return S_OK;
                        if (!read) break;
                        save->size += read;
                    }
                    if (!save->size) return S_OK;
                    auto job = std::make_unique<std::shared_ptr<PendingImageSave>>(std::move(save));
                    if (TrySubmitThreadpoolCallback(save_image,job.get(),nullptr)) (void)job.release();
                    else {
                        const auto& failed = **job;
                        external_images::defer_save(failed.key,failed.urls,failed.type,{failed.payload.get(),failed.size});
                    }
                } catch (...) {}
                return S_OK;
            }).Get());
    }

    void stop_find() {
        ++findRevision;
        findReady = false;
        findText.clear();
        if (finder) finder->Stop();
    }

    bool interactive() const noexcept { return visible && loaded && !navigating && controllerVisible; }
    void visibility() {
        // Keep Chromium active during navigation, behind the native loading pane.
        // Never expose the previous message if the pane is hidden or unavailable.
        const bool covered = controller && (navigating || initializing) && IsWindowVisible(cover) &&
            (GetTopWindow(parent) == cover ||
             SetWindowPos(cover,HWND_TOP,0,0,0,0,SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE));
        const bool show = (visible && loaded) || covered || (inPlace && navigating);
        if (controller && controllerVisible != show && SUCCEEDED(controller->put_IsVisible(show)))
            controllerVisible = show;
    }
    void fit_document() {
        if (!loaded || !view || !controller) return;
        if (fitting) { fitAgain = true; return; }
        const auto width = bounds.right - bounds.left;
        if (width <= 0) return;
        fitting = true;
        const auto weak = weak_from_this();
        const auto callback = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [weak,sequence=generation,width](HRESULT hr,PCWSTR result) -> HRESULT {
                const auto state = weak.lock();
                if (!state || !state->mail || sequence != state->generation || !state->loaded) return S_OK;
                state->fitting = false;
                if (width == state->bounds.right - state->bounds.left && SUCCEEDED(hr) && result) {
                    try {
                        const auto metrics = nlohmann::json::parse(utf8(result),nullptr,false);
                        const auto viewport = metrics.at("cssLayoutViewport").at("clientWidth").get<double>();
                        const auto content = metrics.at("cssContentSize").at("width").get<double>();
                        if (viewport > 2 && std::isfinite(content) && std::isfinite(viewport)) {
                            if (content > viewport + 2) state->fitWidth = std::max(state->fitWidth,content);
                            if (state->fitWidth > 0) {
                                const auto zoom = std::clamp(state->fitZoom*(viewport - 2)/state->fitWidth,0.25,1.0);
                                if (std::abs(state->fitZoom - zoom) > 0.004 &&
                                    SUCCEEDED(state->controller->put_ZoomFactor(zoom))) state->fitZoom = zoom;
                            }
                        }
                    } catch (const nlohmann::json::exception&) {}
                }
                if (std::exchange(state->fitAgain,false)) state->fit_document();
                return S_OK;
            });
        if (FAILED(view->CallDevToolsProtocolMethod(L"Page.getLayoutMetrics",L"{}",callback.Get()))) {
            fitting = fitAgain = false;
        }
    }
    void reveal() {
        inPlace = false;
        navigating = false;
        switchingMessage = false;
        if (ready) ready(loaded);
        visibility();
    }
    // Only reuse a committed local frame with the strict, non-network CSP.
    // Never let an authorized remote request outlive its document.
    void remember_frame() {
        if (!mail || !serving || external || mail->isolatedNavigation || !localFrame.empty()) return;
        const auto callback = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [weak=weak_from_this(),sequence=generation](HRESULT hr,PCWSTR json) -> HRESULT {
                const auto state = weak.lock();
                if (state && state->mail && state->generation == sequence && SUCCEEDED(hr) && json) {
                    try {
                        const auto tree = nlohmann::json::parse(utf8(json));
                        const auto& frame = tree.at("frameTree").at("frame");
                        if (frame.at("url") == utf8(state->document))
                            state->localFrame = frame.at("id").get<std::string>();
                    } catch (const nlohmann::json::exception&) {}
                }
                return S_OK;
            });
        view->CallDevToolsProtocolMethod(L"Page.getFrameTree",L"{}",callback.Get());
    }
    DWORD copySequence{};
    std::shared_ptr<DWORD> pendingCopy;
    void install_selection() {
        // Fixed host code only. Mail scripts, host objects and web messages stay disabled.
        view->ExecuteScript(L"for(const img of document.images) if(!img.closest('a[href]')) img.tabIndex=0",nullptr);
    }
    static constexpr auto selectionQuery = LR"JS((() => {
                const sel = getSelection();
                const img = document.activeElement;
                if (sel.isCollapsed && img instanceof HTMLImageElement && img.naturalWidth)
                    return {image:img.currentSrc};
                if (!sel.rangeCount || sel.isCollapsed) return;
                const text = sel.toString();
                if (!text) {
                    const fragment = sel.getRangeAt(0).cloneContents();
                    const imgs = fragment.querySelectorAll('img');
                    if (imgs.length === 1) return {image:imgs[0].src};
                }
                if (!text.includes('\n\n')) return;
                const range = sel.getRangeAt(0);
                const paragraph = node => (node.nodeType === 1 ? node : node.parentElement)?.closest('p');
                const first = paragraph(range.startContainer);
                const last = paragraph(range.endContainer);
                if (!first || !last || first === last) return;
                // Chromium inserts an extra LF between paragraphs even when Word
                // gives them zero spacing. Only correct verified paragraph boundaries.
                let fixed = '', offset = 0;
                for (let p = first; p !== last; p = p.nextElementSibling) {
                    const next = p.nextElementSibling;
                    if (!next || next.tagName !== 'P') return;
                    const split = text.indexOf('\n\n', offset);
                    if (split < 0) return;
                    const line = text.slice(offset,split);
                    if (!line || !(p === first ? p.innerText.endsWith(line) : p.innerText === line)) return;
                    fixed += line + (getComputedStyle(p).marginBottom === '0px' &&
                        getComputedStyle(next).marginTop === '0px' ? '\n' : '\n\n');
                    offset = split+2;
                }
                if (!last.innerText.startsWith(text.slice(offset))) return;
                fixed += text.slice(offset);
                if (fixed === text) return;
                return {text,fixed};
        })())JS";
    void complete(bool success) {
        loaded = success && mail;
        // Fit independently. A reused surface can still show the previous frame
        // at DOMContentLoaded. Only synchronize when switching messages.
        if (loaded) {
            install_selection();
            remember_frame();
            fit_document();
            if (switchingMessage && revealFrame.request(parent,htmlFrameReady,0)) return;
        }
        reveal();
    }
    void fail() {
        failed = true;
        if (controller) controller->Close();
        controller.Reset();
        view.Reset();
        complete(false);
    }
    void load_document() {
        if (std::exchange(inPlace,false)) {
            SetWindowPos(cover,HWND_TOP,0,0,0,0,SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        localFrame.clear();
        document = std::wstring(previewOrigin) + L"message/" + std::to_wstring(generation) + L"/";
        if (FAILED(view->Navigate(document.c_str()))) complete(false);
    }
    bool replace_document() {
        if (localFrame.empty() || external || mail->isolatedNavigation) return false;
        const auto callback = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [weak=weak_from_this(),sequence=generation](HRESULT hr,PCWSTR) -> HRESULT {
                const auto state = weak.lock();
                if (!state || !state->mail || state->generation != sequence) return S_OK;
                if (FAILED(hr)) state->load_document();
                else {
                    state->loaded = true;
                    state->install_selection();
                    state->fit_document();
                    // The initial sandbox is empty. Only an existing message
                    // needs a frame handoff, including a cached first viewport.
                    if (!state->switchingMessage ||
                        !state->revealFrame.request(state->parent,htmlFrameReady,state->mail->surface ? 1 : 0))
                        state->reveal();
                }
                return S_OK;
            });
        const auto& html = organized ? mail->organizedBody : mail->body;
        const auto payload = nlohmann::json{{"frameId",localFrame},{"html",fit_media(html)}};
        const auto json = wide(payload.dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
        return SUCCEEDED(view->CallDevToolsProtocolMethod(L"Page.setDocumentContent",json.c_str(),callback.Get()));
    }
    void navigate() {
        revealFrame.cancel();
        stop_find();
        cancel_image_requests();
        loaded = false;
        serving = false;
        fitting = fitAgain = false;
        navigating = mail != nullptr;
        inPlace = inPlace && mail && !external && !mail->isolatedNavigation &&
            !mail->surface && !IsWindowVisible(cover);
        fitWidth = 0;
        visibility();
        if (!mail || !view) return;
        if (localFrame.empty()) view->Stop();
        if (fitZoom != 1 && SUCCEEDED(controller->put_ZoomFactor(1))) fitZoom = 1;
        ++generation;
        navigationId = 0;
        assets.clear();
        if (!mail->imageRoot.empty())
            assets = std::wstring(previewOrigin) + wide(std::string_view(mail->imageRoot).substr(1));
        const bool first = std::exchange(blankFrame,false);
        if (!replace_document()) load_document();
        else if (first && controllerVisible && !mail->surface) {
            // The renderer still contains only our empty sandbox. Let it
            // present directly while the header controls are being laid out.
            inPlace = true;
            SetWindowPos(cover,nullptr,0,0,0,0,SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
        }
    }
    HRESULT respond(ICoreWebView2WebResourceRequestedEventArgs* args,std::string_view bytes,
                    PCWSTR headers,int status = 200) {
        ComPtr<IStream> stream;
        if (!bytes.empty()) {
            stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()),static_cast<UINT>(bytes.size())));
            if (!stream) return E_OUTOFMEMORY;
        }
        ComPtr<ICoreWebView2WebResourceResponse> response;
        const auto hr = environment->CreateWebResourceResponse(stream.Get(),status,
            status == 200 ? L"OK" : L"Forbidden",headers,&response);
        return FAILED(hr) ? hr : args->put_Response(response.Get());
    }
    const HtmlImage* inline_image(std::wstring_view url) const {
        if (!mail || assets.empty() || !url.starts_with(assets)) return nullptr;
        size_t index{};
        const auto number = utf8(url.substr(assets.size()));
        const auto parsed = std::from_chars(number.data(),number.data()+number.size(),index);
        return parsed.ec == std::errc{} && parsed.ptr == number.data()+number.size() && index < mail->images.size()
            ? &mail->images[index] : nullptr;
    }
    HRESULT resource(ICoreWebView2WebResourceRequestedEventArgs* args) {
        ComPtr<ICoreWebView2WebResourceRequest> request;
        if (FAILED(args->get_Request(&request))) return E_FAIL;
        LPWSTR raw{};
        if (FAILED(request->get_Uri(&raw)) || !raw) return E_FAIL;
        const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> uri(raw,CoTaskMemFree);
        const std::wstring_view url(raw);
        COREWEBVIEW2_WEB_RESOURCE_CONTEXT context{};
        args->get_ResourceContext(&context);
        if (mail && url == document && context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
            auto headers = std::wstring(L"Content-Type: text/html; charset=utf-8\r\n"
                L"Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
                L"X-Content-Type-Options: nosniff\r\nX-DNS-Prefetch-Control: off\r\n"
                L"Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; "
                L"base-uri 'none'; form-action 'none'; sandbox allow-popups; img-src data: https://fw3-mail.invalid");
            if (external) headers += L" http: https:";
            serving = true;
            return respond(args,fit_media(organized ? mail->organizedBody : mail->body),headers.c_str());
        }
        if (context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE) {
            if (const auto image = inline_image(url)) {
                const auto headers = L"Content-Type: " + wide(image->type) +
                    L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
                return respond(args,image->bytes,headers.c_str());
            }
        }
        if (mail && external && serving && context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE &&
                web_address(url) && !url.starts_with(previewOrigin)) return external_image(args,url);
        return respond(args,{},L"Cache-Control: no-store",403);
    }
    void queue_copy_menu(ICoreWebView2ContextMenuRequestedEventArgs* args) {
        auto request = std::make_unique<CopyMenu>();
        request->args = args;
        request->generation = generation;
        if (FAILED(args->get_Location(&request->location))) return;
        ComPtr<ICoreWebView2ContextMenuItemCollection> items;
        UINT32 count{};
        if (SUCCEEDED(args->get_MenuItems(&items)) && items && SUCCEEDED(items->get_Count(&count))) {
            for (UINT32 index = 0; index < count; ++index) {
                ComPtr<ICoreWebView2ContextMenuItem> item;
                LPWSTR raw{};
                if (FAILED(items->GetValueAtIndex(index,&item)) || !item || FAILED(item->get_Name(&raw))) continue;
                const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> name(raw,CoTaskMemFree);
                const std::wstring_view key = raw ? raw : L"";
                BOOL enabled{};
                if ((key == L"copy" || key == L"copyImage") && SUCCEEDED(item->get_IsEnabled(&enabled)) &&
                    enabled && SUCCEEDED(item->get_CommandId(&request->command))) {
                    request->enabled = true;
                    break;
                }
            }
        }
        if (FAILED(args->GetDeferral(&request->deferral))) return;
        copyMenu = std::move(request);
        if (!PostMessageW(parent,htmlCopyMenuRequested,0,0)) copyMenu.reset();
    }

    HRESULT install() {
        const auto weak = weak_from_this();
        if (FAILED(controller->get_CoreWebView2(&view))) return E_FAIL;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(view->get_Settings(&settings)) || FAILED(settings->put_IsScriptEnabled(FALSE)) ||
            FAILED(settings->put_AreHostObjectsAllowed(FALSE)) || FAILED(settings->put_IsWebMessageEnabled(FALSE))) return E_FAIL;
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        ComPtr<ICoreWebView2_11> contextMenus;
        EventRegistrationToken menuToken{};
        if (SUCCEEDED(view.As(&contextMenus)) && SUCCEEDED(contextMenus->add_ContextMenuRequested(
            Callback<ICoreWebView2ContextMenuRequestedEventHandler>([weak](auto*,auto* args) noexcept {
                args->put_Handled(TRUE);
                if (const auto state = weak.lock(); state && state->interactive()) {
                    try { state->queue_copy_menu(args); } catch (...) {}
                }
                return S_OK;
            }).Get(),&menuToken))) settings->put_AreDefaultContextMenusEnabled(TRUE);
        ComPtr<ICoreWebView2Settings3> shortcuts;
        if (SUCCEEDED(settings.As(&shortcuts))) shortcuts->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        ComPtr<ICoreWebView2Controller4> drop;
        if (SUCCEEDED(controller.As(&drop))) drop->put_AllowExternalDrop(FALSE);
        ComPtr<ICoreWebView2_22> resources;
        if (FAILED(view.As(&resources)) || FAILED(resources->AddWebResourceRequestedFilterWithRequestSourceKinds(
            L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL))) return E_FAIL;
        EventRegistrationToken token{};
        (void)controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            [weak](auto*,auto* args) {
                const auto state = weak.lock();
                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                UINT key{};
                if (!state || !state->interactive() ||
                    FAILED(args->get_KeyEventKind(&kind)) || kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN ||
                    FAILED(args->get_VirtualKey(&key)) || GetKeyState(VK_MENU) < 0) return S_OK;
                const bool control = GetKeyState(VK_CONTROL) < 0;
                const bool shift = GetKeyState(VK_SHIFT) < 0;
                if (control && !shift && (key == 'C' || key == VK_INSERT)) {
                    state->copySequence = GetClipboardSequenceNumber();
                    PostMessageW(state->parent,htmlCopySelection,state->generation,0);
                }
                if (!state->shortcutMessage) return S_OK;
                if (key == 'F' && control && !shift) {
                    PostMessageW(state->parent,state->shortcutMessage,static_cast<WPARAM>(PreviewShortcut::search),0);
                    return args->put_Handled(TRUE);
                }
                if (!control && key == VK_F3 && !state->findText.empty()) {
                    const auto shortcut = shift ? PreviewShortcut::findPrevious : PreviewShortcut::findNext;
                    PostMessageW(state->parent,state->shortcutMessage,static_cast<WPARAM>(shortcut),0);
                    return args->put_Handled(TRUE);
                }
                if (!control && !shift && key == VK_ESCAPE && !state->findText.empty()) {
                    PostMessageW(state->parent,state->shortcutMessage,static_cast<WPARAM>(PreviewShortcut::closeFind),0);
                    return args->put_Handled(TRUE);
                }
                if (key == VK_F6 && !control) {
                    const auto shortcut = shift ? PreviewShortcut::previousPane : PreviewShortcut::nextPane;
                    PostMessageW(state->parent,state->shortcutMessage,static_cast<WPARAM>(shortcut),0);
                    return args->put_Handled(TRUE);
                }
                return S_OK;
            }).Get(),&token);
        if (FAILED(view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [weak](auto*,auto* args) {
                if (const auto state = weak.lock()) {
                    try { return state->resource(args); }
                    catch (...) { return state->respond(args,{},L"Cache-Control: no-store",403); }
                }
                return S_OK;
            }).Get(),&token))) return E_FAIL;
        ComPtr<ICoreWebView2_2> responses;
        if (SUCCEEDED(view.As(&responses)))
            (void)responses->add_WebResourceResponseReceived(Callback<ICoreWebView2WebResourceResponseReceivedEventHandler>(
                [weak](auto*,auto* args) -> HRESULT {
                    if (const auto state = weak.lock()) {
                        try { return state->image_response(args); }
                        catch (...) {}
                    }
                    return S_OK;
                }).Get(),&token);
        if (FAILED(view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [weak](auto*,auto* args) {
                const auto state = weak.lock();
                LPWSTR raw{};
                args->get_Uri(&raw);
                const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> uri(raw,CoTaskMemFree);
                if (state && raw && state->mail) {
                    const std::wstring_view url(raw);
                    if (url == state->document || (url.starts_with(state->document) &&
                            url.substr(state->document.size()).starts_with(L"#"))) {
                        if (url == state->document) args->get_NavigationId(&state->navigationId);
                        return S_OK;
                    }
                    BOOL clicked{};
                    args->get_IsUserInitiated(&clicked);
                    if (state->interactive() && clicked) open_link(state->parent,raw);
                }
                return args->put_Cancel(TRUE);
            }).Get(),&token))) return E_FAIL;
        if (FAILED(view->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [](auto*,auto* args) { return args->put_Cancel(TRUE); }).Get(),&token))) return E_FAIL;
        if (FAILED(view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [weak](auto*,auto* args) {
                args->put_Handled(TRUE);
                BOOL clicked{};
                const auto state = weak.lock();
                LPWSTR raw{};
                if (!state || !state->interactive() || FAILED(args->get_IsUserInitiated(&clicked)) || !clicked ||
                    FAILED(args->get_Uri(&raw))) return S_OK;
                const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> uri(raw,CoTaskMemFree);
                open_link(state->parent,raw);
                return S_OK;
            }).Get(),&token))) return E_FAIL;
        if (FAILED(view->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
            [](auto*,auto* args) { return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY); }).Get(),&token))) return E_FAIL;
        ComPtr<ICoreWebView2_2> documentEvents;
        if (FAILED(view.As(&documentEvents)) || FAILED(documentEvents->add_DOMContentLoaded(
            Callback<ICoreWebView2DOMContentLoadedEventHandler>([weak](auto*,auto* args) {
                if (const auto state = weak.lock()) {
                    UINT64 id{};
                    if (state->serving && SUCCEEDED(args->get_NavigationId(&id)) && id == state->navigationId)
                        state->complete(true);
                }
                return S_OK;
            }).Get(),&token))) return E_FAIL;
        ComPtr<ICoreWebView2_4> downloads;
        if (FAILED(view.As(&downloads)) || FAILED(downloads->add_DownloadStarting(
            Callback<ICoreWebView2DownloadStartingEventHandler>([](auto*,auto* args) {
                args->put_Handled(TRUE);
                return args->put_Cancel(TRUE);
            }).Get(),&token))) return E_FAIL;
        return view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [weak](auto*,auto* args) {
                if (const auto state = weak.lock()) {
                    UINT64 id{};
                    BOOL success{};
                    if (SUCCEEDED(args->get_NavigationId(&id)) && id == state->navigationId &&
                        SUCCEEDED(args->get_IsSuccess(&success))) {
                        if (!state->loaded) state->complete(success != FALSE);
                        else if (success) state->fit_document();
                    }
                }
                return S_OK;
            }).Get(),&token);
    }
    void start() {
        const auto weak = weak_from_this();
        const auto profile = data_directory() / L"MailWebView";
        const auto result = fw3::ui::create_webview_environment(profile.c_str(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [weak](HRESULT hr,ICoreWebView2Environment* env) {
                    const auto state = weak.lock();
                    if (!state) return S_OK;
                    state->environment = env;
                    ComPtr<ICoreWebView2Environment10> profiles;
                    ComPtr<ICoreWebView2ControllerOptions> options;
                    if (FAILED(hr) || !env || FAILED(state->environment.As(&profiles)) ||
                        FAILED(profiles->CreateCoreWebView2ControllerOptions(&options)) ||
                        FAILED(options->put_IsInPrivateModeEnabled(TRUE))) {
                        state->fail();
                        return S_OK;
                    }
                    const auto result = profiles->CreateCoreWebView2ControllerWithOptions(state->parent,options.Get(),
                        Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [weak](HRESULT status,ICoreWebView2Controller* controller) {
                                const auto preview = weak.lock();
                                if (!preview) return S_OK;
                                preview->controller = controller;
                                if (FAILED(status) || !controller || FAILED(preview->install())) preview->fail();
                                else {
                                    controller->put_IsVisible(FALSE);
                                    controller->put_Bounds(preview->bounds);
                                    preview->navigate();
                                }
                                return S_OK;
                            }).Get());
                    if (FAILED(result)) state->fail();
                    return S_OK;
                }).Get());
        if (FAILED(result)) fail();
    }
};

HtmlPreview::~HtmlPreview() { close(); }

void HtmlPreview::initialize_viewer(HWND parent,HWND cover) {
    if (state_) return;
    // Establish only the empty, network-disabled rendering context. No store access.
    static const HtmlMail blank{"<!doctype html><html><body></body></html>"};
    show(parent,cover,blank,false,false,{}, {},0,0);
    if (state_->failed) return;
    // Use the empty pane's actual bounds, behind the native cover.
    state_->initializing = true;
    RECT rect{};
    GetWindowRect(cover,&rect);
    MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&rect),2);
    state_->bounds = rect;
}

void HtmlPreview::show(HWND parent,HWND cover,const HtmlMail& mail,bool organized,bool externalImages,std::string_view messageKey,
                       std::function<void(bool)> ready,UINT shortcutMessage,UINT imageReadyMessage) {
    const bool start = !state_;
    if (start) state_ = std::make_shared<State>();
    const auto state = state_;
    state->initializing = false;
    state->parent = parent;
    state->cover = cover;
    state->shortcutMessage = shortcutMessage;
    state->mail = &mail;
    state->organized = organized;
    state->external = externalImages;
    state->messageKey = messageKey;
    {
        const std::lock_guard lock(state->imagePipe->mutex);
        state->imagePipe->parent = parent;
        state->imagePipe->message = imageReadyMessage;
    }
    state->ready = std::move(ready);
    if (start) state->start();
    else if (state->failed) state->complete(false);
    else state->navigate();
}

void HtmlPreview::present(WPARAM token) {
    const auto state = state_;
    if (!state || !state->loaded || !state->mail) return;
    const auto follow = state->revealFrame.take(token);
    if (!follow || (*follow && state->revealFrame.request(state->parent,htmlFrameReady,0))) return;
    state->reveal();
}

bool HtmlSurface::paint(HWND target) const {
    RECT area{};
    if (!decoded.load(std::memory_order_acquire) || dpi != GetDpiForWindow(target) || !GetWindowRect(target,&area) ||
        width != area.right-area.left || height != area.bottom-area.top) return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    PAINTSTRUCT ps{};
    const auto dc = BeginPaint(target,&ps);
    SetDIBitsToDevice(dc,0,0,width,height,0,0,0,height,pixels.data(),&info,DIB_RGB_COLORS);
    EndPaint(target,&ps);
    return true;
}

namespace {
// SHCreateMemStream is thread-safe. The worker owns the stream after capture
// and publishes pixels once, without retaining the preview or its window.
struct SurfaceDecode {
    ComPtr<IStream> stream;
    std::shared_ptr<HtmlSurface> result;
    void decode() {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT w{},h{};
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
            FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder)) ||
            FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
            (!result->width ? (!w || !h || w > 16384 || h > 16384 || w*h > 16000000) :
                w != static_cast<UINT>(result->width) || h != static_cast<UINT>(result->height)) ||
            FAILED(factory->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,
                nullptr,0,WICBitmapPaletteTypeCustom))) return;
        if (!result->width) { result->width = w; result->height = h; }
        result->pixels.resize(w*h*4);
        if (SUCCEEDED(converter->CopyPixels(nullptr,w*4,w*h*4,result->pixels.data())))
            result->decoded.store(true,std::memory_order_release);
    }
    static void CALLBACK run(PTP_CALLBACK_INSTANCE,void* context) {
        std::unique_ptr<SurfaceDecode> job(static_cast<SurfaceDecode*>(context));
        const auto hr = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if (FAILED(hr)) return;
        try { job->decode(); } catch (const std::bad_alloc&) {}
        CoUninitialize();
    }
};
}

void HtmlPreview::capture(HtmlMail& message) {
    const auto state = state_;
    if (!state || !state->interactive() || state->capturing || state->mail != &message ||
        state->external || state->fitting || !state->findText.empty() ||
        message.surface || !state->view || IsIconic(state->parent) || !IsWindowVisible(state->parent)) return;
    const int width = state->bounds.right-state->bounds.left, height = state->bounds.bottom-state->bounds.top;
    if (width <= 0 || height <= 0 || int64_t(width)*height > 3000000) return;
    const auto dpi = GetDpiForWindow(state->parent);
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr,0));
    if (!stream) return;
    LASTINPUTINFO input{sizeof(LASTINPUTINFO)};
    if (!GetLastInputInfo(&input)) return;
    const auto cb = Callback<ICoreWebView2CapturePreviewCompletedHandler>(
        [weak=state->weak_from_this(),id=state->generation,stream,width,height,dpi,target=&message,input](HRESULT hr) -> HRESULT {
            const auto current = weak.lock();
            if (!current) return S_OK;
            current->capturing = false;
            LASTINPUTINFO latest{sizeof(LASTINPUTINFO)};
            if (FAILED(hr) || !current->interactive() || current->mail != target || id != current->generation ||
                !GetLastInputInfo(&latest) || latest.dwTime != input.dwTime ||
                FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr))) return S_OK;
            try {
                auto job = std::make_unique<SurfaceDecode>();
                job->stream = stream;
                auto result = std::make_shared<HtmlSurface>();
                result->width = width; result->height = height; result->dpi = dpi;
                job->result = result;
                auto raw = job.release();
                if (TrySubmitThreadpoolCallback(SurfaceDecode::run,raw,nullptr))
                    target->surface = std::move(result);
                else delete raw;
            } catch (const std::bad_alloc&) {}
            return S_OK;
        });
    const auto check = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
        [weak=state->weak_from_this(),id=state->generation,stream,cb](HRESULT hr,PCWSTR json) -> HRESULT {
            const auto current = weak.lock();
            if (!current) return S_OK;
            current->capturing = false;
            if (FAILED(hr) || !json || id != current->generation || !current->interactive() ||
                current->fitting || !current->findText.empty()) return S_OK;
            try {
                const auto metrics = nlohmann::json::parse(utf8(json));
                const auto& viewport = metrics.at("cssLayoutViewport");
                if (viewport.at("pageX") != 0 || viewport.at("pageY") != 0) return S_OK;
            } catch (const nlohmann::json::exception&) { return S_OK; }
            current->capturing = SUCCEEDED(current->view->CapturePreview(
                COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,stream.Get(),cb.Get()));
            return S_OK;
        });
    state->capturing = SUCCEEDED(state->view->CallDevToolsProtocolMethod(L"Page.getLayoutMetrics",L"{}",check.Get()));
}

void HtmlPreview::finish_image_requests() {
    if (state_) state_->finish_image_requests();
}

namespace {
void put_clipboard(UINT format,const void* bytes,size_t size) {
    const auto block = GlobalAlloc(GMEM_MOVEABLE,size);
    if (!block) return;
    if (auto data = GlobalLock(block)) {
        memcpy(data,bytes,size);
        GlobalUnlock(block);
        if (SetClipboardData(format,block)) return;
    }
    GlobalFree(block);
}

struct ImageCopy {
    HWND owner{};
    std::weak_ptr<DWORD> ticket;
    HtmlImage image;
    std::string key;
    std::wstring url;

    static void CALLBACK run(PTP_CALLBACK_INSTANCE,void* context) noexcept {
        std::unique_ptr<ImageCopy> task(static_cast<ImageCopy*>(context));
        const auto hr = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if (FAILED(hr)) return;
        try {
            if (!task->ticket.expired()) task->copy();
        } catch (...) {}
        CoUninitialize();
    }
    void copy();
};

void ImageCopy::copy() {
    if (!url.empty()) {
        auto cached = external_images::load(key,url);
        if (!cached) return;
        image = std::move(*cached);
    }
    if (image.bytes.empty() || image.bytes.size() > external_images::maxImageBytes) return;
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(image.bytes.data()),static_cast<UINT>(image.bytes.size())));
    if (!stream) return;
    SurfaceDecode job{stream,std::make_shared<HtmlSurface>()};
    job.decode();
    const auto& bitmap = *job.result;
    if (!bitmap.decoded || ticket.expired()) return;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = bitmap.width;
    info.biHeight = -bitmap.height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    std::vector<BYTE> dib(sizeof(info)+bitmap.pixels.size());
    memcpy(dib.data(),&info,sizeof(info));
    memcpy(dib.data()+sizeof(info),bitmap.pixels.data(),bitmap.pixels.size());
    const auto sequence = ticket.lock();
    if (!sequence || !IsWindow(owner) || !OpenClipboard(owner)) return;
    if (*sequence == GetClipboardSequenceNumber() && EmptyClipboard()) {
        put_clipboard(CF_DIB,dib.data(),dib.size());
        if (image.type == "image/png") put_clipboard(RegisterClipboardFormatW(L"PNG"),image.bytes.data(),image.bytes.size());
    }
    CloseClipboard();
}
}

void HtmlPreview::copy_selection(WPARAM generation) {
    const auto state = state_;
    if (!state || !state->interactive() || state->generation != generation) return;
    state->pendingCopy.reset();
    const auto done = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
        [weak=state->weak_from_this(),generation,sequence=state->copySequence](HRESULT hr,PCWSTR value) noexcept -> HRESULT {
            auto s = weak.lock();
            if (!s || !s->interactive() || !s->mail || generation != s->generation || FAILED(hr) || !value) return S_OK;
            try {
                const auto data = nlohmann::json::parse(utf8(value));
                if (data.contains("image")) {
                    const auto src = data.at("image").get<std::string>();
                    const auto url = wide(src);
                    auto task = std::make_unique<ImageCopy>();
                    if (const auto image = s->inline_image(url)) {
                        if (image->bytes.size() > external_images::maxImageBytes) return S_OK;
                        task->image = *image;
                    } else if (s->external && web_address(url) && !url.starts_with(previewOrigin)) {
                        task->key = s->messageKey;
                        task->url = url;
                    } else if (src.starts_with("data:image/") && src.size() < 2*external_images::maxImageBytes) {
                        const auto pos = src.find(";base64,");
                        if (pos == src.npos) return S_OK;
                        task->image = {src.substr(5,pos-5),unbase64(src.substr(pos+8))};
                    } else return S_OK;
                    task->owner = s->parent;
                    s->pendingCopy = std::make_shared<DWORD>(sequence);
                    task->ticket = s->pendingCopy;
                    auto raw = task.release();
                    if (!TrySubmitThreadpoolCallback(ImageCopy::run,raw,nullptr)) delete raw;
                } else if (data.contains("fixed")) {
                    const auto crlf = [](const std::string& text) {
                        std::wstring out;
                        for (auto c : wide(text)) {
                            if (c == L'\n') out += L'\r';
                            out += c;
                        }
                        return out;
                    };
                    const auto expected = crlf(data.at("text").get<std::string>());
                    const auto fixed = crlf(data.at("fixed").get<std::string>());
                    if (GetClipboardSequenceNumber() != sequence && OpenClipboard(s->parent)) {
                        auto block = GetClipboardData(CF_UNICODETEXT);
                        if (auto text = static_cast<const wchar_t*>(GlobalLock(block))) {
                            const bool match = GlobalSize(block) >= (expected.size()+1)*sizeof(wchar_t) &&
                                !memcmp(text,expected.c_str(),(expected.size()+1)*sizeof(wchar_t));
                            GlobalUnlock(block);
                            if (match) put_clipboard(CF_UNICODETEXT,fixed.c_str(),(fixed.size()+1)*sizeof(wchar_t));
                        }
                        CloseClipboard();
                    }
                }
            } catch (...) {}
            return S_OK;
        });
    state->view->ExecuteScript(State::selectionQuery,done.Get());
}

void HtmlPreview::show_copy_menu(const fw3::ui::Context& core) {
    const auto state = state_;
    if (!state) return;
    const auto request = std::move(state->copyMenu);
    if (!request || !state->interactive() || request->generation != state->generation) return;
    auto point = request->location;
    point.x += state->bounds.left;
    point.y += state->bounds.top;
    ClientToScreen(state->parent,&point);
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    constexpr UINT copy = 1;
    AppendMenuW(menu,request->enabled ? MF_STRING : MF_STRING | MF_GRAYED,copy,L"복사");
    const auto selected = fw3::ui::track_popup_menu(core,menu,TPM_RIGHTBUTTON,point.x,point.y,state->parent,
        {{copy,fw3::ui::ToolIcon::clipboard}});
    DestroyMenu(menu);
    if (selected == copy && state->interactive() && request->generation == state->generation) {
        state->copySequence = GetClipboardSequenceNumber();
        request->args->put_SelectedCommandId(request->command);
        PostMessageW(state->parent,htmlCopySelection,state->generation,0);
    }
}

void HtmlPreview::layout(RECT bounds,bool visible) {
    if (!state_) return;
    const bool moved = !EqualRect(&state_->bounds,&bounds);
    const bool resized = bounds.right - bounds.left != state_->bounds.right - state_->bounds.left;
    state_->bounds = bounds;
    state_->visible = visible;
    if (state_->controller) {
        if (moved) state_->controller->put_Bounds(bounds);
        state_->visibility();
        if (resized) state_->fit_document();
    }
}

bool HtmlPreview::focus() {
    return state_ && state_->controller && state_->interactive() &&
        SUCCEEDED(state_->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC));
}

bool HtmlPreview::find(std::wstring_view text,bool previous,std::function<void(int)> completed) {
    if (!state_ || !state_->loaded || !state_->view || text.empty()) return false;
    auto& state = *state_;
    if (!state.finder) {
        ComPtr<ICoreWebView2_28> view;
        if (FAILED(state.view.As(&view)) || FAILED(view->get_Find(&state.finder))) return false;
    }
    if (state.findReady && state.findText == text) {
        if (FAILED(previous ? state.finder->FindPrevious() : state.finder->FindNext())) return false;
        INT32 count{};
        completed(SUCCEEDED(state.finder->get_MatchCount(&count)) ? count : -1);
        return true;
    }

    state.stop_find();
    ComPtr<ICoreWebView2Environment15> environment;
    ComPtr<ICoreWebView2FindOptions> options;
    const std::wstring query(text);
    if (FAILED(state.environment.As(&environment)) || FAILED(environment->CreateFindOptions(&options)) ||
        FAILED(options->put_FindTerm(query.c_str())) || FAILED(options->put_SuppressDefaultFindDialog(TRUE))) return false;
    state.findText = query;
    const auto revision = state.findRevision;
    const auto weak = state.weak_from_this();
    const auto handler = Callback<ICoreWebView2FindStartCompletedHandler>(
        [weak,revision,previous,completed=std::move(completed)](HRESULT result) {
            const auto state = weak.lock();
            if (!state || revision != state->findRevision) return S_OK;
            INT32 count{};
            state->findReady = SUCCEEDED(result) && SUCCEEDED(state->finder->get_MatchCount(&count));
            if (state->findReady && previous && count > 1) state->finder->FindPrevious();
            completed(state->findReady ? count : -1);
            return S_OK;
        });
    if (SUCCEEDED(state.finder->Start(options.Get(),handler.Get()))) return true;
    state.stop_find();
    return false;
}

void HtmlPreview::stop_find() {
    if (state_) state_->stop_find();
}

bool HtmlPreview::replacing_in_place() const {
    return state_ && state_->inPlace && !IsWindowVisible(state_->cover);
}

bool HtmlPreview::awaiting_presentation() const {
    return replacing_in_place() && state_->loaded && state_->navigating;
}

void HtmlPreview::clear(bool switching) {
    if (!state_) return;
    // A committed, offline frame can replace its document in one compositor
    // update. Never carry this across a network-enabled view or a cancellation.
    state_->inPlace = switching && state_->interactive() && !state_->external &&
        !state_->localFrame.empty() && !IsWindowVisible(state_->cover);
    state_->blankFrame = switching && state_->initializing && state_->loaded;
    state_->switchingMessage |= state_->loaded && !state_->initializing;
    state_->initializing = false;
    state_->revealFrame.cancel();
    state_->copyMenu.reset();
    state_->cancel_image_requests();
    state_->stop_find();
    state_->mail = nullptr;
    state_->ready = {};
    state_->navigating = switching && !state_->localFrame.empty();
    state_->loaded = false;
    state_->serving = false;
    state_->external = false;
    if (!state_->navigating) {
        state_->visibility();
        if (state_->view) state_->view->Stop();
    }
}

void HtmlPreview::close() {
    clear();
    if (state_) {
        const std::lock_guard lock(state_->imagePipe->mutex);
        state_->imagePipe->parent = nullptr;
        state_->imagePipe->completed.clear();
    }
    if (state_ && state_->controller) state_->controller->Close();
    state_.reset();
}
}
