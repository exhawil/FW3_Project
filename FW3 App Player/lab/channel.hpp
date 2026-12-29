#pragma once
#include <bcrypt.h>
#include <atomic>
#include <mutex>

// The device connects to the host-only emulator alias. The setup pipe carries
// a single-use challenge, never subsequent user input. No LAN listener.
struct LabChannel {
    static constexpr DWORD protocol=0x46573331;
    struct State {
        std::mutex lock;
        SOCKET client=INVALID_SOCKET;
        std::atomic_bool done=false;
        ~State(){if(client!=INVALID_SOCKET)closesocket(client);}
    };
    std::shared_ptr<State> state;
    void close(){
        if(!state)return;
        state->done=true;
        {std::lock_guard guard(state->lock);
            if(state->client!=INVALID_SOCKET)shutdown(state->client,SD_BOTH);}
        state.reset();
    }
    bool write(std::string line){
        if(!state||line.empty()||line.size()>96)return false;
        line+='\n';
        std::lock_guard guard(state->lock);
        SOCKET s=state->client;
        if(s==INVALID_SOCKET)return false;
        int length=static_cast<int>(line.size());
        if(send(s,line.data(),length,0)==length)return true;
        shutdown(s,SD_BOTH);
        return false;
    }
    static bool valid(const std::string& cmd){
        if(cmd=="home"||cmd=="back"||cmd=="apps"||cmd=="louder"||cmd=="quieter"||cmd=="mute")return true;
        if(cmd.starts_with("key ")){
            for(auto name:{"key left","key right","key up","key down","key enter","key tab","key esc","key space","key pgup","key pgdn","key backspace"})
                if(cmd==name)return true;
            return false;
        }
        int x{},y{};
        double amount{};
        if(cmd.empty()||cmd.find_first_not_of("0123456789 .-")!=cmd.npos)return false;
        std::istringstream input(cmd);
        if(!(input>>x>>y>>amount)||x<0||y<0||x>4096||y>4096||amount==0||abs(amount)>120)return false;
        return input.eof()&&std::count(cmd.begin(),cmd.end(),' ')==2;
    }
    void connectGuest(HANDLE input){
        close();
        static bool ready=[](){WSADATA data{};return WSAStartup(MAKEWORD(2,2),&data)==0;}();
        if(!ready)return;
        unsigned char random[24]{};
        if(BCryptGenRandom(nullptr,random,sizeof random,BCRYPT_USE_SYSTEM_PREFERRED_RNG))return;
        constexpr char digits[]="0123456789abcdef";
        std::string challenge;
        for(auto c:random){challenge+=digits[c>>4];challenge+=digits[c&15];}
        SOCKET server=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        if(server==INVALID_SOCKET)return;
        SetHandleInformation(reinterpret_cast<HANDLE>(server),HANDLE_FLAG_INHERIT,0);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        int length=sizeof addr;
        if(bind(server,reinterpret_cast<sockaddr*>(&addr),length)||listen(server,2)||
           getsockname(server,reinterpret_cast<sockaddr*>(&addr),&length)){closesocket(server);return;}
        auto hello="connect "+std::to_string(ntohs(addr.sin_port))+" "+challenge+"\n";
        DWORD written{};
        if(!WriteFile(input,hello.data(),DWORD(hello.size()),&written,nullptr)||written!=hello.size()){
            closesocket(server);return;
        }
        state=std::make_shared<State>();
        std::thread([session=state,server,challenge]{
            const auto deadline=GetTickCount64()+45000;
            SOCKET s=INVALID_SOCKET;
            while(!session->done&&GetTickCount64()<deadline){
                WSAPOLLFD f{server,POLLRDNORM,0};
                if(WSAPoll(&f,1,250)<=0)continue;
                auto candidate=accept(server,nullptr,nullptr);
                if(candidate==INVALID_SOCKET)break;
                DWORD ms=500;
                setsockopt(candidate,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&ms),sizeof ms);
                char proof[24];
                if(recv(candidate,proof,sizeof proof,MSG_WAITALL)==sizeof proof&&
                    challenge.compare(0,sizeof proof,proof,sizeof proof)==0&&
                    send(candidate,challenge.data()+sizeof proof,sizeof proof,0)==sizeof proof){
                    s=candidate;break;
                }
                closesocket(candidate);
            }
            closesocket(server);
            if(s==INVALID_SOCKET)return;
            int yes=1;
            setsockopt(s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<char*>(&yes),sizeof yes);
            DWORD timeout=20;
            setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&timeout),sizeof timeout);
            {std::lock_guard guard(session->lock);session->client=s;}
            while(!session->done){
                WSAPOLLFD f{s,POLLRDNORM,0};
                if(WSAPoll(&f,1,500)==0)continue;
                char buf[256];
                if(recv(s,buf,sizeof buf,0)<=0)break;
            }
            std::lock_guard guard(session->lock);
            session->client=INVALID_SOCKET;closesocket(s);
        }).detach();
    }
} channel;
