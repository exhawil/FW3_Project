// Private fixed-size fixture only. Paths are generated locally from numeric IDs.
#include "trial_codec.hpp"
#include "stream.hpp"
#include "similarity.hpp"
#include <chrono>
#include <iostream>

namespace {
using Clock=std::chrono::steady_clock;
constexpr unsigned files=12000, unit=4096, width=24, groups=files/width;
constexpr unsigned raw=unit*width, packed=raw+4096, slots=64, workers=20;
constexpr io::Limits limits{raw,packed,5*eng::limit,448ull<<20,width};
using Index=std::array<io::Record,files>;
struct Extra {
    std::array<std::uint16_t,files> order{};
    std::array<std::uint64_t,groups> digest{};
};
struct Page {
    std::array<Byte,raw> input;
    std::array<Byte,packed> output;
    std::size_t group,used;
};
double ms(Clock::time_point a) {
    return std::chrono::duration<double,std::milli>(Clock::now()-a).count();
}
template<class F> void parallel(F fn) {
    io::dispatch(groups,workers,1,workers,fn);
}
struct Trial {
    Index index{};
    Extra extra{};
    std::array<ast::SharedEdges,groups> edges{};
    bool stream,solid,sorted,similar,adaptive;
    std::array<bool,groups> joined{};
    std::uint64_t start;
    explicit Trial(std::string_view mode):stream(mode=="stream"),
        solid(mode=="solid"||mode=="sorted"||mode=="similar"||mode=="adaptive"),
        sorted(solid&&mode!="solid"),similar(mode=="similar"||mode=="adaptive"),
        adaptive(mode=="adaptive"),start(sizeof(Index)+8+(solid?sizeof(Extra):0)) {
        require(stream||solid||mode=="direct"||mode=="ram");
        if(adaptive)start+=sizeof(edges);
        std::iota(extra.order.begin(),extra.order.end(),0);
        joined.fill(solid);
    }
    void selectGroups(const Byte* data) {
        auto block=[&](unsigned id){return io::View(data+unit*id,unit);};
        auto selected=ast::selectRevisions<unit,width>(extra.order,edges,joined,
            sizeof(Extra)+sizeof(edges),block);
        std::cout<<"joined="<<selected<<" ";
        if(!selected) {
            solid=false;
            start=sizeof(Index)+8;
        }
    }
    std::uint64_t tag() {
        return Engine::digest(bytes(index))^(solid?Engine::digest(bytes(extra)):0)
            ^(solid&&adaptive?Engine::digest(bytes(edges)):0);
    }
    static void read(io::InputDirectories& dirs,io::Data target,std::size_t g) {
        for(unsigned j=0;j<width;++j) {
            io::File file(path(g*width+j),io::File::Mode::read,&dirs);
            require(file.size()==unit);
            file.read(0,target.subspan(j*unit,unit));
            file.close();
        }
    }
    void pack(std::string_view mode) {
        io::StagedOutput staged("trial.bin");
        io::File archive(staged.path(),io::File::Mode::create);
        if(mode=="direct") {
            io::collect(archive,start,index,limits,workers,path,[]{return std::make_unique<Encoder>();});
        } else {
            auto pages=std::make_unique_for_overwrite<Page[]>(slots);
            std::unique_ptr<Byte[]> all;
            std::array<std::size_t,groups> gathered{};
            io::InputDirectories dirs;
            auto tail=start;
            auto reader=[&] {
                return [&](std::size_t slot,std::size_t group) {
                    auto& page=pages[slot];
                    page.group=group;
                    read(dirs,page.input,group);
                };
            };
            auto processor=[&] {
                return [&,enc=std::make_unique<Encoder>()](std::size_t slot,std::size_t) {
                    auto& page=pages[slot];
                    auto first=page.group*width;
                    auto original=[&](unsigned j) {
                        return io::View(all.get()+extra.order[first+j]*unit,unit);
                    };
                    auto e=edges[page.group];
                    auto in=io::View(page.input);
                    bool scattered=false;
                    if(all) {
                        bool contiguous=!e.head&&!e.tail;
                        for(unsigned j=1;contiguous&&j<width;++j)
                            contiguous=extra.order[first+j]==extra.order[first]+j;
                        if(contiguous) {
                            // The entire input arena lives until the stream joins.
                            in=io::View(original(0).data(),raw);
                        } else if(!joined[page.group]) {
                            scattered=true;
                        } else {
                            // Gather the compact representation directly from
                            // immutable originals, never materialize duplicates.
                            std::size_t used=0;
                            for(unsigned j=0;j<width;++j) {
                                auto part=original(j);
                                if(j)part=part.subspan(e.head,unit-e.head-e.tail);
                                if(!part.empty())std::memcpy(page.input.data()+used,part.data(),part.size());
                                used+=part.size();
                            }
                            gathered[page.group]=used;
                            in=in.first(used);
                        }
                    }
                    auto out=io::Data(page.output);
                    page.used=0;
                    if(joined[page.group]) {
                        for(unsigned j=0;j<width;++j)
                            index[first+j]={0,0,unit,Engine::digest(original(j))};
                        require(in.size()==e.length(raw,unit));
                        auto [n,h]=(*enc)(in,0,out);
                        page.used=n;
                        extra.digest[page.group]=h;
                        for(unsigned j=0;j<width;++j)
                            index[first+j].stored=std::uint32_t(n);
                    } else if(scattered) {
                        std::array<io::View,width> previous;
                        for(unsigned j=0;j<width;++j) {
                            previous[j]=original(j);
                            auto [n,h]=enc->encode<unit>(previous[j],0,out.subspan(page.used),
                                std::span<const io::View>(previous.data(),j));
                            index[first+j]={page.used,std::uint32_t(n),unit,h};
                            page.used+=n;
                        }
                    } else for(unsigned j=0;j<width;++j) {
                        auto [n,h]=(*enc)(in.first((j+1)*unit),j*unit,out.subspan(page.used));
                        index[first+j]={page.used,std::uint32_t(n),unit,h};
                        page.used+=n;
                    }
                };
            };
            auto writer=[&] {
                return [&](std::size_t slot,std::size_t) {
                    auto& page=pages[slot];
                    archive.write(tail,io::View(page.output).first(page.used));
                    for(unsigned j=0;j<width;++j)index[page.group*width+j].offset+=tail;
                    tail+=page.used;
                };
            };
            if(stream) {
                io::stream(groups,slots,std::pair{14u,reader},std::pair{5u,processor},std::pair{1u,writer});
            } else {
                auto t=Clock::now();
                all=std::make_unique_for_overwrite<Byte[]>(files*unit);
                parallel([&]{return [&](std::size_t g){read(dirs,{all.get()+g*raw,raw},g);};});
                std::cout<<"read_ms="<<ms(t)<<" ";
                if(sorted) {
                    t=Clock::now();
                    std::array<std::uint64_t,files> keys{};
                    parallel([&]{return [&](std::size_t g){
                        for(unsigned i=unsigned(g*width);i<(g+1)*width;++i) {
                            io::View sample(all.get()+i*unit,unit);
                            if(similar){keys[i]=ast::similarityKey(sample);continue;}
                            auto plan=ast::analyze(sample);
                            keys[i]=(unsigned(plan.format)<<16)|(unsigned(plan.kind)<<8)|unsigned(plan.filter);
                        }
                    };});
                    std::stable_sort(extra.order.begin(),extra.order.end(),[&](auto a,auto b){return keys[a]<keys[b];});
                    if(adaptive){selectGroups(all.get());tail=start;}
                    std::cout<<"classify_sort_ms="<<ms(t)<<" ";
                }
                t=Clock::now();
                auto combine=[&] {
                    return [&,p=processor()](auto s,auto g){pages[s].group=g;p(s,g);};
                };
                io::stream(groups,slots,std::pair{19u,combine},std::pair{1u,writer});
                std::cout<<"compress_write_ms="<<ms(t)<<" ";
                std::cout<<"gather_bytes="<<std::accumulate(gathered.begin(),gathered.end(),std::size_t{})<<" ";
            }
        }
        auto check=tag();
        archive.write(0,bytes(index));
        if(solid)archive.write(sizeof(Index),bytes(extra));
        if(solid&&adaptive)archive.write(sizeof(Index)+sizeof(extra),bytes(edges));
        archive.write(start-8,bytes(check));
        archive.close();
        staged.publish();
    }
    void unpack() {
        io::File archive("trial.bin",io::File::Mode::parallel_read);
        archive.read(0,bytes(index));
        if(adaptive) {
            auto first=std::min_element(index.begin(),index.end(),[](auto a,auto b){return a.offset<b.offset;});
            if(first->offset==sizeof(Index)+8) {
                solid=false;
                start=sizeof(Index)+8;
            }
            for(unsigned g=0;g<groups;++g)
                joined[g]=solid && index[g*width].offset==index[g*width+1].offset;
        }
        if(solid)archive.read(sizeof(Index),bytes(extra));
        if(solid&&adaptive)archive.read(sizeof(Index)+sizeof(extra),bytes(edges));
        std::uint64_t check;
        archive.read(start-8,bytes(check));
        require(tag()==check);
        io::StagedOutput dest("out");
        require(fs::create_directory(dest.path()));
        require(fs::create_directory(dest.path()/"corpus"));
        for(unsigned j=0;j<32;++j)require(fs::create_directory(dest.path()/"corpus"/std::to_string(j)));
        auto output=[&](auto i){return dest.path()/path(i);};
        if(!stream && !solid) {
            io::restore(archive,start,index,limits,workers,output,[]{return std::make_unique<Decoder>();});
        } else {
            std::array<bool,files> seen{};
            std::array<std::size_t,groups> order;
            std::iota(order.begin(),order.end(),0);
            std::sort(order.begin(),order.end(),[&](auto a,auto b){return index[a*width].offset<index[b*width].offset;});
            auto cursor=start;
            for(auto g:order) {
                require(edges[g].valid(unit)&&(joined[g]||(!edges[g].head&&!edges[g].tail)));
                auto first=g*width;
                std::size_t n=0;
                for(unsigned j=0;j<width;++j) {
                    auto& r=index[first+j];
                    auto id=extra.order[first+j];
                    require(id<files && !seen[id] && r.original==unit && r.stored && r.stored<=packed);
                    seen[id]=true;
                    if(joined[g])require(r.offset==cursor && r.stored==index[first].stored);
                    else {require(r.offset==cursor+n);n+=r.stored;}
                }
                if(joined[g])n=index[first].stored;
                require(n<=packed);
                cursor+=n;
            }
            require(cursor==archive.size());
            auto pages=std::make_unique_for_overwrite<Page[]>(slots);
            auto decode=[&] {
                return [&,dec=std::make_unique<Decoder>()](std::size_t slot,std::size_t ticket) {
                    auto& page=pages[slot];
                    page.group=order[ticket];
                    auto first=page.group*width;
                    auto begin=index[first].offset;
                    auto& last=index[first+width-1];
                    auto data=io::Data(page.output).first(last.offset+last.stored-begin);
                    archive.read(begin,data);
                    if(joined[page.group]) {
                        auto e=edges[page.group];
                        (*dec)(io::Data(page.input).first(e.length(raw,unit)),0,data,extra.digest[page.group]);
                        require(e.transform(page.input,unit,true));
                    }
                    for(unsigned j=0;j<width;++j) {
                        auto& r=index[first+j];
                        if(joined[page.group])require(Engine::digest(io::View(page.input).subspan(j*unit,unit))==r.digest);
                        else (*dec)(io::Data(page.input).first((j+1)*unit),j*unit,data.subspan(r.offset-begin,r.stored),r.digest);
                    }
                };
            };
            auto write=[&] {
                return [&](std::size_t slot,std::size_t) {
                    auto& page=pages[slot];
                    io::OutputBatch batch(true);
                    for(unsigned j=0;j<width;++j)
                        batch.submit(output(extra.order[page.group*width+j]),io::View(page.input).subspan(j*unit,unit));
                    batch.finish();
                };
            };
            io::stream(groups,slots,std::pair{2u,decode},std::pair{18u,write});
        }
        dest.publish();
    }
};
}
int main(int argc,char** argv) try {
    if(argc!=3 || std::string_view(argv[1])=="--help") {
        std::puts("ast_small pack|unpack direct|ram|stream|solid|sorted|similar|adaptive");
        return argc==2 && std::string_view(argv[1])=="--help"?0:2;
    }
    auto t=std::make_unique<Trial>(argv[2]);
    if(std::string_view(argv[1])=="pack")t->pack(argv[2]);
    else if(std::string_view(argv[1])=="unpack")t->unpack();
    else return 2;
    return 0;
} catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what());return 1; }

