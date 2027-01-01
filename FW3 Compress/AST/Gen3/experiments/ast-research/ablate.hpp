#pragma once
// Untimed, one-shot counterfactuals for the 4 MiB development frames.
// Share the record between the driver and the private parser.
namespace ablate {
struct Record {
    unsigned test=~0u,blocks=0,commands=0,removed=0,matched=0,omitted=0,changed=0;
    // Zstd can split a 128 KiB block early.
    unsigned byBlock[1024]{};
};
inline thread_local Record data;
constexpr unsigned cases=15;
}
