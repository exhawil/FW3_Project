#pragma once
#include <cstddef>

namespace fw3::ast::io {
// One preferred lane per fast physical core. The remaining workers are
// unrestricted so they can use siblings and lower-power cores as well.
class Placement {
#ifdef _WIN32
    unsigned long ids[64];
    unsigned count=0,preferred=0;
#endif
public:
#ifdef _WIN32
    explicit Placement(bool codec) noexcept;
#else
    explicit Placement(bool) noexcept {}
#endif
    class Scope {
#ifdef _WIN32
        bool changed=false;
#endif
    public:
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
#ifdef _WIN32
        Scope(const Placement&,std::size_t slot) noexcept;
        ~Scope();
#else
        Scope(const Placement&,std::size_t) noexcept {}
#endif
    };
};
}
