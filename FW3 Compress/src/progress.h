#pragma once
#include <windows.h>
struct SharedProgress { volatile LONG64 done; volatile LONG64 total; volatile LONG cancelled; wchar_t error[2048]; };
