#pragma once

#include <stop_token>

namespace fw3::transfer::remote {

// The dialog may outlive the connection that raised it. Give it a copy of
// this attempt's cancellation source, never the viewer worker's source.
class ViewerRoute {
    struct Cancel {
        std::stop_source source;
        void operator()() noexcept { source.request_stop(); }
    };
    std::stop_source source_;
    std::stop_token token_;
    std::stop_callback<Cancel> parent_;
public:
    ViewerRoute(std::stop_token owner, bool canSwitch)
        : source_(canSwitch ? std::stop_source{} : std::stop_source{std::nostopstate}),
          token_(canSwitch ? source_.get_token() : owner),
          parent_(canSwitch ? owner : std::stop_token{}, Cancel{source_}) {}

    std::stop_token token() const noexcept { return token_; }
    std::stop_source switch_request() const noexcept { return source_; }
    // Check the viewer stop token first. Closing the window always wins.
    bool cancelled() const noexcept { return source_.stop_requested(); }
};

} // namespace fw3::transfer::remote
