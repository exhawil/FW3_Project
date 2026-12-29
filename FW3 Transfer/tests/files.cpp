#define FW3_TRANSFER_APP_VERSION "test"
// Compile as one TU with transfer.cpp. Local listener only, no discovery or relay.
#include "transfer.cpp"
#include <cstdio>
namespace fw3::transfer {
void check_test(bool value){if(!value) throw std::runtime_error("file test failed");}
void locked_tree(const fs::path& root){
    const auto stage=root/L"locked";
    const auto target=root/L"published";
    fs::create_directory(stage);
    const auto child=stage/L"child.dat";
    std::ofstream(child).put('x');
    File dir(CreateFileW(stage.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    File held(CreateFileW(child.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
    check_test(dir.value!=INVALID_HANDLE_VALUE && held.value!=INVALID_HANDLE_VALUE);
    const auto error=rename_without_replacement(dir,target);
    std::printf("locked child rename error=%lu\n",error);
    check_test(error==ERROR_ACCESS_DENIED || error==ERROR_SHARING_VIOLATION);
    std::vector<TreeItem> items(1);
    items.front().path=L"child.dat";
    items.front().size=1;
    unsigned checks{};
    auto verify=[&]{++checks;verify_staging_tree(stage,items,{});};
    bool refused=false;
    try {publish(dir,root,target.filename(),{},verify);} catch(const Error&){refused=true;}
    check_test(refused && checks==5 && !fs::exists(target));
    checks=0;
    refused=false;
    try {
        publish(dir,root,target.filename(),{},[&]{
            if(checks)std::ofstream(stage/L"unexpected").put('x');
            verify();
        });
    } catch(const Error&){refused=true;}
    check_test(refused && checks==2 && !fs::exists(target));
    fs::remove(stage/L"unexpected");
    checks=0;
    auto saved=publish(dir,root,target.filename(),{},[&]{
        if(checks)held.close();
        verify();
    });
    check_test(checks>=2 && saved.path==target && !saved.renamed && fs::exists(target/child.filename()));
    std::puts("PASS child lock bounded, unexpected item refused, unlocked tree published");
}
int exercise(const wchar_t* report,bool interrupt,bool automatic=false,bool corrupt=false){
    Network net;
    const auto root=fs::temp_directory_path()/(L"fw3-local-test-"+std::to_wstring(GetCurrentProcessId()));
    check_test(fs::create_directory(root));
    struct Cleanup {fs::path root; ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} clean{root};
    if(!interrupt)locked_tree(root);
    const auto dest=root/L"out";
    for(auto folder:{dest,root/L"sender",root/L"receiver",root/L"tree",root/L"tree"/L"sub"})
        fs::create_directory(folder);
    Socket listener(SOCK_STREAM);
    auto addr=endpoint(htonl(INADDR_LOOPBACK),0);
    int len=sizeof(addr);
    check_test(!bind(listener,reinterpret_cast<sockaddr*>(&addr),len) &&
        !getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&len) && !listen(listener,4));
    testPort=ntohs(addr.sin_port);
    Incoming connections(listener,FD_ACCEPT);
    DeviceKey device(root/L"receiver");
    SendOptions options;
    options.identityFolder=root/L"sender";
    options.expectedDevice=fingerprint(device.public_key());
    options.senderName=L"FW3 Test";
    std::vector<char> data(1024*1024);
    for(size_t i=0;i<data.size();i++) data[i]=char(i*173+71);
    std::vector<fs::path> files{root/L"large.bin",root/L"tree"};
    {
        std::ofstream out(files[0],std::ios::binary);
        for(int i=0;i<(automatic?15:64);i++)out.write(data.data(),data.size());
    }
    for(int i=0;i<(interrupt?270:32);i++) {
        files.push_back(root/(std::to_wstring(i)+L".dat"));
        std::ofstream(files.back(),std::ios::binary).write(data.data(),i*53);
        std::ofstream(files[1]/L"sub"/files.back().filename(),std::ios::binary).write(data.data(),i*53);
    }
    if(report) {
        auto path=root/L"Guard-report.json";
        check_test(fs::copy_file(fs::path(report),path));
        files.push_back(path);
    }
    unsigned approvals{},registered{},retries{};
    Clock::time_point retryStart{};
    if(automatic){
        loseReceipt=loseFileReceipt=dropBeforeCommit=true;
        std::ofstream(dest/L"2.dat",std::ios::binary).put('z');
        options.reconnectAttempts=2;
        options.bytesPerSecond=4*1024*1024;
        options.retrying=[&](unsigned attempt){
            check_test(attempt==1 && ++retries<=4);
            retryStart=Clock::now();
            if(retries==1)check_test(!fs::exists(dest/files[0].filename()));
            else if(retries==2) {
                check_test(fs::exists(dest/files[1].filename()));
                // The original can disappear after publication, before the receipt retry.
                fs::rename(files[1], root/L"moved-tree");
            } else if(retries==3) {
                check_test(!fs::exists(dest/L"0.dat"));
            } else {
                check_test(fs::exists(dest/L"2_2.dat"));
                fs::rename(files[4], root/L"moved-file");
            }
        };
        options.connected=[&](ConnectionPath) {
            if(retryStart==Clock::time_point{})return;
            std::printf("automatic retry %u connected after %.2f ms\n",retries,
                std::chrono::duration<double,std::milli>(Clock::now()-retryStart).count());
            retryStart={};
        };
    }
    const auto expected=files.size()-(interrupt?2:0);
    auto selected=[&](size_t i){return !interrupt || (i!=3 && i+1!=files.size());};
    SOCKET current{};
    bool cut=false;
    Receiver cb;
    std::atomic_bool paused{},resumedByPeer{};
    if(interrupt){
        options.control=std::make_shared<Control>();
        options.control->set_remote_active(true);
        cb.active=[&](const std::shared_ptr<Control>& control,bool active){
            if (active && !cut) control->request(Action::pause);
        };
        options.changed=[&,sender=options.control](TransferState state,bool remote){
            if(remote && state==TransferState::paused){
                paused=true;
                sender->request(Action::resume);
            }
            if(!remote && state==TransferState::running && paused)resumedByPeer=true;
        };
    }
    std::uint64_t firstBytes{};
    cb.progress=[&](const ProgressInfo& info){
        if(interrupt && !firstBytes && info.done) {
            firstBytes=info.done;
            std::printf("first receiver progress: %llu bytes in %.3f s\n",firstBytes,info.elapsed);
        }
        if(interrupt && !cut && info.done>=(automatic?10:2)*1024*1024 && info.done<info.total){
            cut=true;
            check_test(shutdown(current,SD_BOTH)==0);
        }
    };
    cb.acceptBatch=[&](auto batch,auto,auto){
        ++approvals;
        std::vector<bool> result(batch->items.size());
        for(size_t i=0;i<result.size();++i)result[i]=selected(i);
        return result;
    };
    cb.completed=[&](const Result&){++registered;};
    std::jthread host([&](std::stop_token stop){
        bool rejected=false;
        WaitingConnections waiting;
        TransferPermits permits;
        RetainedPayloadBuffer retained;
        try{
            while(registered<expected && connections.next_event(stop)==1) {
                auto conn=take_connection(listener);
                if(!conn.socket)continue;
                auto s=conn.socket->value;
                nonblocking(s);
                BOOL on=TRUE;
                setsockopt(s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<char*>(&on),sizeof on);
                auto ctrl=std::make_shared<Control>();
                Stream stream(s,ctrl->token());
                current=s;
                bool previouslyCut=cut;
                try {
                    receive_one(stream,listener,connections,dest,conn,ctrl,cb,waiting,device,permits,retained);
                } catch(const Error& error){
                    if(error.message==L"test before commit") continue;
                    if(!previouslyCut && cut){
                        if(corrupt){
                            // Receiver owns the staging file again. Preserve its length but
                            // change the middle of the prefix before accepting the reconnect.
                            bool modified=false;
                            for(const auto& f:fs::directory_iterator(dest)){
                                if(f.path().extension()!=L".part")continue;
                                check_test(!modified && f.file_size()>=8*blockSize);
                                const auto pos=std::streamoff(f.file_size()/2);
                                std::fstream io(f.path(),std::ios::in|std::ios::out|std::ios::binary);
                                io.seekg(pos);
                                const auto byte=io.get();
                                check_test(byte!=EOF);
                                io.seekp(pos);
                                io.put(char(byte^1));
                                io.close();
                                check_test(bool(io));
                                modified=true;
                            }
                            check_test(modified);
                        }
                        continue;
                    }
                    if(!interrupt && approvals==0 && !rejected){rejected=true;continue;}
                    throw;
                }
            }
        }catch(const Error& e){std::fprintf(stderr,"server: %s\n",utf8(e.message).c_str());}
    });
    if(!interrupt){
        auto wrong=options;
        wrong.expectedDevice.front()=wrong.expectedDevice.front()=='0'?'1':'0';
        bool refused=false;
        try{send_batch(L"127.0.0.1",files,{}, {},wrong,{},{});}
        catch(const Error&){refused=true;}
        check_test(refused && fs::is_empty(dest));
    }
    if(interrupt && !automatic){
        options.bytesPerSecond=1024*1024;
        bool failed=false;
        try{send_batch(L"127.0.0.1",files,{}, {},options,{},{});}
        catch(const Error&){failed=true;}
        check_test(failed && !fs::exists(dest/files.front().filename()));
        check_test(paused && resumedByPeer);
        std::puts("PASS receiver pause, sender resume, encrypted control");
        options.changed={};
        options.control.reset();
        options.bytesPerSecond=0;
    }
    uint64_t resumed=0;
    auto t=Clock::now();
    send_batch(L"127.0.0.1",files,{}, {},options,{},[&](size_t i,const Result& result){
        if(automatic && i==1){
            check_test(result.resumed==result.bytes && result.bytes>0 && retries==2);
            check_test(!fs::exists(files[1]));
            fs::rename(root/L"moved-tree", files[1]);
            std::puts("PASS saved folder acknowledged with original source absent");
            std::printf("lost receipt recovered after %.2f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-retryStart).count());
            retryStart={};
        }else if(automatic && i==4){
            check_test(retries==4 && result.bytes==106 && result.resumed==106 && !fs::exists(files[4]));
            retryStart={};
            fs::rename(root/L"moved-file",files[4]);
            std::puts("PASS duplicate file acknowledged with source absent");
        }else resumed+=result.resumed;
        auto now=Clock::now();
        if(i==0 || i==1 || i+1==files.size()){
            std::printf("item %zu: %.2f ms\n",i,std::chrono::duration<double,std::milli>(now-t).count());
            t=now;
        }
    });
    host.request_stop();
    host.join();
    if(interrupt){
        std::printf("resume=%llu approvals=%u registered=%u\n",resumed,approvals,registered);
        check_test(firstBytes && firstBytes<blockSize);
        check_test(cut && (corrupt ? resumed==0 : resumed>0 && resumed<fs::file_size(files.front())));
    }
    if(automatic){
        std::printf("auto retries=%u discoveries=%u\n",retries,discoveries);
        check_test(retries==4 && discoveries==0 && !loseReceipt && !loseFileReceipt && !dropBeforeCommit && paused && resumedByPeer);
        check_test(size_t(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}))==expected+1);
        check_test(fs::file_size(dest/L"2.dat")==1 && std::ifstream(dest/L"2.dat").get()=='z');
        std::puts("PASS pre-commit disconnect resumed, original destination unchanged");
    }
    check_test(approvals==(interrupt && !automatic?2:1) && registered==expected);
    auto compare=[&](const fs::path& a){
        auto b=automatic && a==files[4] ? dest/L"2_2.dat" : dest/a.lexically_relative(root);
        check_test(fs::file_size(a)==fs::file_size(b));
        std::ifstream in(a,std::ios::binary),out(b,std::ios::binary);
        std::array<char,16384> x,y;
        while(in) {
            in.read(x.data(),x.size());out.read(y.data(),y.size());
            check_test(in.gcount()==out.gcount() && !memcmp(x.data(),y.data(),in.gcount()));
        }
    };
    for(size_t i=0;i<files.size();++i){
        auto& f=files[i];
        if(!selected(i)){check_test(!fs::exists(dest/f.filename()));continue;}
        if(fs::is_directory(f)) {
            for(auto& entry:fs::recursive_directory_iterator(f)) if(entry.is_regular_file())compare(entry.path());
        } else compare(f);
    }
    if(corrupt)std::puts("PASS corrupted staging prefix discarded, full content restored");
    if(report) std::puts("PASS Guard report matched after authenticated loopback transfer");
    std::puts(interrupt?"PASS interrupted resume, selective approval, 270 accepted items":
                       "PASS wrong peer rejected, content, empty files, folder, single approval");
    return 0;
}
}
int wmain(int argc,wchar_t** argv)try{
    fw3::transfer::exercise(nullptr,true,true);
    fw3::transfer::exercise(nullptr,true,true,true);
    fw3::transfer::exercise(argc==2?argv[1]:nullptr,false);
    return fw3::transfer::exercise(nullptr,true);
}catch(const fw3::transfer::Error& e){
    std::fprintf(stderr,"client: %s\n",fw3::transfer::utf8(e.message).c_str());return 1;
}
