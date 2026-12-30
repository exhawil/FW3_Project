#include "mail.hpp"
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace {
std::string message(std::string_view data) {
    std::string raw = "Content-Type: multipart/related; boundary=unit-test\r\n\r\n"
        "ignored --unit-test\r\n\t--unit-test \r\nContent-Type: text/html\r\n\r\n<img src='cid:picture'>\n"
        "--unit-test\nContent-Type: image/png\nContent-ID: <picture>\nContent-Transfer-Encoding: base64\n\n";
    raw.append(data).append("\r\n--unit-test--\r\nignored");
    return raw;
}

void verify(std::string_view raw,std::string_view expected) {
    const auto mail = mail::parse_preview_assets(raw);
    if (mail.html != "<img src='cid:picture'>" || mail.attachments.size()!=1 ||
        mail.attachments.front().data != expected) throw std::runtime_error("MIME preview mismatch");
}
}

int main() {
    mail::Message draft;
    draft.body = "Dear Mr. Hau,\vStock report.\v - \r\nNext line";
    draft.html = "<p>Dear Mr. Hau,<br>Stock report.<br> - </p>";
    const auto sent = mail::parse_preview_assets(mail::compose(draft,false));
    if (sent.body != "Dear Mr. Hau,\r\nStock report.\r\n - \r\nNext line" || sent.html != draft.html)
        throw std::runtime_error("Manual line break mismatch");
    draft.from = "Test <test@example.invalid>";
    draft.subject = "Stock <test> & details";
    draft.html = "<html><body><!--FW3 Document Edit-->First\v\vSecond<table><tr><td>QT-55</td></tr></table>"
                 "<img src=\"cid:photo\"></body></html>";
    const auto quote = mail::quoted_message_html(draft,draft.html);
    for (auto part : {"First<br><br>Second","<b>From: </b>Test &lt;test@example.invalid&gt;",
                      "Stock &lt;test&gt; &amp; details","<td>QT-55</td>","cid:photo"})
        if (quote.find(part)==quote.npos) throw std::runtime_error("Original HTML quote mismatch");
    std::string source(1555200,'\0');
    for (size_t i=0; i<source.size(); ++i) source[i]=static_cast<char>(i*73 + i/256);
    for (size_t n : {1,2,3,56,57,58,4095,4096,4097,65536,65537,65538,1555200}) {
        const auto data = std::string_view(source).substr(0,n);
        const auto encoded = mail::base64(data);
        verify(message(encoded),data);
        std::string wrapped;
        for (size_t i=0; i<encoded.size(); i+=76)
            wrapped.append(encoded,i,76).append("\r\n");
        const auto raw = message(wrapped);
        verify(raw,data);
        if (n==source.size()) {
            const auto start = std::chrono::steady_clock::now();
            for (int i=0; i<20; ++i) verify(raw,data);
            const auto elapsed = std::chrono::steady_clock::now()-start;
            std::printf("1555200 bytes, 20 previews, mean %.3f ms\n",std::chrono::duration<double,std::milli>(elapsed).count()/20);
        }
    }
    for (const auto tail : {"a","A!==","AB==","AAA=","A A A A","\nAA\tAA","AA==AAAA","--unit-test-x"}) {
        const auto encoded = std::string(8192,'A') + tail;
        auto expected = encoded;
        try { expected = mail::unbase64(encoded); } catch (const std::runtime_error&) {}
        verify(message(encoded),expected);
    }
}
