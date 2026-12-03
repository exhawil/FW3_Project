#pragma once

#include "Fw3Ui.hpp"
#include "Fw3MailContacts.hpp"
#include "mail_images.hpp"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace mail {
inline constexpr std::wstring_view quoteLinkPrefix = L"fw3-quote:";

class PreviewDocument {
public:
    void load(std::string_view text,std::span<const PreviewImagePlacement> positions = {},
              std::span<const HtmlColorSpan> colors = {});
    [[nodiscard]] std::string rtf(HDC dc,int width,const fw3::ui::Context& paper,const PreviewImages& images) const;
    [[nodiscard]] bool needs_width() const noexcept { return hasDivider_ || !headers_.empty(); }
    [[nodiscard]] std::span<const PreviewImagePlacement> image_order() const noexcept { return images_; }
    [[nodiscard]] std::vector<fw3::contacts::Contact> address_contacts() const;
    bool toggle(size_t action);

private:
    struct Quote {
        std::array<std::wstring,5> fields;
        std::array<bool,5> expanded{};
    };
    struct TextBlock { std::wstring text; size_t offset; };
    using Block = std::variant<TextBlock,size_t,std::monostate>;
    std::vector<Block> blocks_;
    std::vector<Quote> headers_;
    std::vector<PreviewImagePlacement> images_;
    std::vector<HtmlColorSpan> colors_;
    bool hasDivider_{};
};
}
