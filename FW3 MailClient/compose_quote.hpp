#pragma once
#include "mail_document.hpp"
#include "mail.hpp"
#include "html_preview.hpp"
#include "external_images.hpp"
#include "Fw3MailDocument.hpp"
#include <algorithm>
#include <thread>

namespace mail {
// Keep the editable reply and original in separate documents. The original
// goes through the same script-disabled viewer as the reading pane.
class ComposeQuote final : public docedit::QuotePreview {
    static constexpr UINT prepared = WM_APP + 188;
    static constexpr UINT imageReady = WM_APP + 189;
    using Allowed = bool (*)(const Row*,external_images::Permission);
    Allowed allowed;
    std::string key;
    bool remote{};
    HWND parent{}, fallback{};
    RECT area{};
    HtmlMail content, pending;
    HtmlPreview viewer;
    std::jthread worker;
    unsigned generation{};
    bool expanded{}, ready{};

    HtmlMail prepare(std::string_view html,const fs::path& file,const std::wstring& id,
                            std::stop_token stop) {
        Message message;
        std::vector<HtmlImageReference> refs;
        const auto path = file.empty() ? default_store_path() : file;
        const auto number = std::stoll(id);
        std::optional<Row> source;
        const auto contains = [&](std::string_view term) {
            return std::ranges::search(html,term,[](char ch,char expected) {
                return (ch >= 'A' && ch <= 'Z' ? ch+'a'-'A' : ch) == expected;
            }).begin() != html.end();
        };
        if (html.find("//") != html.npos || contains("<img") || contains("cid:") || contains("url(")) {
            try {
                Store store(path,true,500,Store::CacheUse::metadata,Store::OpenMode::readOnly);
                message = parse_preview_assets(store.raw(number));
                source = store.row(number);
            } catch (const std::exception&) {
                // The original HTML can still be displayed without its local parts.
            }
        }
        if (stop.stop_requested()) return {};
        // Only the exact original may inherit its remote-image permission.
        // Do not transfer it to a modified reply or another draft.
        bool original = false;
        if (source && !message.html.empty() && message.html.size() <= 2*1024*1024) {
            auto expected = quoted_message_html(message,message.html);
            if (expected.starts_with("<html><body>") ||
                expected.starts_with("<!doctype html><html><body><!--FW3 Document Edit-->"))
                expected.insert(fw3::maildoc::html_body_start(expected),"<!--FW3 original message-->");
            original = html == expected;
        }
        if (original) html = message.html;
        const auto reference = [&](std::string_view src) {
            refs.push_back({static_cast<size_t>(src.data()-html.data()),src.size(),image_part_index(message,src)});
        };
        html_image_text(html,[&](std::string_view src,unsigned,unsigned,std::string&) {
            reference(src);
        },nullptr,reference);
        auto result = prepare_html_mail(message,html,std::move(refs));
        if (original) {
            if (result.externalImages) {
                key = external_images::message_key(path.native(),number,source->account,source->remoteId,result.permissionDigest);
                remote = allowed(&*source,external_images::permission(key));
            }
            result.body = quoted_message_html(message,std::move(result.body));
        }
        return result;
    }
public:
    explicit ComposeQuote(Allowed check) : allowed(check) {}
    void load(HWND owner,HWND text,const fs::path& file,std::wstring_view id,const std::string& html) override {
        close();
        parent = owner;
        fallback = text;
        worker = std::jthread([this,owner,file,id=std::wstring(id),html,token=generation](std::stop_token stop) {
            try {
                pending = prepare(html,file,id,stop);
                if (!stop.stop_requested()) PostMessageW(owner,prepared,token,0);
            } catch (const std::exception&) {}
        });
    }
    bool rendered() const override { return ready; }
    void layout(const RECT& bounds,bool shown) override {
        area = bounds;
        expanded = shown;
        if (ready && expanded && IsWindowVisible(fallback)) ShowWindow(fallback,SW_HIDE);
        viewer.layout(area,expanded && ready);
    }
    bool handle(UINT message,WPARAM wp,const fw3::ui::Context& theme) override {
        if (message == prepared) {
            if (wp != generation || !worker.joinable()) return true;
            worker.join();
            if (pending.body.empty()) return true;
            content = std::move(pending);
            viewer.show(parent,fallback,content,false,remote,key,[this](bool ok) {
                ready = ok;
                if (!ok && expanded) ShowWindow(fallback,SW_SHOWNA);
                layout(area,expanded);
            },0,imageReady);
            viewer.layout(area,expanded && ready);
        } else if (message == imageReady) viewer.finish_image_requests();
        else if (message == htmlFrameReady) viewer.present(wp);
        else if (message == htmlCopyMenuRequested) viewer.show_copy_menu(theme);
        else if (message == htmlCopySelection) viewer.copy_selection(wp);
        else return false;
        return true;
    }
    void close() override {
        ++generation;
        if (worker.joinable()) { worker.request_stop(); worker.join(); }
        viewer.close();
        ready = false;
        remote = false;
        key.clear();
        content = {};
        pending = {};
    }
};
}
