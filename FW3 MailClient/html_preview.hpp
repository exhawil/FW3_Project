#pragma once

#include <windows.h>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::ui { class Context; }

namespace mail {
struct Message;
struct HtmlImage { std::string type, bytes; };
struct HtmlImageReference { size_t offset, length, part; };
struct HtmlMail {
    std::string body;
    std::string organizedBody;
    std::vector<HtmlImage> images;
    bool externalImages{};
};

HtmlMail prepare_html_mail(const Message& message,std::string_view html,
                           std::vector<HtmlImageReference> references);
std::string organized_html_mail(std::string_view html);

enum class PreviewShortcut { search, nextPane, previousPane, findNext, findPrevious, closeFind };
inline constexpr UINT htmlCopyMenuRequested = WM_APP + 184;

class HtmlPreview {
public:
    HtmlPreview() = default;
    ~HtmlPreview();
    HtmlPreview(const HtmlPreview&) = delete;
    HtmlPreview& operator=(const HtmlPreview&) = delete;

    void show(HWND parent,const HtmlMail& mail,bool organized,bool externalImages,std::string_view messageKey,
              std::function<void(bool)> ready,UINT shortcutMessage,UINT imageReadyMessage);
    void finish_image_requests();
    void show_copy_menu(const fw3::ui::Context& ui);
    void layout(RECT bounds,bool visible);
    bool focus();
    bool find(std::wstring_view text,bool previous,std::function<void(int)> completed);
    void stop_find();
    void clear();
    void close();

private:
    struct State;
    std::shared_ptr<State> state_;
};
}
