#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstdio>

int main() {
    char packet[467];
    const auto size=std::fread(packet,1,sizeof packet,stdin);
    if (size!=466 || std::ferror(stdin)) return 1;
    const int fd=socket(AF_INET,SOCK_DGRAM,0);
    int enabled=1;
    sockaddr_in from{},to{};
    from.sin_family=to.sin_family=AF_INET;
    to.sin_port=htons(47639);
    inet_pton(AF_INET,"192.168.1.153",&from.sin_addr);
    inet_pton(AF_INET,"192.168.1.255",&to.sin_addr);
    if (fd<0 || setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&enabled,sizeof enabled) ||
        bind(fd,reinterpret_cast<sockaddr*>(&from),sizeof from)) {
        std::perror("FW3 broadcast socket");
        return 1;
    }
    // One publication burst. Receivers drop duplicate catalog digests.
    bool sent=false;
    for (int i=0;i<3;++i) {
        if (i) usleep(150000);
        if (sendto(fd,packet,size,0,reinterpret_cast<sockaddr*>(&to),sizeof to)==static_cast<ssize_t>(size))
            sent=true;
        else std::perror("FW3 broadcast");
    }
    close(fd);
    return sent?0:1;
}
