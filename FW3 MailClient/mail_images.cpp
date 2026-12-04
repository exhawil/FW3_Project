#include "mail_images.hpp"
#include "Fw3AppLaunch.hpp"
#include "Fw3MailImage.hpp"
#include "Fw3MailDocument.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <map>
#include <memory>
#include <thread>
#include <shlobj.h>
#include <shellapi.h>
#include <richedit.h>
#include <richole.h>
#include <ole2.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <wrl/implements.h>



namespace mail {
namespace {
using fw3::preview_wire::ImageHeader;
constexpr unsigned maxImageSide = fw3::preview_wire::maxSide;
constexpr size_t maxImages = 6;

// Image positions come from HTML, while the first preview uses the stored plain text.
// Remap positions only when the surrounding text gives a unique, ordered match.
bool align_preview_images(std::string_view html,std::string_view plain,std::vector<PreviewImagePlacement>& placements) {
    struct Text {
        std::string content;
        std::vector<size_t> offsets;
        explicit Text(std::string_view source) {
            content.reserve(source.size());
            offsets.reserve(source.size());
            for (size_t i = 0; i < source.size(); ++i) {
                if (std::string_view(" \r\n\t\v\f").find(source[i]) != std::string_view::npos) continue;
                if (source[i] == '\xc2' && i+1 < source.size() && source[i+1] == '\xa0') { ++i; continue; }
                content += source[i];
                offsets.push_back(i);
            }
            offsets.push_back(source.size());
        }
    };
    if (plain.empty() || placements.empty()) return false;
    const Text source(html.substr(0,65536+96)), target(plain);
    if (target.content.empty() && !source.content.empty()) return false;
    const bool sameText = source.content == target.content;
    const auto unique = [&](std::string_view context) {
        const auto first = target.content.find(context);
        return first != target.content.npos && target.content.find(context,first+1) == target.content.npos ?
            first : target.content.npos;
    };
    auto mapped = placements;
    size_t previousOffset = 0;
    for (auto& image : mapped) {
        const auto at = std::ranges::lower_bound(source.offsets,image.offset);
        if (at == source.offsets.end()) return false;
        const size_t boundary = static_cast<size_t>(at-source.offsets.begin());
        const auto gapStart = boundary ? source.offsets[boundary-1]+1 : 0;
        const auto gap = html.substr(gapStart,image.offset-gapStart);
        size_t destination = target.content.npos;
        if (sameText) destination = boundary;
        else {
            for (const size_t n : {48,24,16,8}) {
                const auto before = std::min(n,boundary);
                const auto after = std::min(n,source.content.size()-boundary);
                if (before+after < 8) continue;
                const auto found = unique(std::string_view(source.content).substr(boundary-before,before+after));
                if (found != target.content.npos) { destination = found+before; break; }
            }
            if (destination == target.content.npos) {
                const auto before = std::min<size_t>(48,boundary);
                const auto after = std::min<size_t>(48,source.content.size()-boundary);
                const auto left = before >= 16 ? unique(std::string_view(source.content).substr(boundary-before,before)) : target.content.npos;
                const auto right = after >= 16 ? unique(std::string_view(source.content).substr(boundary,after)) : target.content.npos;
                if (left != target.content.npos && right == target.content.npos) destination = left+before;
                if (right != target.content.npos && left == target.content.npos) destination = right;
            }
        }
        if (destination == target.content.npos) return false;
        const auto first = destination ? target.offsets[destination-1]+1 : 0;
        const auto last = target.offsets[destination];
        auto offset = first;
        auto lineBreaks = std::ranges::count(gap,'\n');
        if (!lineBreaks && !gap.empty() && plain.substr(first,last-first).find('\n') == plain.npos) offset = last;
        for (; lineBreaks && offset < last; ++offset)
            if (plain[offset] == '\n') --lineBreaks;
        if (offset < previousOffset) return false;
        image.offset = offset;
        previousOffset = offset;
    }
    placements = std::move(mapped);
    return true;
}

struct Handle {
    HANDLE value{};
    ~Handle() { if (*this) CloseHandle(value); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

fs::path image_cli() {
    if (auto path = fw3::app::find(L"fw3image.exe"); !path.empty()) return path;
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,KF_FLAG_DONT_VERIFY,nullptr,&raw))) return {};
    const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> folder(raw,CoTaskMemFree);
    auto path = fs::path(folder.get()) / L"FW3 ImageView" / L"fw3image.exe";
    std::error_code ec;
    return fs::is_regular_file(path,ec) ? path : fs::path{};
}

}

