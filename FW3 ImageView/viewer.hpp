#pragma once
#include "arguments.hpp"

namespace imageview {
struct ImmichStartup {
    std::wstring photo;
    std::wstring loginUrl;
};
int run_viewer(HINSTANCE instance, int show, Target target, ImmichStartup immich = {}, bool follow = false);
}
