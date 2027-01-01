#pragma once
#include <stdint.h>
typedef struct {
    uint32_t raw,packed,kind,suspect,prev,sample,peak,maxsym,valid,tree,oldest,newest,encoded;
    uint64_t start,hist,build,emit,stop;
} Price;
#ifdef HPRICE_TRACE
#include <intrin.h>
extern __declspec(thread) Price currentPrice;
#define HP(x) do{x;}while(0)
#else
#define HP(x) do{}while(0)
#endif
#ifdef HPRICE_FIXED
#define setting HPRICE_FIXED
#else
extern __declspec(thread) unsigned priceMode;
#define setting priceMode
#endif
