// Loopback transport probe using the production segment size. No global adapter changes.
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>
#include "../remote_video_datagram.hpp"
#include "loopback.hpp"
using namespace fw3::transfer::remote::video_datagram;
using Clock=std::chrono::steady_clock;
void probe(bool coalesce){
    const auto tx=socket(AF_INET,SOCK_DGRAM,0),rx=socket(AF_INET,SOCK_DGRAM,0);
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    auto dest=reinterpret_cast<sockaddr*>(&local);
    int len=sizeof(local);
    DWORD segment=datagramSize,cap=segment*recoveryGroupSize,wait=1000;
    GUID id=WSAID_WSARECVMSG;
    LPFN_WSARECVMSG read{};
    DWORD used{};
    check(!WSAIoctl(rx,SIO_GET_EXTENSION_FUNCTION_POINTER,&id,sizeof(id),&read,sizeof(read),&used,nullptr,nullptr));
    check(!setsockopt(tx,IPPROTO_UDP,UDP_SEND_MSG_SIZE,(char*)&segment,sizeof segment));
    check(!setsockopt(rx,SOL_SOCKET,SO_RCVTIMEO,(char*)&wait,sizeof wait));
    if(coalesce) check(!setsockopt(rx,IPPROTO_UDP,UDP_RECV_MAX_COALESCED_SIZE,(char*)&cap,sizeof cap));
    check(!bind(rx,dest,len) && !getsockname(rx,dest,&len) && !connect(tx,dest,len));
    std::array<char,datagramSize*recoveryGroupSize> in{},out{};
    for(size_t i=0;i<out.size();++i)out[i]=char(i*19+7);
    unsigned calls{},groups{},packets{};
    std::vector<double> times;
    for(unsigned i=0;i<2020;++i){
        const DWORD total=cap-(i%2?407:0);
        const auto start=Clock::now();
        check(send(tx,out.data(),total,0)==int(total));
        for(DWORD pos=0;pos<total;){
            DWORD n{},stride{};
            if(coalesce){
                WSABUF buffer{cap,in.data()};
                alignas(WSACMSGHDR) char meta[WSA_CMSG_SPACE(sizeof(DWORD))]{};
                WSAMSG msg{};
                msg.lpBuffers=&buffer;
                msg.dwBufferCount=1;
                msg.Control={sizeof(meta),meta};
                check(!read(rx,&msg,&n,nullptr,nullptr) && !(msg.dwFlags&(MSG_TRUNC|MSG_CTRUNC)));
                for(auto c=WSA_CMSG_FIRSTHDR(&msg);c;c=WSA_CMSG_NXTHDR(&msg,c)){
                    if(c->cmsg_level==IPPROTO_UDP && c->cmsg_type==UDP_COALESCED_INFO){
                        check(c->cmsg_len>=WSA_CMSG_LEN(sizeof(DWORD)));
                        memcpy(&stride,WSA_CMSG_DATA(c),sizeof stride);
                    }
                }
            }else{
                const auto count=recv(rx,in.data(),segment,0);
                check(count>0);
                n=count;
            }
            check(n && n<=total-pos && !memcmp(in.data(),out.data()+pos,n));
            check(n<=segment || stride==segment);
            check(n%segment==0 || pos+n==total);
            packets+=(n+segment-1)/segment;
            groups+=n>segment;
            ++calls;
            pos+=n;
        }
        if(i>=20)times.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());
    }
    check(packets==2020*recoveryGroupSize);
    std::printf("packets=%u receive calls=%u merged reads=%u\n",packets,calls,groups);
    stats(coalesce?"URO":"recv",times);
    closesocket(tx);closesocket(rx);
}
int main(){
    WSADATA data{};
    check(!WSAStartup(MAKEWORD(2,2),&data));
    probe(false);probe(true);probe(true);probe(false);
    WSACleanup();
}
