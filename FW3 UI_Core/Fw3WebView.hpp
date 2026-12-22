#pragma once

// Include only in applications that already host WebView2.
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

namespace fw3::ui {
inline HRESULT create_webview_environment(
    PCWSTR profile, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* ready) noexcept {
    auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (!options) return E_OUTOFMEMORY;
    const auto hr = options->put_ScrollBarStyle(COREWEBVIEW2_SCROLLBAR_STYLE_FLUENT_OVERLAY);
    if (FAILED(hr)) return hr;
    return CreateCoreWebView2EnvironmentWithOptions(nullptr,profile,options.Get(),ready);
}
} // namespace fw3::ui