std::optional<std::string> capture_local_cli(const fs::path& cli,std::span<const std::wstring> arguments,
    const fs::path& output,size_t limit,std::stop_token stop,DWORD timeout) {
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    Handle target{CreateFileW(output.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr)};
    Handle null{CreateFileW(L"NUL",GENERIC_READ | GENERIC_WRITE,FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if (!target || !null) return {};
    SIZE_T bytes{};
    InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
    std::vector<std::byte> storage(bytes);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attributes,1,0,&bytes)) return {};
    struct AttributeGuard {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~AttributeGuard() { DeleteProcThreadAttributeList(list); }
    } guard{attributes};
    HANDLE inherited[]{target.value,null.value};
    if (!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr))
        return {};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = startup.StartupInfo.hStdError = null.value;
    startup.StartupInfo.hStdOutput = target.value;
    startup.lpAttributeList = attributes;
    auto command = fw3::app::quote(cli.native());
    for (const auto& argument : arguments) command += L" " + fw3::app::quote(argument);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(cli.c_str(),command.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,nullptr,nullptr,&startup.StartupInfo,&info)) return {};
    CloseHandle(info.hThread);
    Handle process{info.hProcess};
    CloseHandle(target.value);
    target.value = nullptr;
    const auto started = GetTickCount64();
    for (;;) {
        if (WaitForSingleObject(process.value,40) == WAIT_OBJECT_0) break;
        std::error_code ec;
        const auto size = fs::file_size(output,ec);
        if (stop.stop_requested() || GetTickCount64() - started > timeout || (!ec && size > limit)) {
            TerminateProcess(process.value,1);
            WaitForSingleObject(process.value,1000);
            return {};
        }
    }
    DWORD exitCode{};
    if (!GetExitCodeProcess(process.value,&exitCode) || exitCode || stop.stop_requested()) return {};
    return read_file(output,limit);
}

namespace {
PreviewImage make_image(std::wstring name,std::string_view data) {
    auto bitmap = fw3::mailimage::decode(data);
    return {std::move(name),std::move(bitmap.dib),bitmap.width,bitmap.height};
}
}

bool insert_body_image(HWND body,const PreviewImage& image,int width,UINT dpi,unsigned displayWidth,unsigned displayHeight) {
    int height = 0;
    if (displayWidth) {
        const auto requested = std::max(1,MulDiv(displayWidth,dpi,96));
        width = std::clamp(width,1,requested);
        if (displayHeight) height = std::max(1,MulDiv(displayHeight,width,displayWidth));
    }
    return fw3::mailimage::insert(body,image.dib,image.width,image.height,width,dpi,0,height);
}

