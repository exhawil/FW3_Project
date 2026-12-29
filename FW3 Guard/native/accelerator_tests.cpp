// An isolated HTTPS origin and the production loopback proxy. No Windows proxy
// change and no certificate installation. Uses an already trusted Guard CA.
#include "https_inspection.hpp"
#include "inspection_identity.hpp"
#include "loopback_proxy.hpp"
#include "accelerator.hpp"
#include "download_scan.hpp"
#include "activity.hpp"
#include <winhttp.h>
#include <thread>
#include <chrono>
#include <cstdio>
#include <future>
#include <source_location>
using namespace fw3::guard;
using namespace std::chrono;
namespace {
void check(bool ok,std::source_location location=std::source_location::current()) {
    if (!ok) {
        std::fprintf(stderr,"fixture failed line %u error %lu\n",location.line(),GetLastError());
        std::exit(1);
    }
}
std::atomic<unsigned> calls{}, validations{};
constexpr std::string_view site="guard-benchmark.example";
void serve(SOCKET client,PCCERT_CONTEXT certificate) {
    DWORD timeout=5000;
    setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    std::string connect;
    for (char c;!connect.ends_with("\r\n\r\n");) {
        if (recv(client,&c,1,0)!=1 || connect.size()>4096) return;
        connect+=c;
    }
    if (!connect.starts_with("CONNECT guard-benchmark.example:443 ")) return;
    constexpr std::string_view established="HTTP/1.1 200 Connection Established\r\n\r\n";
    send(client,established.data(),static_cast<int>(established.size()),0);
    SecureServerStream stream(client);
    if (stream.handshake(certificate,{})!=HandshakeResult::established) return;
    std::string request;
    while (request.find("\r\n\r\n")==request.npos)
        if (!stream.read(request) || request.size()>8192) return;
    ++calls;
    if (request.starts_with("GET /test.exe ")) {
        check(stream.write("HTTP/1.1 200 OK\r\nContent-Disposition: attachment\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello"));
        stream.finish();
        return;
    }
    const bool revalidate=request.starts_with("GET /revalidate ");
    if (revalidate && request.find("If-None-Match: \"demo\"")!=request.npos) {
        ++validations;
        check(stream.write("HTTP/1.1 304 Not Modified\r\nETag: \"demo\"\r\nConnection: close\r\n\r\n"));
        stream.finish();
        return;
    }
    const bool clean=request.starts_with("GET /clean ");
    const bool personal=request.starts_with("GET /private ");
    std::string html="<html><head><title>Weather</title>";
    if (!clean) for (unsigned i=0;i<24;i++)
        html+="<script async src='https://googleads.g.doubleclick.net/ad.js'></script>";
    html+="<script src='/weather.js'></script></head><body>"+std::string(70000,'x')+"</body></html>";
    auto headers=std::string("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: ")+
         (personal?"private":"public")+(revalidate?", max-age=0\r\nETag: \"demo\"":", max-age=60")+"\r\nConnection: close\r\nContent-Length: "+
         std::to_string(html.size())+"\r\n\r\n";
    Sleep(50);
    if (request.starts_with("GET /stream ")) {
        const auto boundary=html.find("<script async",55)+12;
        check(stream.write(headers) && stream.write(html.substr(0,boundary)));
        Sleep(220);
        check(stream.write(html.substr(boundary)));
    } else check(stream.write(headers) && stream.write(html));
    stream.finish();
}
}
int main(int argc,char** argv) {
    if (argc!=2) return 77;
    WSADATA wsa{};
    check(!WSAStartup(MAKEWORD(2,2),&wsa));
    InspectionCertificate cert(argv[1]);
    InspectionAuthority authority(cert.get());
    check(authority.ready());
    auto origin=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int len=sizeof(addr);
    check(!bind(origin,reinterpret_cast<sockaddr*>(&addr),len) && !listen(origin,8) &&
          !getsockname(origin,reinterpret_cast<sockaddr*>(&addr),&len));
    const auto originPort=ntohs(addr.sin_port);
    const auto leaf=authority.certificate_for(site,originPort);
    check(bool(leaf));
    std::jthread server([&](std::stop_token stop){
        while (!stop.stop_requested()) {
            WSAPOLLFD fd{origin,POLLRDNORM,0};
            if (WSAPoll(&fd,1,100)<=0) continue;
            const auto client=accept(origin,nullptr,nullptr);
            if (client==INVALID_SOCKET) break;
            serve(client,leaf.get());
            closesocket(client);
        }
    });
    HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::promise<unsigned> bound;
    auto ready=bound.get_future();
    std::thread proxy([&]{
        check(run_loopback_proxy(stop,0,FilterPolicy({}, {},true,{},true),argv[1],[&](auto port){
            check(configure_dpi_relay(originPort));
            webCache.reset(true);
            bound.set_value(port);
            return true;
        }));
    });
    check(ready.wait_for(seconds(10))==std::future_status::ready);
    auto address=L"127.0.0.1:"+std::to_wstring(ready.get());
    auto session=WinHttpOpen(L"GuardBenchmark",WINHTTP_ACCESS_TYPE_NAMED_PROXY,address.c_str(),nullptr,0);
    auto connection=WinHttpConnect(session,L"guard-benchmark.example",443,0);
    unsigned previousPort{},sameSocket{};
    std::mutex ports;
    const auto isolate=[](HINTERNET handle) {
        DWORD yes=TRUE;
        check(WinHttpSetOption(handle,WINHTTP_OPTION_DISABLE_GLOBAL_POOLING,&yes,sizeof(yes)));
    };
    auto get=[&](const wchar_t* path,bool cookie=false) {
        const auto before=calls.load();
        auto t=steady_clock::now();
        auto request=WinHttpOpenRequest(connection,L"GET",path,nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE);
        auto headers=cookie?L"Accept: text/html\r\nCookie: demo=1\r\n":L"Accept: text/html\r\nUpgrade-Insecure-Requests: 1\r\nSec-Fetch-Dest: document\r\n";
        check(request && WinHttpSendRequest(request,headers,static_cast<DWORD>(wcslen(headers)),nullptr,0,0,0) && WinHttpReceiveResponse(request,nullptr));
        WINHTTP_CONNECTION_INFO info{};
        info.cbSize=sizeof(info);
        DWORD size=sizeof(info);
        check(WinHttpQueryOption(request,WINHTTP_OPTION_CONNECTION_INFO,&info,&size));
        const unsigned port=ntohs(reinterpret_cast<const sockaddr_in*>(&info.LocalAddress)->sin_port);
        {std::lock_guard lock(ports); if (port && port==previousPort) ++sameSocket;
        previousPort=port;}
        std::string result;
        double firstMs=0;
        for (;;) {
            DWORD n{};
            char data[16384];
            DWORD available{};
            check(WinHttpQueryDataAvailable(request,&available));
            if (!available) break;
            check(WinHttpReadData(request,data,std::min(available,DWORD(sizeof(data))),&n));
            if (!n) break;
            if (result.empty()) firstMs=duration<double,std::milli>(steady_clock::now()-t).count();
            result.append(data,n);
        }
        WinHttpCloseHandle(request);
        std::printf("port=%u firstMs=%.2f ",port,firstMs);
        if (std::wstring_view(path)==L"/stream" && before==14)
            check(duration<double,std::milli>(steady_clock::now()-t).count()-firstMs>140);
        std::printf("origin=%u bytes=%zu ms=%.2f\n",calls.load(),result.size(),duration<double,std::milli>(steady_clock::now()-t).count());
        if (std::wstring_view(path)==L"/test.exe") return result;
        check(result.find("weather.js")!=result.npos && result.ends_with("</body></html>"));
        return result;
    };
    const auto first=get(L"/");
    check(first.find("doubleclick")==first.npos && calls==1);
    for (int i=0;i<5;++i) check(get(L"/")==first && calls==1);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    const unsigned reused=sameSocket;
    for (int i=0;i<5;++i) {
        session=WinHttpOpen(L"GuardBenchmark",WINHTTP_ACCESS_TYPE_NAMED_PROXY,address.c_str(),nullptr,0);
        isolate(session);
        connection=WinHttpConnect(session,L"guard-benchmark.example",443,0);
        check(get(L"/")==first && calls==1);
        if (i<4) {
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
        }
    }
    check(sameSocket==reused);
    get(L"/",true);
    get(L"/private"); get(L"/private");
    get(L"/clean"); get(L"/clean");
    check(calls==6);
    webCache.reset(true);
    check(get(L"/")==first && calls==7);
    webCache.reset(false);
    for (unsigned i=0;i<5;++i) check(get(L"/").find("doubleclick")!=first.npos && calls==8+i);
    webCache.reset(true);
    check(get(L"/revalidate")==first && calls==13);
    check(get(L"/revalidate")==first && calls==14 && validations==1);
    check(sameSocket>=5);
    check(get(L"/stream")==first && calls==15);
    check(get(L"/stream")==first && calls==15);
    auto concurrent=std::async(std::launch::async,[&] {return get(L"/merge");});
    Sleep(10);
    check(get(L"/merge")==first && concurrent.get()==first && calls==16 && assetJoined>0);
    check(download::dangerous(AMSI_RESULT_DETECTED) && !download::dangerous(AMSI_RESULT_CLEAN));
    check(!download::eligible_size("/a.exe","HTTP/1.1 206 Partial Content\r\nContent-Length: 5\r\n\r\n"));
    check(get(L"/test.exe")=="hello" && download::scanned+download::unavailable==1);
    std::printf("AMSI scanned=%llu unavailable=%llu merged=%llu\n",download::scanned.load(),download::unavailable.load(),assetJoined.load());
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    SetEvent(stop);
    proxy.join();
    server.request_stop();
    server.join();
    closesocket(origin);
    CloseHandle(stop);
    WSACleanup();
}
