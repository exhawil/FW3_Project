#pragma once

#include "mail.hpp"
#include "html_preview.hpp"
#include <windows.h>
#include <memory>
#include <functional>
#include <span>
#include <type_traits>

namespace mail {
struct PreviewImage {
    std::wstring name;
    std::string dib;
    unsigned width{}, height{};
    size_t partIndex{};
};
using ShellFileIcon = std::shared_ptr<std::remove_pointer_t<HICON>>;
struct MailAttachment {
    size_t index{};
    std::wstring name;
    size_t bytes{};
    ShellFileIcon icon;
};
struct PreviewImagePlacement { size_t offset, index; unsigned width{}, height{}; };
struct PreviewImages {
    std::vector<PreviewImage> items;
    std::vector<MailAttachment> attachments;
    std::string body;
    std::vector<PreviewImagePlacement> locations;
    std::vector<HtmlColorSpan> colors;
    std::wstring notice;
    HtmlMail html;
};
using PreviewAttachmentsReady = std::function<void(const std::vector<MailAttachment>&)>;
std::optional<std::string> capture_local_cli(const fs::path& cli,std::span<const std::wstring> arguments,
    const fs::path& output,size_t limit,std::stop_token stop,DWORD timeout = 10000);
PreviewImages read_preview_images(const fs::path& database,Id id,std::stop_token stop,
                                  std::string& previewSource,Id& revision,const PreviewAttachmentsReady& attachmentsReady = {});
bool insert_body_image(HWND body,const PreviewImage& image,int width,UINT dpi,unsigned displayWidth = 0,unsigned displayHeight = 0);
inline constexpr wchar_t bodyImageMarker = L'\ue000';
}
