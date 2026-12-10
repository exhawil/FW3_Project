#pragma once

#include "remote_login.hpp"

namespace fw3::transfer {

int run_linux_ssh_enrollment(std::wstring_view address, std::string_view advertisedKey);

}
