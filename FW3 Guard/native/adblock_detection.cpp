#include "adblock_detection.hpp"
#include "host_name.hpp"


namespace fw3::guard {

bool known_adblock_detector(std::string_view target) {
    const auto path = target.substr(0, target.find('?'));
    const auto slash = path.rfind('/');
    if (slash == path.npos) return false;
    const auto name = ascii_lower(path.substr(slash + 1));
    std::string_view stem(name);
    if (!stem.ends_with(".js")) return false;
    stem.remove_suffix(3);
    if (stem.ends_with(".min")) stem.remove_suffix(4);
    for (std::string_view base : {"fuckadblock","blockadblock","fuck-ad-block","block-ad-block","fuck-adblock","block-adblock"}) {
        if (stem == base) return true;
        if (!stem.starts_with(base)) continue;
        auto version = stem.substr(base.size());
        if (!version.starts_with('-') && !version.starts_with('.')) continue;
        version.remove_prefix(1);
        if (version.starts_with('v')) version.remove_prefix(1);
        if (version.empty() || version.size()>12 || version.front()=='.' || version.back()=='.') continue;
        if (version.find_first_not_of("0123456789.")==version.npos && version.find("..")==version.npos) return true;
    }
    return false;
}

std::string_view adblock_detector_response() {
    return R"JS((function (world) {
  "use strict";
  class Detector {
    constructor(options) {
      this.options = Object.assign({checkOnLoad: true, resetOnEnd: true}, options);
      this.callbacks = [];
      this.pending = false;
      if (this.options.checkOnLoad && world.document.readyState === "loading") {
        world.addEventListener("load", () => this.check(), {once: true});
      }
    }
    setOption(option, value) {
      if (typeof option === "string") this.options[option] = value;
      else if (option && typeof option === "object") Object.assign(this.options, option);
      return this;
    }
    on(detected, callback) {
      if (!detected && typeof callback === "function") {
        this.callbacks.push(callback);
        if (this.options.checkOnLoad && world.document.readyState !== "loading") this.check();
      }
      return this;
    }
    setOptions(options) { return this.setOption(options); }
    onDetected(callback) { return this.on(true, callback); }
    onNotDetected(callback) { return this.on(false, callback); }
    clearEvent() { this.callbacks.length = 0; return this; }
    emitEvent() {
      const list = this.callbacks.slice();
      if (this.options.resetOnEnd) this.clearEvent();
      for (const callback of list) callback();
      return this;
    }
    check() {
      if (this.pending) return false;
      this.pending = true;
      world.setTimeout(() => {
        this.pending = false;
        this.emitEvent();
      }, 0);
      return true;
    }
  }
  for (const [name, instance] of [["FuckAdBlock", "fuckAdBlock"], ["BlockAdBlock", "blockAdBlock"]]) {
    if (typeof world[name] === "undefined") world[name] = Detector;
    if (typeof world[instance] === "undefined") world[instance] = new Detector();
  }
})(globalThis);
)JS";
}

} // namespace fw3::guard
