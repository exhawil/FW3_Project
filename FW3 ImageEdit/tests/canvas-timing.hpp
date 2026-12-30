#pragma once
#include <windows.h>
#include <cstdio>

// Only linked into imageedit-timing-test. Record the interval on both sides
// of the canvas handler. No file writes during pointer moves or paints.
class CanvasTiming {
    struct Event { UINT message; LONG position; LONGLONG start,end; };
    static inline Event events[4096];
    static inline unsigned count;
    static inline bool recording;
    Event* entry=nullptr;
    static LONGLONG now() {
        LARGE_INTEGER value;
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    }
public:
    CanvasTiming(UINT msg,WPARAM wp,LPARAM lp) {
        if(msg==WM_LBUTTONDOWN) {
            recording=true;
            count=0;
        } else if(recording&&msg==WM_LBUTTONUP) {
            recording=false;
            wchar_t path[MAX_PATH];
            const auto n=GetEnvironmentVariableW(L"FW3_TEST_TIMELINE",path,MAX_PATH);
            FILE* file=nullptr;
            if(n&&n<MAX_PATH&&!_wfopen_s(&file,path,L"wb")) {
                for(unsigned i=0;i<count;++i) {
                    const auto& e=events[i];
                    std::fprintf(file,"%u,%ld,%lld,%lld\n",e.message,e.position,e.start,e.end);
                }
                std::fclose(file);
            }
        } else if(recording&&count<4096&&(msg==WM_PAINT||(msg==WM_MOUSEMOVE&&(wp&MK_LBUTTON)))) {
            entry=&events[count++];
            *entry={msg,LONG(lp),now(),0};
        }
    }
    ~CanvasTiming() {if(entry) entry->end=now();}
};