PreviewImages read_preview_images(const fs::path& database,Id id,std::stop_token stop,
                                  std::string& previewSource,Id& revision,const PreviewAttachmentsReady& attachmentsReady) {
    PreviewImages result;
    Store store(database,true,500,Store::CacheUse::metadata,Store::OpenMode::readOnly);
    if (stop.stop_requested()) return result;
    store.begin_read();
    revision = store.content_revision(id);
    previewSource = store.preview(id);
    if (stop.stop_requested()) return result;
    const auto indexed = store.cached_file_history(id);
    if (!indexed && !store.may_have_mime_parts(id,true)) return result;
    std::map<std::wstring,ShellFileIcon> icons;
    const auto append = [&](size_t i,std::string_view filename,size_t bytes) {
        auto name = filename.empty() ? L"첨부 파일 " + std::to_wstring(i + 1) : wide(filename);
        auto extension = fs::path(name).extension().wstring();
        if (extension.size() > 24 ||
            extension.find_first_not_of(L".abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_+-") != extension.npos)
            extension.clear();
        std::ranges::transform(extension,extension.begin(),[](wchar_t ch) {
            return static_cast<wchar_t>(std::towlower(ch));
        });
        auto [icon,inserted] = icons.try_emplace(extension);
        if (inserted) {
            SHFILEINFOW info{};
            const auto sample = L"attachment" + extension;
            if (SHGetFileInfoW(sample.c_str(),FILE_ATTRIBUTE_NORMAL,&info,sizeof(info),
                               SHGFI_USEFILEATTRIBUTES | SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon)
                icon->second.reset(info.hIcon,DestroyIcon);
        }
        result.attachments.push_back({i,std::move(name),bytes,icon->second});
    };
    const auto publish = [&] {
        if (!result.attachments.empty() && attachmentsReady && !stop.stop_requested())
            attachmentsReady(result.attachments);
    };
    bool textOnly = false;
    if (indexed) {
        for (const auto& part : *indexed) {
            if (stop.stop_requested()) return {};
            if (!part.embedded) append(part.part,part.name,static_cast<size_t>(part.bytes));
        }
        publish();
        textOnly = std::ranges::none_of(*indexed,[](const auto& file) { return file.embedded || file.image; });
        if (textOnly && !store.may_have_mime_parts(id,true)) return result;
    }
    if (stop.stop_requested()) return {};
    const auto message = [&] {
        const auto raw = store.raw(id);
        store.commit();
        return textOnly ? parse(raw,false) : parse_preview_assets(raw);
    }();
    if (stop.stop_requested()) return {};
    if (!indexed) {
        const auto embedded = inline_image_parts(message);
        for (size_t i = 0; i < message.attachments.size(); ++i) {
            if (stop.stop_requested()) return {};
            const auto& part = message.attachments[i];
            if (!embedded[i]) append(i,part.name,part.indexedBytes == SIZE_MAX ? part.data.size() : part.indexedBytes);
        }
        publish();
    }
    if (message.html.empty()) return result;
    size_t skipped = 0;
    std::vector<size_t> queued(message.attachments.size(),SIZE_MAX);
    std::vector<size_t> parts;
    const auto source_body = std::string_view(message.html).substr(0,2 * 1024 * 1024);
    const bool composed = source_body.find("<!--FW3 Document Edit-->") != source_body.npos ||
        source_body.find(fw3::maildoc::editableBegin) != source_body.npos;
    std::vector<HtmlImageReference> htmlImages;
    auto body = html_image_text(source_body,[&](std::string_view src,unsigned width,unsigned height,std::string& output) {
        if (stop.stop_requested()) return;
        const auto index = image_part_index(message,src);
        htmlImages.push_back({static_cast<size_t>(src.data()-source_body.data()),src.size(),index});
        if (index == message.attachments.size()) return;
        if (output.size() > 65536 || result.locations.size() >= 12) return;
        const auto* part = &message.attachments[index];
        if (part->data.empty()) return;
        if (queued[index] == SIZE_MAX) {
            if (parts.size() == maxImages) { ++skipped; return; }
            queued[index] = parts.size();
            parts.push_back(index);
        }
        result.locations.push_back({output.size(),queued[index],width,height});
    },composed ? &result.colors : nullptr,[&](std::string_view src) {
        if (stop.stop_requested()) return;
        htmlImages.push_back({static_cast<size_t>(src.data()-source_body.data()),src.size(),image_part_index(message,src)});
    });
    if (stop.stop_requested()) return {};
    result.html = prepare_html_mail(message,source_body,std::move(htmlImages));
    const auto preserve_body = [&] {
        if (!composed) {
            // A supplied text part is already in the stored preview. Only improve generated text.
            if ((message.bodyFromHtml || message.body.find_first_not_of(" \t\r\n") == message.body.npos) &&
                body.find_first_not_of(" \t\r\n") != body.npos) result.body = std::move(body);
            return;
        }
        if (result.colors.empty() && result.locations.empty()) return;
        auto plain = previewSource;
        auto offsets = result.locations;
        for (size_t i = 0; i < result.colors.size(); ++i) {
            offsets.push_back({result.colors[i].start,result.locations.size()+2*i});
            offsets.push_back({result.colors[i].end,result.locations.size()+2*i+1});
        }
        for (size_t i = 0; i < result.locations.size(); ++i) offsets[i].index = i;
        std::ranges::stable_sort(offsets,{},&PreviewImagePlacement::offset);
        if (align_preview_images(body,plain,offsets)) {
            for (const auto& point : offsets) {
                if (point.index < result.locations.size()) result.locations[point.index].offset = point.offset;
                else {
                    const auto index = point.index-result.locations.size();
                    auto& color = result.colors[index/2];
                    (index%2 ? color.end : color.start) = point.offset;
                }
            }
            result.body = std::move(plain);
        } else if (result.locations.empty() || align_preview_images(body,plain,result.locations)) {
            result.colors.clear();
            if (!result.locations.empty()) result.body = std::move(plain);
        } else result.body = std::move(body);
    };
    if (parts.empty() || !composed) {
        if (!composed) result.locations.clear();
        preserve_body();
        return result;
    }
    const auto cli = image_cli();
    if (cli.empty()) {
        result.locations.clear();
        result.notice = L"본문 이미지를 표시하려면 FW3 ImageView를 설치하세요.";
        preserve_body();
        return result;
    }
    std::vector<PreviewImage> decoded(parts.size());
    const auto decodePart = [&](size_t job) {
        const auto index = parts[job];
        const auto* part = &message.attachments[index];
        const auto stem = fs::temp_directory_path() / (L"fw3-mail-image-" + wide(random_hex(12)));
        auto ext = fs::path(wide(part->name)).extension().native();
        if (ext.empty() || ext.size() > 9 || ext.find_first_not_of(L".0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != ext.npos) {
            auto type = part->type.substr(6);
            if (type.empty() || type.size() > 8 || type.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz") != type.npos)
                type = "bin";
            ext = L"." + wide(type);
        }
        struct Files {
            fs::path input, output;
            ~Files() { std::error_code ec; fs::remove(input,ec); fs::remove(output,ec); }
        } files{stem.native() + ext,stem.native() + L".preview"};
        try {
            write_file(files.input,part->data);
            const auto side = std::to_wstring(maxImageSide);
            const std::wstring arguments[]{L"preview",files.input.native(),side,side};
            constexpr size_t limit = sizeof(ImageHeader) + size_t(maxImageSide)*maxImageSide*4;
            const auto bytes = capture_local_cli(cli,arguments,files.output,limit,stop);
            if (!bytes) return;
            auto image = make_image(wide(part->name),*bytes);
            image.partIndex = index;
            decoded[job] = std::move(image);
        } catch (const std::exception&) {}
    };
    std::atomic<size_t> next{};
    const auto decode = [&] {
        while (!stop.stop_requested()) {
            const auto job = next.fetch_add(1,std::memory_order_relaxed);
            if (job >= parts.size()) break;
            // Each worker owns a distinct output slot and calls ImageView with its own files.
            try { decodePart(job); }
            catch (const std::exception&) {}
        }
    };
    {
        std::jthread helper;
        if (parts.size() > 1) {
            try { helper = std::jthread(decode); }
            catch (const std::system_error&) {} // The current worker can still decode the whole message.
        }
        decode();
    }
    if (stop.stop_requested()) return {};
    std::vector<size_t> delivered(decoded.size(),SIZE_MAX);
    for (size_t i = 0; i < decoded.size(); ++i) {
        if (!decoded[i].width) { ++skipped; continue; }
        delivered[i] = result.items.size();
        result.items.push_back(std::move(decoded[i]));
    }
    std::erase_if(result.locations,[&](const auto& at) { return delivered[at.index] == SIZE_MAX; });
    for (auto& at : result.locations) at.index = delivered[at.index];
    preserve_body();
    if (skipped) result.notice = L"표시하지 못한 본문 이미지 " + std::to_wstring(skipped) + L"개";
    return result;
}
}
