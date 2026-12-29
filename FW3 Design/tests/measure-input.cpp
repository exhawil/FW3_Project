#include "../design.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <numeric>
#include <winrt/base.h>
using namespace fw3::design;
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv) {
    if (argc!=2) return 1;
    winrt::init_apartment();
    Document d;
    if (!load(argv[1],d) || d.shapes.empty()) return 1;
    const auto start=Clock::now();
    int ignored=0;
    EdgeTargets edges(d.shapes,std::span{&ignored,1});
    SpatialIndex index;
    index.near_layers(d.shapes,{0,0},10);
    const double setup=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    std::vector<double> times;
    double digest=0;
    for (int i=0;i<2000;++i) {
        const Point p{double(i*37%2400),double(i*19%1800)};
        const auto t=Clock::now();
        auto e=edges.match(d.shapes.front(),p,10);
        auto v=snap_to_anchor(d.shapes,ignored,p,DragAxis::free,10,{},nullptr,&index);
        times.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
        if (v!=snap_to_anchor(d.shapes,ignored,p,DragAxis::free,10)) return 2;
        if (e) digest+=e->offset.x*3+e->offset.y;
        if (v) digest+=v->x+v->y*5;
    }
    std::sort(times.begin(),times.end());
    std::cout<<"setup_ms="<<setup<<" p50_us="<<times[1000]<<" p95_us="<<times[1900]
             <<" p99_us="<<times[1980]<<" checksum="<<static_cast<long long>(digest)<<'\n';
}
