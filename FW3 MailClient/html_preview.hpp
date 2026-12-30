#pragma once

#include <windows.h>
#include <atomic>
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
// Only the first viewport of a locally displayed message. Never persisted.
struct HtmlSurface {
    int width{},height{};
    UINT dpi{};
    std::atomic_bool decoded{};
    std::vector<BYTE> pixels;
    bool paint(HWND target) const;
};
struct HtmlMail {
    std::string body;
    std::string organizedBody;
    std::vector<HtmlImage> images;
    // Absolute path for this document's CID resources, never shared across messages.
    std::string imageRoot;
    // Hash of the stable HTML used for the per-message image policy.
    std::string permissionDigest;
    std::shared_ptr<const HtmlSurface> surface;
    bool externalImages{};
    bool isolatedNavigation{};
};

HtmlMail prepare_html_mail(Message& message,std::string_view html,
                           std::vector<HtmlImageReference> references);
std::string organized_html_mail(std::string_view html);

enum class PreviewShortcut { search, nextPane, previousPane, findNext, findPrevious, closeFind };
inline constexpr UINT htmlCopyMenuRequested = WM_APP + 184;
inline constexpr UINT htmlCopySelection = WM_APP + 190;
inline constexpr UINT htmlFrameReady = WM_APP + 186;

class HtmlPreview {
public:
    HtmlPreview() = default;
    ~HtmlPreview();
    HtmlPreview(const HtmlPreview&) = delete;
    HtmlPreview& operator=(const HtmlPreview&) = delete;

    void initialize_viewer(HWND parent,HWND cover);
    void show(HWND parent,HWND cover,const HtmlMail& mail,bool organized,bool externalImages,std::string_view messageKey,
              std::function<void(bool)> ready,UINT shortcutMessage,UINT imageReadyMessage);
    void finish_image_requests();
    void capture(HtmlMail& message);
    void present(WPARAM token);
    void show_copy_menu(const fw3::ui::Context& ui);
    void copy_selection(WPARAM generation);
    void layout(RECT bounds,bool visible);
    bool focus();
    bool find(std::wstring_view text,bool previous,std::function<void(int)> completed);
    void stop_find();
    void clear(bool switching = false);
    bool replacing_in_place() const;
    bool awaiting_presentation() const;
    void close();

private:
    struct State;
    std::shared_ptr<State> state_;
};
}
