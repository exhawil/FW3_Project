#pragma once
#include <ws2tcpip.h>
#include <algorithm>
#include <cstdio>
#include <vector>
#include <source_location>
void check(bool ok,const std::source_location& location=std::source_location::current()){
    if(ok)return;
    const int error=WSAGetLastError();
    std::fflush(stdout);
    std::fprintf(stderr,"FAIL %s:%u WSA=%d\n",location.file_name(),location.line(),error);
    std::abort();
}
struct Pair {
    SOCKET client=socket(AF_INET,SOCK_STREAM,0),server{};
    Pair(){
        SOCKET listener=socket(AF_INET,SOCK_STREAM,0);
        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        auto* local=reinterpret_cast<sockaddr*>(&addr);
        int n=sizeof addr;
        check(!bind(listener,local,n) && !getsockname(listener,local,&n));
        check(!listen(listener,1));
        check(!connect(client,local,n));
        server=accept(listener,nullptr,nullptr);
        check(server!=INVALID_SOCKET);
        closesocket(listener);
        DWORD timeout=5000,one=1;
        for(auto s:{client,server}){
            setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(char*)&timeout,sizeof timeout);
            setsockopt(s,IPPROTO_TCP,TCP_NODELAY,(char*)&one,sizeof one);
        }
    }
    ~Pair(){closesocket(client);closesocket(server);}
};
void stats(const char* label,std::vector<double>& us){
    std::ranges::sort(us);
    std::printf("%s n=%zu p50=%.1f p95=%.1f p99=%.1f us\n",label,us.size(),us[us.size()/2],us[us.size()*95/100],us[us.size()*99/100]);
}
