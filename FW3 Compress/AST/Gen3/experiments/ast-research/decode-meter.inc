
/* Diagnostic only. One thread. Counters are read and reset after each frame. */
static unsigned long long tally[18];
static seq_t decoded[1u<<16];
__declspec(dllimport) int __stdcall QueryPerformanceCounter(long long*);
static long long ticks(void){long long q; QueryPerformanceCounter(&q);return q;}
__declspec(dllexport) void takeMeter(unsigned long long* out){
    ZSTD_memcpy(out,tally,sizeof(tally));
    ZSTD_memset(tally,0,sizeof(tally));
}
