#define NOMINMAX
#include <windows.h>
#include <libdeflate.h>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <array>
#include <atomic>
#include <thread>
#include <vector>
#include <barrier>
#include <chrono>
#include <cstdio>
using namespace std;
namespace fs=std::filesystem;
using B=unsigned char;
using clock0=chrono::steady_clock;
constexpr size_t frame=2<<20, cap=frame+65536;
struct Unit {
 vector<B> buf=vector<B>(cap);
 libdeflate_compressor* c=nullptr;

};
using Fn=size_t(*)(libdeflate_compressor*,const void*,size_t,size_t,int,void*,size_t);
using Stats=void(*)(unsigned long long*);
int main(int argc,char**argv){
 if(argc<2)return 1;
 vector<B> x(610000000),ref(cap*((x.size()+frame-1)/frame)),out(ref.size()),plain(frame);
 vector<size_t> sizes(ref.size()/cap),gold(sizes.size());
 auto dec=libdeflate_alloc_decompressor();
 for(auto panel:{"01-easy","02-medium","03-hard","04-random"}){
  vector<fs::path> paths;
  for(auto& f:fs::recursive_directory_iterator(fs::path("../AST948Bench1231/Baseline")/panel))
    if(f.is_regular_file())paths.push_back(f.path());
  sort(paths.begin(),paths.end());
  size_t p=0;
  for(auto& f:paths){size_t n=fs::file_size(f);if(n>x.size()-p||!ifstream(f,ios::binary).read((char*)x.data()+p,n))return 2;p+=n;}
  if(p!=x.size()||paths.size()!=1000)return 3;
  for(int k=1;k<argc;k++){
   auto dll=LoadLibraryA(argv[k]);if(!dll)return 4;
   auto enc=(Fn)GetProcAddress(dll,"fw3_deflate_chunk");
   auto stats=(Stats)GetProcAddress(dll,"readStats");
   auto alloc=(decltype(&libdeflate_alloc_compressor))GetProcAddress(dll,"libdeflate_alloc_compressor");
   auto release=(decltype(&libdeflate_free_compressor))GetProcAddress(dll,"libdeflate_free_compressor");
   if(!enc||!alloc||!release)return 5;
   for(int nt:{1,20}){
    if(stats&&nt>1)continue;
    vector<Unit> u(nt);for(auto& w:u)w.c=alloc(1);
    vector<thread> pool;
    atomic_size_t cursor{};
    barrier sync(nt+1);
    array<unsigned long long,5> cycles{};
    for(int i=0;i<nt;i++)pool.emplace_back([&,i]{
      if(!enc(u[i].c,x.data(),frame,0,1,u[i].buf.data(),cap))abort();
      if(stats)stats(cycles.data());
      sync.arrive_and_wait();sync.arrive_and_wait();
      for(size_t j;(j=cursor.fetch_add(1))<sizes.size();){
        size_t len=min(frame,x.size()-j*frame);
        sizes[j]=enc(u[i].c,x.data()+j*frame,len,0,1,out.data()+j*cap,cap);
      }
      sync.arrive_and_wait();if(stats)stats(cycles.data());
    });
    sync.arrive_and_wait();auto start=clock0::now();sync.arrive_and_wait();sync.arrive_and_wait();
    double ms=chrono::duration<double,milli>(clock0::now()-start).count();
    for(auto& th:pool)th.join();
    for(auto& w:u)release(w.c);
    size_t total=0,diff=0;
    for(size_t j=0;j<sizes.size();++j){
     size_t len=min(frame,x.size()-j*frame),n=sizes[j];
     if(!n||libdeflate_deflate_decompress(dec,out.data()+j*cap,n,plain.data(),len,nullptr)!=LIBDEFLATE_SUCCESS||memcmp(plain.data(),x.data()+j*frame,len))return 6;
     if(k==1&&nt==1){gold[j]=n;memcpy(ref.data()+j*cap,out.data()+j*cap,n);}
     if(n!=gold[j]||memcmp(ref.data()+j*cap,out.data()+j*cap,n))diff++;
     total+=n;
    }
    printf("%s,%s,%d,%.3f,%zu,%zu",panel,argv[k],nt,ms,total,diff);
    if(stats)for(auto v:cycles)printf(",%llu",v);
    puts("");fflush(stdout);
   }
   FreeLibrary(dll);
  }
 }
 libdeflate_free_decompressor(dec);
}