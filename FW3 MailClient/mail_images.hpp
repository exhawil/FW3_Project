#pragma once

#include "mail.hpp"
#include "html_preview.hpp"
#include <windows.h>
#include <memory>
#include <functional>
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
    std::optional<MailAddresses> addresses;
    std::vector<PreviewImage> items;
    std::vector<MailAttachment> attachments;
    std::string body;
    std::vector<PreviewImagePlacement> locations;
    std::vector<HtmlColorSpan> colors;
    std::wstring notice;
    HtmlMail html;
    bool deferredTextImages{};
};
using PreviewAttachmentsReady = std::function<void(const std::vector<MailAttachment>&)>;
PreviewImages read_preview_images(Store& store,Id id,std::stop_token stop,bool textView,
                                  std::string& previewSource,Id& revision,const PreviewAttachmentsReady& attachmentsReady = {});
bool insert_body_image(HWND body,const PreviewImage& image,int width,UINT dpi,unsigned displayWidth = 0,unsigned displayHeight = 0);
inline constexpr wchar_t bodyImageMarker = L'\ue000';
}
