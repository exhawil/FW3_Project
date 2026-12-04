#pragma once
#include <windows.h>
enum class OperationPhase : LONG { preparing, processing, finalizing, complete };
struct SharedProgress {
    volatile LONG64 done;
    volatile LONG64 total;
    volatile LONG cancelled;
    volatile LONG phase;
    wchar_t error[2048];
};
