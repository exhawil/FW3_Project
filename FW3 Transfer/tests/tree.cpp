// Loopback only. Delay encrypted return traffic by its arrival timestamp,
// allowing packets in flight to overlap instead of sleeping once per file.
#define FW3_TRANSFER_APP_VERSION "test"
#include "transfer.cpp"
#include "loopback.hpp"
#include <semaphore>
namespace fw3::transfer {
void relay_chunk(SOCKET dest,Data bytes) {
    while(!bytes.empty()){
        const auto n=::send(dest,bytes.data(),int(bytes.size()),0);
        check(n>0);
        bytes=bytes.subspan(n);
    }
}
void bench(const fs::path& root,unsigned index,int delay,bool partial,bool mixed=false){
    const auto dest=root/std::to_wstring(index);
    check(fs::create_directory(dest));
    auto source=prepare_source(root/L"tree",{},true);
    const Offer offer{L"127.0.0.1",source.filename,source.total,true,std::string(64,'7')};
    auto stage=dest/staging_name(staging_key(offer.deviceId,source.id,source.total,offer.name),true);
    uint64_t expected=partial?201:0;
    if(partial){
        fs::create_directories(stage/L"sub");
        fs::copy_file(source.path/L"sub"/L"1.bin",stage/L"sub"/L"1.bin");
        fs::resize_file(stage/L"sub"/L"1.bin",201);
        std::ofstream(stage/L"sub"/L"2.bin",std::ios::binary)<<"wrong";
        if(mixed){
            for(auto name:{L"12.bin",L"13.bin",L"49.bin",L"91.bin"}){
                fs::copy_file(source.path/L"sub"/name,stage/L"sub"/name);
                expected+=fs::file_size(stage/L"sub"/name);
            }
            fs::create_directory(stage/L"sub"/L"extra");
            std::ofstream(stage/L"sub"/L"extra"/L"b",std::ios::binary)<<"part";
            expected+=4;
        }
    }
    Pair a,b;
    std::jthread outbound([&]{
        std::array<char,32768> bytes;
        for(;;){
            int n=recv(a.server,bytes.data(),int(bytes.size()),0);
            if(!n)break;
            check(n>0);
            relay_chunk(b.client,{bytes.data(),size_t(n)});
        }
        shutdown(b.client,SD_SEND);
    });
    struct Chunk{Clock::time_point due;std::vector<char> bytes;};
    std::deque<Chunk> queue;
    std::condition_variable cv;
    std::mutex mutex;
    std::jthread downstream([&]{
        for(;;){
            std::array<char,16384> bytes;
            int n=recv(b.client,bytes.data(),int(bytes.size()),0);
            check(n>=0);
            {
                std::lock_guard guard(mutex);
                queue.push_back({Clock::now()+std::chrono::milliseconds(delay),{bytes.begin(),bytes.begin()+n}});
            }
            cv.notify_one();
            if(!n)break;
        }
    });
    std::jthread deliver([&]{
        for(;;){
            std::unique_lock hold(mutex);
            cv.wait(hold,[&]{return !queue.empty();});
            auto chunk=std::move(queue.front());
            queue.pop_front();
            hold.unlock();
            if(chunk.bytes.empty())break;
            std::this_thread::sleep_until(chunk.due);
            relay_chunk(a.server,chunk.bytes);
        }
        shutdown(a.server,SD_SEND);
    });
    const Progress noProgress;
    std::jthread receiver([&]{
        Stream stream(b.server,{});
        stream.protect(true,{},false);
        Meter meter{noProgress,source.total};
        PayloadBuffer scratch;
        auto saved=receive_tree(stream,dest,offer,source.id,{},meter,scratch);
        check(saved.resumed==expected && saved.path.filename()==source.filename);
        stream.put('D');
        stream.finish_writing();
    });
    Control control;
    Stream stream(a.client,{});
    stream.protect(false,{},false);
    const auto begin=Clock::now();
    stream.write_fields({encode_number(source.listing.manifest.size()),source.listing.manifest});
    check(stream.get()=='M');
    Meter meter{noProgress,source.total};
    PayloadBuffer buffer;
    uint64_t done{},resumed{};
    for(const auto& item:source.listing.items){
        if(item.directory)continue;
        const File file(CreateFileW((source.path/item.path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
        check(file.value!=INVALID_HANDLE_VALUE);
        resumed+=send_payload(stream,file,item.size,buffer.for_payload(item.size),control,meter,done,0);
        done+=item.size;
    }
    check(stream.get()=='D' && resumed==expected);
    auto ms=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
    stream.finish_writing();
    receiver.join();
    check(!fs::exists(stage));
    for(const auto& item:source.listing.items){
        const auto target=dest/source.filename/item.path;
        if(item.directory){check(fs::is_directory(target));continue;}
        check(fs::file_size(target)==item.size);
        std::ifstream l(source.path/item.path,std::ios::binary),r(target,std::ios::binary);
        check(l && r && std::equal(std::istreambuf_iterator<char>(l),{},std::istreambuf_iterator<char>(r),std::istreambuf_iterator<char>()));
    }
    std::printf("PASS delay=%d ms resumed=%llu tree=%.2f ms\n",delay,resumed,ms);
}
void conflict(const fs::path& root){
    auto dir=root/L"collision";
    auto dest=root/L"guard";
    check(fs::create_directory(dir) && fs::create_directory(dest));
    std::ofstream(dir/L"first.dat")<<"data";
    const auto source=prepare_source(dir,{},true);
    const Offer offer{L"127.0.0.1",source.filename,source.total,true,std::string(64,'7')};
    auto stage=dest/staging_name(staging_key(offer.deviceId,source.id,source.total,offer.name),true);
    Pair pair;
    bool created=false, refused=false;
    std::jthread receiver([&]{
        Stream server(pair.server,{});
        server.protect(true,{},false);
        Progress arrival=[&](const ProgressInfo&){
            if(!created){
                std::ofstream(stage/L"first.dat")<<"retain";
                created=true;
            }
        };
        Meter meter{arrival,source.total};
        PayloadBuffer scratch;
        try{receive_tree(server,dest,offer,source.id,{},meter,scratch);}
        catch(const Error&){refused=true;}
        server.finish_writing();
    });
    Stream client(pair.client,{});
    client.protect(false,{},false);
    client.write_fields({encode_number(source.listing.manifest.size()),source.listing.manifest});
    check(client.get()=='M' && client.read_number()==0);
    client.finish_writing();
    receiver.join();
    std::string data;
    std::ifstream(stage/L"first.dat")>>data;
    check(created && refused && data=="retain" && !fs::exists(dest/source.filename));
    std::puts("PASS file appeared after manifest, no overwrite or publication");
}
void resume_conflict(const fs::path& root){
    const auto dir=root/L"restart",dest=root/L"restart-guard";
    check(fs::create_directory(dir) && fs::create_directory(dest));
    std::ofstream(dir/L"a.dat")<<"a";
    std::ofstream(dir/L"b.dat")<<"b";
    const auto source=prepare_source(dir,{},true);
    const Offer offer{L"127.0.0.1",source.filename,source.total,true,std::string(64,'7')};
    auto stage=dest/staging_name(staging_key(offer.deviceId,source.id,source.total,offer.name),true);
    check(fs::create_directory(stage));
    Pair pair;
    bool refused=false;
    std::jthread receiver([&]{
        Stream server(pair.server,{});
        server.protect(true,{},false);
        const Progress noProgress;
        Meter meter{noProgress,source.total};
        PayloadBuffer scratch;
        try{receive_tree(server,dest,offer,source.id,{},meter,scratch);}
        catch(const Error&){refused=true;}
        server.finish_writing();
    });
    Stream client(pair.client,{});
    client.protect(false,{},false);
    client.write_fields({encode_number(source.listing.manifest.size()),source.listing.manifest});
    check(client.get()=='M' && client.read_number()==0 && client.read_number()==0);
    std::ofstream(stage/L"b.dat")<<"retain";
    client.put('a');
    client.finish_writing();
    receiver.join();
    std::string data;
    std::ifstream(stage/L"b.dat")>>data;
    check(refused && data=="retain" && !fs::exists(dest/source.filename));
    std::puts("PASS collision after resumed zero announcement, no overwrite or publication");
}
void manifest_test(){
    auto append=[](std::string& data,std::string_view path,bool directory){
        data+=directory?'D':'F';
        auto n=encode_number(path.size());
        data.append(n.data(),n.size());
        data+=path;
        if(!directory)data.append(Number{}.size()+sizeof(FileIdentity),'\0');
    };
    auto parse=[&](std::initializer_list<const char*> names,bool accepted){
        std::string data(Digest{}.size(),'\0');
        for(auto name:names)append(data,name+1,*name=='D');
        try{
            auto result=parse_tree(data,0,{});
            check(accepted && result.size()==names.size());
            size_t i=0;
            for(auto name:names)check(result[i++].path.native()==wide(name+1));
        }catch(const Error&){check(!accepted);}
    };
    parse({},true);
    parse({"Da","Da-1","Fa\\1","Fa\\2","Da\\z","Fa\\z\\file"},true);
    parse({"Dz","Fz\\file","Da","Fa\\item","Fz\\another"},true);
    parse({"Da","Fa\\ok","FA\\other"},false);
    parse({"Da","Fa\\ok","FA\\OK"},false);
    parse({"DFoo","DFOO"},false);
    parse({"Fa\\item","Da"},false);
    parse({"Fa","Fa\\child"},false);
    parse({"Fa\\z","Da","Fa\\a"},false);
    parse({"Da","Fa\\item","Fa\\missing\\file"},false);
    parse({"Fa","Fa\\b","Db","Fb\\c"},false);
    parse({"Dz","Fz\\item","Da","Fz\\ITEM"},false);
    parse({"Da","Fa\\..\\file"},false);
    parse({"Fa/b"},false);
    for(auto path:{"Fcon.txt","FPRN .txt","Fcom9","Fconout$","FCONIN$.dat","Flpt1.log"})
        parse({path},false);
    parse({"Fconin","Fcom10","Fconsole.txt","Fconout$1"},true);
    std::array<int,6> order{0,1,2,3,4,5};
    const char* names[]={"Da","Fa\\x","Fa\\y","Da\\nested","Fa\\nested\\z","Da-1"};
    size_t permutations=0;
    do {
        auto before=[&](int x,int y){
            return std::ranges::find(order,x)<std::ranges::find(order,y);
        };
        parse({names[order[0]],names[order[1]],names[order[2]],names[order[3]],names[order[4]],names[order[5]]},
              before(0,1)&&before(0,2)&&before(0,3)&&before(3,4));
        ++permutations;
    } while(std::next_permutation(order.begin(),order.end()));
    check(permutations==720);
    std::puts("PASS 720 manifest orders, exact parent, duplicates, device names and missing ancestors");
    std::string data(Digest{}.size(),'\0');
    append(data,"dataset",true);
    for(unsigned i=1;i<maximumTreeItems;++i)
        append(data,"dataset\\item-"+std::to_string(1000000+i)+".bin",false);
    check(data.size()<=maximumManifestBytes);
    for(int i=0;i<4;++i){
        auto begin=Clock::now();
        auto result=parse_tree(data,0,{});
        auto seconds=std::chrono::duration<double>(Clock::now()-begin).count();
        check(result.size()==maximumTreeItems && result.back().path.native()==L"dataset\\item-1249999.bin");
        std::printf("manifest items=%zu bytes=%zu parse=%.2f ms\n",result.size(),data.size(),1000*seconds);
    }
}
void cancel_sort_test(){
    std::vector<TreeItem> items(maximumTreeItems);
    for(size_t i=0;i<items.size();++i)
        items[i].path=std::to_wstring((i*7919)%maximumTreeItems);
    std::stop_source cancel;
    std::binary_semaphore started(0);
    bool stopped=false;
    std::jthread worker([&]{
        started.release();
        try{order_tree_items(items,cancel.get_token());}
        catch(const Error&){stopped=cancel.stop_requested();}
    });
    started.acquire();
    std::this_thread::sleep_for(5ms);
    auto begin=Clock::now();
    cancel.request_stop();
    worker.join();
    auto elapsed=Clock::now()-begin;
    check(stopped && !std::ranges::is_sorted(items,tree_order,[](const auto& item)->const auto&{return item.path.native();}));
    std::printf("interrupted sender sort %zu items %.2f ms\n",items.size(),
        std::chrono::duration<double,std::milli>(elapsed).count());
}
void sender_scan_test(const fs::path& root){
    const auto folder=root/L"sender-scan";
    check(fs::create_directory(folder));
    for(unsigned i=0;i<4096;++i){
        auto name=L"전송-😀-document-number-"+std::to_wstring(i+10000)+L".bin";
        std::ofstream out(folder/name,std::ios::binary);
        out.put(char(i));
        check(out.good());
    }
    for(unsigned run=0;run<4;++run){
        auto begin=Clock::now();
        const auto planned=prepare_source(folder,{},false);
        auto mid=Clock::now();
        const auto actual=prepare_source(folder,{},true);
        auto end=Clock::now();
        check(planned.id==actual.id && planned.total==4096 && actual.listing.items.size()==4096);
        check(planned.listing.items.empty() && planned.listing.manifest.empty());
        check(actual.id==tree_id(actual.name,actual.listing.manifest));
        std::printf("sender 4096 plan=%.2f approved=%.2f ms retained=%zu manifest=%zu\n",
            std::chrono::duration<double,std::milli>(mid-begin).count(),
            std::chrono::duration<double,std::milli>(end-mid).count(),
            planned.listing.manifest.size(),actual.listing.manifest.size());
    }
    std::stop_source cancel;
    std::binary_semaphore started(0);
    bool stopped=false;
    std::jthread worker([&]{
        started.release();
        try{prepare_source(folder,cancel.get_token(),false);}
        catch(const Error&){stopped=cancel.stop_requested();}
    });
    started.acquire();
    std::this_thread::sleep_for(5ms);
    auto begin=Clock::now();
    cancel.request_stop();
    worker.join();
    check(stopped);
    std::printf("sender cancellation %.2f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
}
void trees(bool resumeOnly){
    if(!resumeOnly)manifest_test();
    Network network;
    const auto root=fs::temp_directory_path()/(L"fw3-tree-test-"+std::to_wstring(GetCurrentProcessId()));
    check(fs::create_directory(root));
    struct Cleanup{fs::path root;~Cleanup(){std::error_code error;fs::remove_all(root,error);}} cleanup{root};
    if(!resumeOnly){cancel_sort_test();sender_scan_test(root);}
    fs::create_directories(root/L"tree"/L"sub"/L"empty");
    for(unsigned i=0;i<257;++i){
        std::ofstream f(root/L"tree"/L"sub"/(std::to_wstring(i)+L".bin"),std::ios::binary);
        f<<std::string(i%13?1024+i:0,char(i));
    }
    if(resumeOnly){
        bench(root,1,0,true);
        bench(root,2,5,true);
        return;
    }
    bench(root,1,0,false);
    bench(root,2,5,false);
    bench(root,3,0,true);
    fs::create_directory(root/L"tree"/L"sub"/L"extra");
    for(auto name:{L"a",L"b",L"c"})std::ofstream(root/L"tree"/L"sub"/L"extra"/name,std::ios::binary)<<"partial";
    std::ofstream(root/L"tree"/L"tail")<<"end";
    bench(root,4,2,true,true);
    conflict(root);
    resume_conflict(root);
}
}
int main(int argc,char** argv)try{fw3::transfer::trees(argc==2 && std::string_view(argv[1])=="--resume");}catch(const fw3::transfer::Error& e){
    std::fprintf(stderr,"%s\n",fw3::transfer::utf8(e.message).c_str());return 1;
}
