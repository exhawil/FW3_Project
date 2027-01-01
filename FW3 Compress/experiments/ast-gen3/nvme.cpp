// Standalone Windows lab. Only touches exclusive delete-on-close scratch files.
#include <windows.h>
#include <bcrypt.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>
#pragma comment(lib,"bcrypt.lib")
namespace {
constexpr DWORD MiB=1<<20, extent=1024, depth=32, maxBlock=4*MiB;
using Clock=std::chrono::steady_clock;
void check(bool ok,const char* what){
    if(!ok){
        std::fprintf(stderr,"%s error=%lu\n",what,GetLastError());
        // Keep outstanding buffers alive until process teardown cancels I/O.
        ExitProcess(1);
    }
}
struct Scratch {
    HANDLE h=INVALID_HANDLE_VALUE;
    char drive;
    std::string dir;
    Scratch(char d,char id,HANDLE port):drive(d){
        std::string root=std::string(1,d)+":\\";
        ULARGE_INTEGER free{};
        check(GetDriveTypeA(root.c_str())==DRIVE_FIXED &&
              GetDiskFreeSpaceExA(root.c_str(),&free,nullptr,nullptr) &&
              free.QuadPart>16ull*1024*MiB,"space");
        dir=root+"FW3-AST-IO-"+std::to_string(GetCurrentProcessId())+"-"+id;
        check(CreateDirectoryA(dir.c_str(),nullptr),"create scratch directory");
        auto path=dir+"\\block.tmp";
        h=CreateFileA(path.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_NO_BUFFERING|FILE_FLAG_OVERLAPPED|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
        check(h!=INVALID_HANDLE_VALUE,"scratch");
        FILE_ATTRIBUTE_TAG_INFO attr{};
        check(GetFileInformationByHandleEx(h,FileAttributeTagInfo,&attr,sizeof(attr)) &&
              !(attr.FileAttributes&(FILE_ATTRIBUTE_COMPRESSED|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_SPARSE_FILE|FILE_ATTRIBUTE_REPARSE_POINT)),"attributes");
        check(CreateIoCompletionPort(h,port,0,0)==port,"attach");
    }
    ~Scratch(){CloseHandle(h);check(RemoveDirectoryA(dir.c_str()),"remove scratch directory");}
    Scratch(const Scratch&)=delete;
};
struct Lab {
    HANDLE port=CreateIoCompletionPort(INVALID_HANDLE_VALUE,nullptr,0,1);
    BYTE* data=static_cast<BYTE*>(VirtualAlloc(nullptr,2*depth*maxBlock,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    struct Slot { OVERLAPPED op; BYTE* buffer; };
    Slot slots[depth]{};
    Lab(){
        check(port && data,"allocate");
        check(BCryptGenRandom(nullptr,data,2*depth*maxBlock,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,"random");
    }
    ~Lab(){VirtualFree(data,0,MEM_RELEASE);CloseHandle(port);}
    void run(const Scratch& in,const Scratch& out,unsigned readRatio,unsigned writeRatio,
             DWORD block,DWORD q,int trial,bool verify=false){
        // One sequential address stream per file. For a mixed run issue
        // requests in the given proportions, sharing one outstanding limit.
        unsigned cycle=readRatio+writeRatio;
        unsigned count=extent*MiB/block/std::max(readRatio,writeRatio)*cycle;
        unsigned r=0,w=0,issued=0;
        auto issue=[&](Slot& s){
            bool writing=(issued++%cycle)>=readRatio;
            auto index=writing?w++:r++;
            s.op={};
            s.op.Offset=index*block;
            auto id=unsigned(&s-slots);
            s.buffer=data+id*maxBlock;
            BOOL ok;
            if(writing){
                s.buffer=data+depth*maxBlock+(index%depth)*maxBlock;
                ok=WriteFile(out.h,s.buffer,block,nullptr,&s.op);
            }else ok=ReadFile(in.h,s.buffer,block,nullptr,&s.op);
            check(ok || GetLastError()==ERROR_IO_PENDING,"issue");
        };
        auto start=Clock::now();
        for(DWORD i=0;i<q;++i)issue(slots[i]);
        for(unsigned done=0;done<count;++done){
            OVERLAPPED* p=nullptr;DWORD bytes=0;ULONG_PTR key=0;
            check(GetQueuedCompletionStatus(port,&bytes,&key,&p,30000) && p && bytes==block,"complete");
            auto& slot=*reinterpret_cast<Slot*>(p);
            if(verify)check(!std::memcmp(slot.buffer,data+(depth+p->Offset/block%depth)*maxBlock,block),"verify");
            if(issued<count)issue(slot);
        }
        auto drained=Clock::now();
        if(w)check(FlushFileBuffers(out.h),"flush");
        auto end=Clock::now();
        if(trial>0){
            auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
            auto elapsed=ms(end-start);
            printf("%c,%c,%u,%u,%g,%lu,%d,%g,%g,%.4f,%.4f,%.3f,%.3f,%.3f\n",
                r?in.drive:'-',w?out.drive:'-',readRatio,writeRatio,double(block)/MiB,q,trial,double(r*block)/MiB,double(w*block)/MiB,
                elapsed,ms(end-drained),r*block/elapsed/1000,w*block/elapsed/1000,(r+w)*block/elapsed/1000);
            fflush(stdout);
        }
    }
    void prepare(const Scratch& f){
        run(f,f,0,1,MiB,8,0);
        run(f,f,1,0,MiB,8,0,true);
        fprintf(stderr,"%c prepared and verified 1 GiB\n",f.drive);
    }
    void sweep(char drive){
        Scratch a(drive,'A',port);
        prepare(a);
        for(int t=1;t<=3;++t){
            for(auto block:{MiB/8,MiB/4,MiB/2})
                for(auto q:{8u,32u})run(a,a,1,0,block,q,t);
            run(a,a,0,1,MiB/8,32,t);
        }
    }
    void one(char drive){
        Scratch a(drive,'A',port),b(drive,'B',port);
        prepare(a);prepare(b);
        for(int t=1;t<=3;++t){
            for(auto block:{MiB,4*MiB})for(auto q:{1u,8u,32u}){
                if(block>MiB && q==32)continue;
                run(a,b,1,0,block,q,t);
                run(a,b,0,1,block,q,t);
            }
            mixed(a,b,t);
        }
    }
    void mixed(const Scratch& a,const Scratch& b,int t,DWORD block=MiB){
        run(a,b,3,1,block,8,t);
        run(a,b,1,3,block,8,t);
        run(a,b,1,1,block,8,t);
    }
    void compare(char from,char to){
        Scratch a(from,'A',port),b(from,'B',port),c(to,'A',port),d(to,'B',port);
        prepare(a);prepare(b);prepare(c);prepare(d);
        for(int t=1;t<=3;++t){
            mixed(a,b,t,MiB/4);mixed(c,d,t,MiB/4);mixed(a,d,t,MiB/4);
        }
    }
    void pair(char from,char to){
        Scratch a(from,'A',port),b(to,'B',port);
        prepare(a);prepare(b);
        for(int t=1;t<=3;++t){mixed(a,b,t);mixed(b,a,t);}
    }
};
}
int main(int argc,char** argv){
    if((argc!=2 && argc!=3) || std::strlen(argv[1])<1 || std::strlen(argv[1])>2)return 2;
    if(argc==3 && std::strcmp(argv[2],argv[1][1]?"compare":"sweep"))return 2;
    for(char c:std::string(argv[1]))if(c<'A'||c>'Z')return 2;
    Lab lab;
    puts("read,write,rr,wr,MiB,qd,trial,readMiB,writeMiB,ms,flush_ms,readMBps,writeMBps,totalMBps");
    if(argc==3 && argv[1][1])lab.compare(argv[1][0],argv[1][1]);
    else if(argc==3)lab.sweep(argv[1][0]);
    else if(argv[1][1])lab.pair(argv[1][0],argv[1][1]);
    else lab.one(argv[1][0]);
    return 0;
}
