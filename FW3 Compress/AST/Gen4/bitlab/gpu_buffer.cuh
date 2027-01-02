#pragma once
#include <cuda_runtime.h>
#include <stdexcept>
#include <string>
#include "gpu_usage.hpp"
namespace g4 {
inline void *allocateDevice(size_t bytes) {
    void *p=nullptr;
    const auto e=cudaMalloc(&p,bytes);
    if(e!=cudaSuccess) throw std::runtime_error(std::string("CUDA memory ")+cudaGetErrorString(e));
    gpuUsage.add(bytes);
    return p;
}
inline void freeDevice(void *p,size_t bytes) noexcept {
    if(p && cudaFree(p)==cudaSuccess) gpuUsage.minus(bytes);
}
template<class T> class Device {
    T *data=nullptr;
    size_t size=0;
public:
    explicit Device(size_t count) {
        if(!count || count>SIZE_MAX/sizeof(T)) throw std::invalid_argument("GPU buffer length");
        size=count*sizeof(T);
        data=static_cast<T*>(allocateDevice(size));
    }
    Device(const Device&)=delete;
    Device& operator=(const Device&)=delete;
    ~Device() {freeDevice(data,size);}
    T *get() const {return data;}
};
}
