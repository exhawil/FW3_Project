// R81. Verify the private input contract against the immutable encoder.
#define ROUTE_FILE 6
#define wmain lab_cli_main
#include "main.cpp"
#undef wmain
#include <random>
using Bytes=std::vector<B>;
static void fillCode(Out x,U seed){
    std::mt19937 gen(seed);
    for(auto& c:x)c=B(gen());
    for(size_t i=0;i+8<=x.size();i+=8){
        x[i]=232;
        put(x.data()+i+1,gen()&0x003fffffu);
        x[i+5]=0;
    }
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);
    RouteApi api(argv[1],true);
    api.arm=6;
    Api installed(argv[1]);
    DuoBase decoder(installed);
    RouteBase coder(api);
    Bytes reference(room),wire(room),output(frame),input(frame),arena(frame+128);
    size_t mutated=0,checked=0;
    for(size_t i=0;i<64;++i){
        size_t n=i<16?131072+i:i<32?frame-(i-16):i<48?262136+i-32:524280+i-48;
        auto x=Out(input).first(n);
        fillCode(x,U(i+39));
        std::fill(arena.begin(),arena.end(),0xad);
        auto z=Out(arena).subspan(i+1,n);
        std::memcpy(z.data(),x.data(),n);
        auto bytes=coder.pack(x,reference);
        need(std::equal(x.begin(),x.end(),z.begin()));
        need(bytes==coder.pack(z,wire,z));
        need(!std::memcmp(wire.data(),reference.data(),bytes));
        mutated+=!std::equal(x.begin(),x.end(),z.begin());
        need(std::all_of(arena.begin(),arena.begin()+i+1,[](B v){return v==0xad;}));
        need(std::all_of(arena.begin()+i+1+n,arena.end(),[](B v){return v==0xad;}));
        decoder.unpack(View(wire).first(bytes),Out(output).first(n));
        need(std::equal(x.begin(),x.end(),output.begin()));
        need(bytes==coder.pack(x,wire) && !std::memcmp(wire.data(),reference.data(),bytes));
        need(std::equal(x.begin(),x.end(),output.begin()));
        ++checked;
    }
    need(mutated==checked);
    printf("%zu private transforms, guard regions and immutable retries passed\n",checked);
    constexpr size_t n=384*1024,count=8;
    Bytes original(n*count),copy,restored(n*count);
    std::vector<Job> jobs(count);
    std::vector<Bytes> packets(count),saved(count);
    api.parallel=true;
    for(size_t i=0;i<count;++i){
        auto frameBytes=Out(original).subspan(i*n,n);
        fillCode(frameBytes,U(1230+i));
        if(i)std::memcpy(frameBytes.data()+9000,original.data()+5000,174000);
        packets[i].resize(header+room);
        jobs[i].packet=packets[i];
        jobs[i].raw=frameBytes;
        jobs[i].restored=Out(restored).subspan(i*n,n);
    }
    Pool<DuoBase> restore(4,installed);
    for(size_t width:{1,2,7,20}){
        Pool<RouteBase> pool(width,api);
        for(unsigned trial=0;trial<6;++trial){
            copy=original;
            for(size_t i=0;i<count;++i){
                auto x=Out(copy).subspan(i*n,n);
                jobs[i].raw=x;
                jobs[i].disposable=trial?x:Out{};
            }
            pool.run(jobs,Full4,true);
            if(!trial)need(copy==original);
            size_t linked=0;
            for(size_t i=0;i<count;++i){
                auto bytes=jobs[i].wire();
                linked+=bytes[11]>=Linked;
                if(!trial && width==1)saved[i].assign(bytes.begin(),bytes.end());
                else need(std::equal(bytes.begin(),bytes.end(),saved[i].begin(),saved[i].end()));
            }
            need(linked);
            std::fill(restored.begin(),restored.end(),0);
            restore.run(jobs,Islands,false);
            need(original==restored);
        }
    }
    puts("linked immutable and disposable inputs identical at 1, 2, 7, 20 workers");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
