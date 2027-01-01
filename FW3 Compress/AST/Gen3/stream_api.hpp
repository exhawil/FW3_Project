#pragma once
#include "archive.hpp"
#include "file.hpp"
namespace fw3::archive {
using View=std::span<const unsigned char>;
using Buffer=std::span<unsigned char>;
using U=std::uint64_t;
using Charge=std::function<void(U,U)>;
using Gather=std::function<void(Buffer)>;
using Scatter=std::function<void(View)>;
U encode(ast::io::File&,U start,U raw,unsigned workers,const Gather&,const Charge&);
void decode(ast::io::File&,U start,U end,U raw,unsigned workers,const Scatter&);
}
