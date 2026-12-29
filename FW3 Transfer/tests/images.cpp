#define FW3_TRANSFER_APP_VERSION "test"
#include "transfer.cpp"
#include <cstdio>
#include <process.h>
namespace fw3::transfer {
void require(bool value) { if (!value) throw std::runtime_error("image workflow assertion"); }
void exercise(const fs::path& root) {
    Network network;
    const auto host = root/L"host", client = root/L"client";
    fs::create_directory(host);
    fs::create_directory(client);
    DeviceKey device(host);
    const auto hostId = fingerprint(device.public_key()), peer = remote::device_id(client);
    Socket listener(SOCK_STREAM);
    auto addr = endpoint(htonl(INADDR_LOOPBACK), 0);
    int len = sizeof(addr);
    require(!bind(listener, reinterpret_cast<sockaddr*>(&addr), len) &&
            !getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len) && !listen(listener,4));
    Incoming connections(listener, FD_ACCEPT);
    image_job::Server server;
    std::jthread acceptor([&](std::stop_token stop) {
        while (connections.next_event(stop)==1) {
            auto conn = take_connection(listener);
            if (!conn.socket) continue;
            nonblocking(*conn.socket);
            conn.secured = std::make_unique<Stream>(*conn.socket, stop);
            try { require(server.dispatch(conn, host, device)); }
            catch (const Error& e) { std::fprintf(stderr,"host: %s\n",utf8(e.message).c_str()); }
        }
    });
    auto run = [&](const wchar_t* archive, const wchar_t* dir, const wchar_t* format, bool wrong=false) {
        return image_job::run(addr,wrong ? peer : hostId,client,root/archive,root/dir,format,{});
    };
    auto reject = [&](const wchar_t* archive, bool wrong=false) {
        try { run(archive,L"rejected",L"png",wrong); }
        catch (const Error& e) {
            std::printf("rejected: %s\n",utf8(e.message).c_str());
            require(!fs::exists(root/L"rejected"));
            return;
        }
        throw std::runtime_error("unexpected success");
    };
    reject(L"ok.zip");
    allow_image_job(host,peer,true);
    reject(L"ok.zip",true);
    // Use the actual Release CLI object with a test-only transport, isolated keys and ephemeral port.
    const auto cliPath = fs::absolute(L"images-cli.exe");
    const auto cwd = fs::current_path();
    std::ofstream(client/L"test-port.txt") << ntohs(addr.sin_port);
    fs::current_path(client);
    const auto code = _wspawnl(_P_WAIT, cliPath.c_str(), L"fw3lan", L"images", L"127.0.0.1",
                               wide(hostId).c_str(), L"..\\ok.zip", L"..\\cli-output", L"png",
                               static_cast<const wchar_t*>(nullptr));
    fs::current_path(cwd);
    require(code == 0 && fs::exists(root/L"cli-output"/L"2_테스트.png"));
    std::puts("PASS single-command CLI ZIP upload, extraction, conversion and return");
    {
        auto socket = connect_peer(addr, {}, nullptr);
        Stream stalledUpload(*socket, {});
        stalledUpload.protect(false, {}, false);
        stalledUpload.write(image_job::signature);
        const auto payload = std::string(image_job::prefix) + std::string(1,0) + std::string(8,0);
        auto request = payload;
        request[image_job::prefix.size()+1] = 100;
        const auto auth = request_auth(stalledUpload,DeviceKey(client),hostId,request);
        require(read_reply(stalledUpload,auth,1)=="Y");
        reject(L"ok.zip");
        stalledUpload.finish_writing();
        require(stalledUpload.get(3s)=='U');
        std::puts("PASS busy refusal and interrupted upload");
    }
    for (auto format : {L"png",L"jpg",L"tiff",L"bmp"}) {
        const auto start=Clock::now();
        require(run(L"ok.zip",format,format)==2);
        std::printf("PASS %ls %.1f ms\n",format,std::chrono::duration<double,std::milli>(Clock::now()-start).count());
    }
    reject(L"broken.zip");
    reject(L"partial.zip");
    reject(L"empty.zip");
    allow_image_job(host,peer,false);
    reject(L"ok.zip");
    acceptor.request_stop();
    acceptor.join();
    if (server.worker.joinable()) server.worker.join();
    for (const auto& parent : {host,root})
        for(const auto& file : fs::directory_iterator(parent))
            require(!file.path().filename().native().starts_with(L".fw3-images-"));
    std::puts("PASS pairing, explicit permission, revoke, invalid archive, partial batch rollback, staging cleanup");
}
}
int wmain(int argc,wchar_t** argv) try {
    if(argc!=2)return 2;
    fw3::transfer::exercise(argv[1]);
    return 0;
} catch(const fw3::transfer::Error& e) {
    std::fprintf(stderr,"client: %s\n",fw3::transfer::utf8(e.message).c_str());return 1;
} catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what());return 1; }
