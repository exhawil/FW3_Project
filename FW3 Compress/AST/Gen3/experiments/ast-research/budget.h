#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct {
    uint32_t literal,match,distance;
    uint8_t extra[3],state[3];
} BudgetCommand;
typedef struct {
    uint32_t count,header,initial[3],tail;
} BudgetBlock;
#ifdef __cplusplus
extern "C" {
#define BUDGET_API __declspec(dllimport)
#else
#define BUDGET_API __declspec(dllexport)
#endif
BUDGET_API void* beginBudget(const void* src,size_t n,size_t* h,size_t* checksum);
BUDGET_API void endBudget(void* state);
BUDGET_API size_t budgetRaw(void* dst,size_t cap,const void* src,size_t n);
BUDGET_API size_t budgetCode(void* dst,size_t cap,const void* src,size_t n);
BUDGET_API size_t budgetOpen(void* dst,size_t cap,const void* src,size_t n);
BUDGET_API int readBudget(void* state,const void* src,size_t n,BudgetBlock*,BudgetCommand*,size_t);
#ifdef __cplusplus
}
#endif
