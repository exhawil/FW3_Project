#pragma once
#include "docedit.hpp"

namespace docedit {
int run_mail_document(HINSTANCE instance, std::span<wchar_t*> arguments, int show);
void new_mail_document();
}
