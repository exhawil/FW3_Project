#pragma once
namespace sparse_kernel {
size_t pack(Input,Output,std::vector<uint32_t>&,unsigned,bool);
void restore(Input,Output);
}
