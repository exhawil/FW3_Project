#include "runtime.hpp"
#include "probe_torch.hpp"
#include "tag_taxonomy.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <iomanip>
#include <emmintrin.h>
#include <wincrypt.h>
#pragma comment(lib,"crypt32.lib")

namespace fs=std::filesystem;
namespace {
using Clock=std::chrono::steady_clock;
fs::path folder(){return home()/L"KeywordProbe";}
Text wide(const std::string& s) {
    Text w(s.size(),0);
    w.resize(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),w.data(),int(w.size())));
    return w;
}
std::string utf8(const Text& s) {
    std::string b(s.size()*4,0);
    b.resize(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),b.data(),int(b.size()),nullptr,nullptr));
    return b;
}
std::string json(const std::string& s) {
    std::string b="\"";
    for(unsigned char c:s) {
        if(c=='"' || c=='\\') b+='\\';
        if(c>=32) b+=char(c);
    }
    return b+'"';
}
std::string csv(std::string s) {
    if(!s.empty() && std::string("=+-@").find(s.front())!=std::string::npos) s.insert(0,"'");
    std::string b="\"";
    for(char c:s) {if(c=='"') b+='"';b+=c;}
    return b+'"';
}
struct Tag {
    std::string name;
    int category=0;
    std::string groupName,sub,alias,ko;
    int frequency=0;
    double clip[2]{},score[2]{},relative[2]{};
    std::array<double,4> rms[2]{};
    bool tested=false;
};
std::string field(std::istringstream& row) {
    std::string value;
    if(row.peek()!='"') {std::getline(row,value,',');return value;}
    row.get();
    for(char c;row.get(c);) {
        if(c=='"') {
            if(row.peek()!='"'){if(row.peek()==',')row.get();break;}
            row.get();
        }
        value+=c;
    }
    return value;
}
using Table=std::unordered_map<std::string,std::string>;
fs::path baseFile(){return folder()/L"dictionary.tsv";}
fs::path userFile(bool category){return folder()/(category?L"groups-user.tsv":L"aliases-user.tsv");}
void ensureDictionary(){
    if(fs::exists(baseFile()))return;
    wchar_t exe[32768];
    auto n=GetModuleFileNameW(nullptr,exe,32768);
    if(!n || n>=32768)throw Text(L"설치 폴더를 찾지 못했습니다.");
    auto seed=fs::path(exe).parent_path()/L"dictionary.tsv";
    auto tmp=folder()/(L"dictionary-"+std::to_wstring(GetCurrentProcessId())+L".tmp");
    if(!CopyFileW(seed.c_str(),tmp.c_str(),FALSE))
        throw Text(L"설치 폴더의 dictionary.tsv와 문서 폴더 쓰기 권한을 확인하세요.");
    if(!MoveFileExW(tmp.c_str(),baseFile().c_str(),MOVEFILE_WRITE_THROUGH)){
        DeleteFileW(tmp.c_str());
        if(!fs::exists(baseFile()))throw Text(L"기본 사전 생성 실패");
    }
}
bool validCategory(const std::string& value){
    static const std::set<std::string> ids={"people","pose","action","expression","clothes","accessory","hair","eyes","body","camera","light","scene","nature","food","pattern","object","style","adult","character","series","artist","meta","state","other"};
    auto tab=value.find('\t');
    return tab!=value.npos && ids.contains(value.substr(0,tab)) &&
        value.find_first_not_of(' ',tab+1)!=value.npos && value.find_first_of("\t|:",tab+1)==value.npos;
}
fs::path customFile(){return folder()/L"user-tags.tsv";}
fs::path tagSource();
void writeTags(const Table& table,const fs::path& path){
    auto temp=path;
    temp.replace_extension(L".tmp");
    std::ofstream out(temp,std::ios::binary);
    for(const auto& [k,s]:table)out<<k<<'\t'<<s<<'\n';
    out.close();
    if(!out || !MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw Text(L"저장 실패 · 폴더 권한과 디스크 공간을 확인하세요.");
}
enum class Kind{Base,Alias,Category,Custom};
Table readTable(Kind kind){
    bool base=kind==Kind::Base;
    auto path=kind==Kind::Custom?customFile():base?baseFile():userFile(kind==Kind::Category);
    if(!base && !fs::exists(path))return {};
    std::ifstream data(path,std::ios::binary);
    if(!data)throw Text(L"열기 실패 · ")+path.wstring();
    Table map;
    int number=0;
    for(std::string line;std::getline(data,line);){
        if(++number==1 && line.starts_with("\xef\xbb\xbf"))line.erase(0,3);
        if(line.ends_with('\r'))line.pop_back();
        if(line.empty())continue;
        auto split=line.find('\t');
        auto value=line.substr(split+1);
        auto tab=value.find('\t');
        if(!split || split==line.npos || value.empty() || wide(line).empty() ||
           line.find('\r')!=line.npos || line.find('\0')!=line.npos ||
           ((base||kind==Kind::Custom) && (tab==value.npos || !validCategory(value.substr(tab+1)))) ||
           (kind==Kind::Category && !validCategory(value)) ||
           (kind==Kind::Alias && tab!=value.npos) ||
           !map.emplace(line.substr(0,split),value).second)
            throw path.filename().wstring()+L" 형식 또는 중복 확인 · "+std::to_wstring(number)+L"행";
    }
    if(data.bad() || (base && map.empty()))throw Text(L"태그 데이터를 읽을 수 없습니다.");
    return map;
}
std::vector<Tag> dictionary(const Text& query,bool defaults=false);
// Serialized by the runtime mutex. Restore only the selected field.
Text changeTag(const Text& action){
    bool category=action.starts_with(L"category ");
    auto start=action.find(L' ')+1,sep=action.find(L'\t',start);
    if(sep==Text::npos)throw Text(L"태그 이름이 필요합니다.");
    auto name=action.substr(start,sep-start),value=action.substr(sep+1);
    auto key=utf8(name),v=utf8(value);
    if(action.starts_with(L"add-tag ")){
        auto split=v.find('\t');
        if(key.empty()||name.size()>512||name.find_first_of(L"\r\n")!=Text::npos||
           split==v.npos||value.size()>2300||value.find_first_of(L"\r\n")!=Text::npos||
           !validCategory(v.substr(split+1)))throw Text(L"태그 이름, 별칭과 분류를 확인하세요.");
        auto custom=readTable(Kind::Custom);
        if(custom.contains(key))throw Text(L"이미 등록한 태그입니다.");
        std::ifstream source(tagSource(),std::ios::binary);
        std::string line;
        while(std::getline(source,line)){
            std::istringstream row(line);
            if(field(row)==key)throw Text(L"이미 사전에 있는 태그입니다.");
        }
        if(!source.eof())throw Text(L"태그 사전을 읽을 수 없습니다.");
        custom.emplace(key,v);
        writeTags(custom,customFile());
        return name+L"\t"+value;
    }
    if(key.empty() || name.size()>512 || name.find_first_of(L"\n\r")!=Text::npos ||
       value.size()>2048 || value.find_first_of(L"\r\n")!=Text::npos ||
       (!value.empty() && (v.empty() || (category?!validCategory(v):v.find('\t')!=v.npos))))
        throw Text(L"태그와 입력값을 확인하세요. 중분류에는 | 또는 : 를 쓸 수 없습니다.");
    auto table=readTable(category?Kind::Category:Kind::Alias);
    if(v.empty()){
        ensureDictionary();
        auto base=readTable(Kind::Custom);base.merge(readTable(Kind::Base));
        if(auto it=base.find(key);it!=base.end()){
            auto tab=it->second.find('\t');
            value=wide(category?it->second.substr(tab+1):it->second.substr(0,tab));
        }else if(category){
            for(auto& t:dictionary({},true))if(t.name==key){value=wide(t.groupName+"\t"+t.sub);break;}
            if(value.empty())throw Text(L"사전에서 태그를 찾을 수 없습니다.");
        }
        table.erase(key);
    }else table[key]=v;
    writeTags(table,userFile(category));
    return name+L"\t"+value;
}
fs::path tagSource(){return fs::path(LR"(\\wsl.localhost\FW3-WSL2\home\fw3\ComfyUI\custom_nodes\ComfyUI-Autocomplete-Plus\data\danbooru_tags.csv)");}
std::string dictionaryKey(bool localOnly=false){
    std::string key="dict-v3-" FW3_VERSION;
    for(auto& p:{baseFile(),userFile(false),userFile(true),customFile(),tagSource()}) {
        if(localOnly && p==tagSource())break;
        std::error_code ec;
        auto stamp=fs::last_write_time(p,ec);
        if(ec && (p==tagSource() || ec!=std::errc::no_such_file_or_directory))return {};
        key+=":"+std::to_string(ec?0:stamp.time_since_epoch().count());
    }
    return key;
}
std::vector<Tag> dictionary(const Text& query,bool defaults) {
    ensureDictionary();
    std::ifstream file(tagSource(),std::ios::binary);
    std::string line;
    if(!std::getline(file,line) || line.find("tag,category,count,alias")==std::string::npos)
        throw Text(L"Autocomplete Plus의 data/danbooru_tags.csv 파일을 확인하세요.");
    std::vector<Tag> tags;
    std::set<std::string> seen,works;
    auto base=readTable(Kind::Base);
    auto user=defaults?Table{}:readTable(Kind::Alias);
    auto categories=defaults?Table{}:readTable(Kind::Category);
    Text needle=query;
    std::replace(needle.begin(),needle.end(),L' ',L'_');
    while(std::getline(file,line)) {
        if(line.empty()) continue;
        std::istringstream row(line);
        Tag t;
        t.name=field(row);
        if(t.name.empty() || t.name.find_first_of("\t\r\n")!=std::string::npos || !seen.insert(t.name).second) continue;
        try { t.category=std::stoi(field(row));t.frequency=std::stoi(field(row)); }
        catch(...) {throw Text(L"태그 사전의 분류 또는 빈도 형식을 확인하세요.");}
        t.alias=field(row);
        if(t.category==3)works.insert(t.name);
        if(auto it=base.find(t.name);it!=base.end()){
            auto tab=it->second.find('\t');
            t.ko=it->second.substr(0,tab);
            t.groupName=it->second.substr(tab+1);
        }
        if(auto it=categories.find(t.name);it!=categories.end())t.groupName=it->second;
        if(auto edit=user.find(t.name);edit!=user.end())t.ko=edit->second;
        if(!needle.empty()) {
            Text hay=wide(t.name+","+t.alias+","+t.ko);
            std::replace(hay.begin(),hay.end(),L' ',L'_');
            if(FindStringOrdinal(FIND_FROMSTART,hay.c_str(),int(hay.size()),needle.c_str(),int(needle.size()),TRUE)<0)continue;
        }
        tags.push_back(std::move(t));
    }
    for(const auto& [name,v]:readTable(Kind::Custom)){
        if(seen.contains(name))continue;
        Tag t;
        auto tab=v.find('\t');
        t.name=name;t.ko=user.contains(name)?user.at(name):v.substr(0,tab);
        t.groupName=categories.contains(name)?categories.at(name):v.substr(tab+1);
        if(!needle.empty()){
            auto hay=wide(name+","+t.ko);
            std::replace(hay.begin(),hay.end(),L' ',L'_');
            if(FindStringOrdinal(FIND_FROMSTART,hay.c_str(),int(hay.size()),needle.c_str(),int(needle.size()),TRUE)<0)continue;
        }
        tags.push_back(std::move(t));
    }
    if(file.bad() || tags.empty()) throw Text(L"일치하는 태그가 없습니다. 검색어나 사전을 확인하세요.");
    for(auto& t:tags){
        if(!t.groupName.empty()){
            auto tab=t.groupName.find('\t');
            t.sub=t.groupName.substr(tab+1);
            t.groupName.resize(tab);
            continue;
        }
        auto work=workOf(t.name,works);
        t.groupName=classifyTag(t.name,t.category,t.alias,work);
        t.sub=subGroup(t.name,t.groupName,t.alias,work);
    }
    return tags;
}
// Reserve slots for every dictionary category. Keep a shared shortlist for A/B.
template<class Order>
std::vector<size_t> shortlist(const std::vector<Tag>& tags,size_t limit,Order order) {
    std::map<std::string,std::vector<size_t>> bins;
    for(size_t i=0;i<tags.size();++i) bins[tags[i].groupName].push_back(i);
    for(auto& [groupId,ids]:bins)std::stable_sort(ids.begin(),ids.end(),order);
    std::vector<size_t> ids;
    limit=std::min(limit,tags.size());
    for(size_t i=0;ids.size()<limit;++i)
        for(auto& [groupId,bin]:bins)if(i<bin.size() && ids.size()<limit)ids.push_back(bin[i]);
    return ids;
}
bool validId(const Text& id) {
    return id.starts_with(L"probe-") && id.size()==23 && id.find_first_not_of(L"0123456789",6)==Text::npos;
}
Text newId() {
    SYSTEMTIME t{};GetLocalTime(&t);
    wchar_t s[40];
    swprintf_s(s,L"probe-%04d%02d%02d%02d%02d%02d%03d",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    return s;
}
void checkCancel() {
    if(fs::exists(folder()/L"cancel.flag"))throw Text(L"분석을 취소했습니다. 완료한 태그를 저장했습니다. 같은 모델로 다시 시작하면 이어집니다.");
}
struct Work {
    ~Work() {
        std::error_code ec;
        for(auto name:{L"request.txt",L"cancel.flag",L"active.flag",L"result.tmp",L"table.tmp"})
            fs::remove(folder()/name,ec);
    }
};
// Conditions are ordered (seed, timestep, prompt prefix). Keep all coordinates.
constexpr size_t coordinates=4*48*48;
using Direction=std::array<signed char,4*coordinates>;
constexpr uint64_t noDirection=UINT64_MAX;

// Equal weight per condition. Per-vector quantization scales cancel in cosine.
double responseCosine(const Direction& a,const Direction& b){
    double total=0;
    for(size_t c=0;c<4;++c){
        auto aa=_mm_setzero_si128(),bb=aa,ab=aa;
        for(size_t i=c*coordinates;i<(c+1)*coordinates;i+=8){
            auto extend=[](const signed char* p){
                auto t=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
                return _mm_unpacklo_epi8(t,_mm_cmpgt_epi8(_mm_setzero_si128(),t));
            };
            auto x=extend(a.data()+i),y=extend(b.data()+i);
            aa=_mm_add_epi32(aa,_mm_madd_epi16(x,x));
            bb=_mm_add_epi32(bb,_mm_madd_epi16(y,y));
            ab=_mm_add_epi32(ab,_mm_madd_epi16(x,y));
        }
        auto sum=[](__m128i v){
            int w[4];_mm_storeu_si128(reinterpret_cast<__m128i*>(w),v);
            return double(w[0]+w[1]+w[2]+w[3]);
        };
        double norm=std::sqrt(sum(aa)*sum(bb));
        if(!norm)return NAN;
        total+=sum(ab)/norm;
    }
    return std::clamp(total/4,-1.,1.);
}
struct Sample {
    uint64_t offset=noDirection;
    double clip=0;
    std::array<double,4> rms{};
    bool encoded=false,tested=false;
};
// Append complete records only. A truncated line after an interruption is ignored.
struct ModelCache {
    bool writeback=true;
    fs::path directions;
    std::ofstream vectors;
    Direction queryVector{};
    uint64_t length=0;
    std::string inspectKey;
    bool saveQuery=false;
    void storeVector(const std::string& tag,Sample& sample,const Direction& direction){
        if(tag==inspectKey){queryVector=direction;if(!saveQuery)return;}
        if(!writeback || sample.offset!=noDirection)return;
        if(!vectors.is_open())vectors.open(directions,std::ios::binary|std::ios::app);
        if(!vectors.write(reinterpret_cast<const char*>(direction.data()),sizeof(direction)))
            throw Text(L"반응 벡터 저장 실패 · 디스크 공간을 확인하세요.");
        sample.offset=length;
        length+=sizeof(direction);
    }
    std::map<std::string,Sample> rows;
    std::ofstream log;
    fs::path path;
    fs::file_time_type stamp;
    uintmax_t bytes{};
    void verify() const {
        if(fs::last_write_time(path)!=stamp || fs::file_size(path)!=bytes)
            throw Text(L"분석 중 모델이 변경되었습니다. 다시 시작하세요.");
    }
    void save(const std::string& tag,const Sample& s,bool unet) {
        log<<tag<<'\t'<<(unet?'U':'C');
        if(unet)for(double v:s.rms)log<<' '<<v;
        else log<<' '<<s.clip;
        log<<" ;\n";
    }
    void flush() {
        if(vectors.is_open()&&!vectors.flush())throw Text(L"반응 벡터 저장 실패 · 디스크 공간을 확인하세요.");
        log.flush();
        if(!log)throw Text(L"분석 캐시를 저장할 수 없습니다. 디스크 공간을 확인하세요.");
    }
    void importHistory(const Text& name) {
        // Version 0.5.0 stored raw RMS in CSV, model names in the paired JSON.
        std::wistringstream history(probeHistory());
        for(Text id;std::getline(history,id);) {
            auto file=folder()/(id+L".csv");
            if(!fs::exists(file)||fs::last_write_time(file)<stamp)continue;
            std::ifstream info(folder()/(id+L".json"),std::ios::binary);
            std::string header(4096,0);
            info.read(header.data(),header.size());
            header.resize(size_t(info.gcount()));
            auto end=header.find(",\"mode\":");
            if(end==header.npos || header.find("\"cacheVersion\":")!=header.npos)continue;
            header.resize(end);
            int m=header.find("\"model\":"+json(utf8(name)))!=header.npos?0:
                  header.find("\"other\":"+json(utf8(name)))!=header.npos?1:-1;
            if(m<0)continue;
            std::ifstream in(file);
            std::string line;
            if(!std::getline(in,line)||line.find("rms_A1,rms_A2,rms_A3,rms_A4,rms_B1")==line.npos)continue;
            while(std::getline(in,line)){
                std::istringstream r(line);
                auto tag=field(r);
                if(tag.size()>1 && tag[0]=='\'' && std::string("=+-@").find(tag[1])!=tag.npos)tag.erase(0,1);
                std::array<std::string,20> a;
                for(int i=1;i<20;i++)a[i]=field(r);
                auto& s=rows[tag];
                auto parse=[](const std::string& v,double& d){
                    char* e=nullptr;
                    d=std::strtod(v.c_str(),&e);
                    return e!=v.c_str() && !*e && std::isfinite(d);
                };
                if(!s.encoded && parse(a[4+m],s.clip)){
                    s.encoded=true;save(tag,s,false);
                }
                if(!s.tested && !a[6+m].empty()){
                    bool ok=true;
                    for(int k=0;k<4;++k)ok=ok && parse(a[12+4*m+k],s.rms[k]) && s.rms[k]>=0;
                    if(ok){s.tested=true;save(tag,s,true);}
                }
            }
        }
        log<<"# imported\n";flush();
    }
    void open(const Text& name) {
        path=fs::path(LR"(\\wsl.localhost\FW3-WSL2\home\fw3\ComfyUI\models\checkpoints)")/name;
        stamp=fs::last_write_time(path);bytes=fs::file_size(path);
        auto dir=folder()/L"cache-v1";
        fs::create_directories(dir);
        uint64_t key=14695981039346656037ull;
        for(auto c:name)key=(key^c)*1099511628211ull;
        auto file=dir/(std::to_wstring(key)+L"-"+std::to_wstring(bytes)+L"-"+std::to_wstring(stamp.time_since_epoch().count())+L".tsv");
        directions=file;
        directions.replace_extension(L".delta-v1.i8");
        if(fs::exists(directions))length=fs::file_size(directions);
        std::ifstream in(file);
        bool imported=false;
        for(std::string line;std::getline(in,line);){
            if(line=="# imported"){imported=true;continue;}
            auto pos=line.find('\t');
            if(pos==line.npos || !line.ends_with(" ;"))continue;
            std::istringstream r(line.substr(pos+1));
            char type;
            if(!(r>>type))continue;
            auto& s=rows[line.substr(0,pos)];
            if(type=='C'){
                double v;
                if(r>>v && std::isfinite(v)){s.clip=v;s.encoded=true;}
            }else if(type=='V'){
                uint64_t offset;
                if((r>>offset)&&offset<=length&&length-offset>=sizeof(Direction))s.offset=offset;
            }else if(type=='U'){
                std::array<double,4> values;
                bool ok=true;
                for(auto& v:values)ok=ok && (r>>v) && std::isfinite(v) && v>=0;
                if(ok){s.rms=values;s.tested=true;}
            }
        }
        in.close();
        log.open(file,std::ios::app);
        log<<std::setprecision(17)<<'\n';
        if(!imported)importHistory(name);
        flush();
    }
};
struct Estimate {
    size_t total=0,done=0;
    size_t blocks=0,base=0;
    double rate=0,load=0,following=0;
    bool clip=false,loading=false;
    Clock::time_point start{},last{};
    void begin(){
        loading=true;start=Clock::now();
    }
    void advance(size_t n){
        done+=n;
        auto now=Clock::now();
        double elapsed=std::chrono::duration<double>(now-start).count();
        if(loading){
            loading=false;--blocks;
            load=elapsed;start=now;base=done;
        }else if(done-base>=16 && elapsed>0)rate=elapsed/(done-base);
    }
    Text detail() {
        last=Clock::now();
        Text msg=std::to_wstring(done)+L" / "+std::to_wstring(total)+L"개 신규 측정";
        if(rate>0 && (total>done || following>0)){
            double startup=loading?std::min(load,std::chrono::duration<double>(last-start).count()):0;
            auto sec=static_cast<long long>(std::ceil(rate*(total-done)+blocks*load-startup+following));
            if(clip && !following)msg+=L" · CLIP 단계";
            auto t=std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()+std::chrono::seconds(sec));
            tm local{};localtime_s(&local,&t);
            wchar_t buf[120];
            swprintf_s(buf,L" · 약 %lld분 %02lld초 남음 · 완료 예정 %02d:%02d:%02d",sec/60,sec%60,local.tm_hour,local.tm_min,local.tm_sec);
            msg+=buf;
        }
        return msg;
    }
};
// Compare signed UNet responses, keeping RMS for the independent strength column.
Text inspectResponse(const ModelCache& cache,const Tag& query,const Text& model,
                     const std::array<double,4>& totals,size_t count){
    struct Match{double similarity,score;const std::string* name;};
    std::vector<Match> matches;
    std::vector<const decltype(cache.rows)::value_type*> candidates;
    size_t missing=0;
    for(const auto& entry:cache.rows){
        const auto& [name,s]=entry;
        if(!s.tested||name==query.name)continue;
        if(s.offset==noDirection){++missing;continue;}
        candidates.push_back(&entry);
    }
    std::sort(candidates.begin(),candidates.end(),[](auto a,auto b){return a->second.offset<b->second.offset;});
    std::ifstream file(cache.directions,std::ios::binary);
    uint64_t pos=0;
    Direction vector;
    bool valid=std::isfinite(responseCosine(cache.queryVector,cache.queryVector));
    if(valid)for(auto entry:candidates){
        const auto& [name,s]=*entry;
        if((matches.size()&255)==0)checkCancel();
        if(s.offset!=pos)file.seekg(s.offset);
        if(!file.read(reinterpret_cast<char*>(vector.data()),sizeof(vector)))
            throw Text(L"반응 벡터 캐시를 읽지 못했습니다.");
        pos=s.offset+sizeof(vector);
        double similarity=responseCosine(cache.queryVector,vector);
        if(!std::isfinite(similarity))continue;
        double sum=0;
        for(size_t k=0;k<4;++k)if(totals[k]>0)sum+=s.rms[k]*100.0*count/totals[k];
        matches.push_back({similarity,sum/4,&name});
    }
    const auto limit=std::min<size_t>(20,matches.size());
    std::partial_sort(matches.begin(),matches.begin()+limit,matches.end(),[](const Match& a,const Match& b){
        return a.similarity==b.similarity?*a.name<*b.name:a.similarity>b.similarity;
    });
    std::ostringstream out;
    out<<std::setprecision(10)<<"{\"model\":"<<json(utf8(model))<<",\"tag\":"<<json(query.name)
       <<",\"referenceCount\":"<<count<<",\"value\":"<<query.score[0]<<",\"rms\":[";
    for(int k=0;k<4;++k)out<<(k?",":"")<<query.rms[0][k];
    out<<"],\"metric\":\"mean_cosine_delta_v1\",\"vectorCount\":"<<matches.size()<<",\"missingVectors\":"<<missing<<",\"validDirection\":"<<(valid?"true":"false")<<",\"matches\":[";
    for(size_t i=0;i<limit;++i){
        const auto& m=matches[i];
        out<<(i?",":"")<<"{\"tag\":"<<json(*m.name)<<",\"value\":"<<m.score<<",\"distance\":"<<(1-m.similarity)<<",\"similarity\":"<<m.similarity<<"}";
    }
    out<<"]}";
    return wide(out.str());
}
bool measure(const Text& name,const std::vector<Tag>& tags,const std::vector<size_t>& ids,bool unet,int m,
             const Progress& report,ModelCache& cache,Estimate& eta) {
    checkCancel();cache.verify();
    std::ofstream req(folder()/L"request.txt",std::ios::binary);
    req<<utf8(name)<<'\n';
    for(auto i:ids){
        auto s=tags[i].name;
        std::replace(s.begin(),s.end(),'_',' ');
        req<<s<<'\n';
    }
    req.close();
    if(!req)throw Text(L"분석 요청 저장 실패");
    Text label=Text(m?L"B · ":L"A · ")+(unet?L"UNet 반응":L"CLIP 후보 분석");
    auto percent=[&]{return (unet?5:2)+int((unet?93:3)*eta.done/eta.total);};
    eta.begin();
    report(percent(),label,eta.detail());
    size_t received=0;
    std::vector<Direction> batchVectors;
    size_t parts=0;
    auto code=probeAdapter(probeTorch,unet?L"unet":L"clip",[&](const std::string& line){
        if(line=="graph"){label+=L" · CUDA Graph";report(percent(),label,eta.detail());}
        if(line=="encoding")report(percent(),label,L"CLIP 조건 생성 중 · "+eta.detail());
        if(line=="loading")report(percent(),label,L"UNet 로딩 중 · "+eta.detail());
        if(unet&&line.starts_with("dir1 ")){
            if(parts>=64||line.size()!=5+coordinates/3*4)throw Text(L"잘못된 UNet 벡터 길이");
            if(parts%4==0)batchVectors.emplace_back();
            DWORD bytes=DWORD(coordinates);
            auto dst=reinterpret_cast<BYTE*>(batchVectors.back().data()+(parts%4)*coordinates);
            if(!CryptStringToBinaryA(line.data()+5,DWORD(line.size()-5),CRYPT_STRING_BASE64,dst,&bytes,nullptr,nullptr)||bytes!=coordinates)
                throw Text(L"UNet 벡터 수신 오류");
            ++parts;return;
        }
        if(!line.starts_with("values "))return;
        std::istringstream row(line.substr(7));
        size_t n=0;
        for(double d;row>>d;){
            if(received>=ids.size() || !std::isfinite(d))throw Text(L"분석 결과 형식 오류");
            const auto& key=tags[ids[received++]].name;
            auto& s=cache.rows[key];
            if(unet){
                if(n>=batchVectors.size()||parts%4)throw Text(L"UNet 벡터 누락");
                s.rms[0]=d;
                for(int i=1;i<4;++i)if(!(row>>s.rms[i])||!std::isfinite(s.rms[i]))throw Text(L"분석 조건 누락");
                s.tested=true;
                cache.storeVector(key,s,batchVectors[n]);
            }else{s.clip=d;s.encoded=true;}
            if(cache.writeback&&(key!=cache.inspectKey||cache.saveQuery)){
                cache.save(key,s,unet);
                if(unet)cache.log<<key<<'\t'<<"V "<<s.offset<<" ;\n";
            }
            ++n;
        }
        if(unet&&parts!=n*4)throw Text(L"UNet 벡터 수 불일치");
        batchVectors.clear();parts=0;
        cache.flush();
        eta.advance(n);
        if(eta.done==eta.total || Clock::now()-eta.last>=std::chrono::seconds(1))
            report(percent(),label,eta.detail());
    });
    checkCancel();cache.verify();
    if(code==67 && !received && unet && ids.size()>1024)return false;
    if(code==61 || code==62)throw Text(L"CUDA와 여유 VRAM을 확인하세요. ComfyUI를 중지하면 메모리를 확보할 수 있습니다.");
    if(code==64)throw Text(L"선택한 체크포인트 경로가 유효하지 않습니다.");
    if(code==65)throw Text(L"CLIP의 단일 입력 길이를 초과하는 태그가 있습니다.");
    if(code==66)throw Text(L"모델이 유효하지 않은 수치를 반환했습니다.");
    if(code || received!=ids.size())throw Text(L"추론에 실패했습니다. 설정의 실행 로그를 확인하세요.");
    return true;
}
void normalize(std::vector<Tag>& tags,const std::vector<size_t>& ids,int m,const std::vector<double>& values) {
    // Each probe has a different noise amplitude. Normalize before averaging.
    for(size_t condition=0;condition<4;++condition) {
        double total=0;
        for(size_t j=0;j<ids.size();++j)total+=values[condition*ids.size()+j];
        if(!(total>0))throw Text(L"조건별 모델 출력 변화가 없습니다.");
        for(size_t j=0;j<ids.size();++j) {
            auto& t=tags[ids[j]];
            t.tested=true;
            double d=values[condition*ids.size()+j];
            t.rms[m][condition]=d;
            t.score[m]+=25*d*ids.size()/total;
        }
    }
    std::map<std::string,std::pair<double,int>> sums;
    for(auto i:ids) {auto& bin=sums[tags[i].groupName];bin.first+=tags[i].score[m];++bin.second;}
    for(auto i:ids) {
        auto& t=tags[i];
        auto [total,n]=sums[t.groupName];
        if(total>0)t.relative[m]=100*t.score[m]*n/total;
    }
}
}
void cancelProbe() {
    if(!fs::exists(folder()/L"active.flag"))throw Text(L"진행 중인 분석이 없습니다.");
    if(!(std::ofstream(folder()/L"cancel.flag")<<"cancel"))throw Text(L"취소 요청을 저장하지 못했습니다.");
}
Text probeHistory() {
    std::vector<Text> ids;
    if(fs::exists(folder()))for(auto& entry:fs::directory_iterator(folder())) {
        auto p=entry.path();
        if(p.extension()==L".json" && validId(p.stem().wstring()))ids.push_back(p.stem().wstring());
    }
    std::sort(ids.rbegin(),ids.rend());
    Text list;
    for(auto& id:ids)list+=(list.empty()?L"":L"\n")+id;
    return list;
}
Text probeIndex(){
    std::wistringstream ids(probeHistory());
    Text id,headers;
    while(std::getline(ids,id)){
        std::ifstream in(folder()/(id+L".json"),std::ios::binary);
        std::string data(8192,0);
        in.read(data.data(),data.size());
        data.resize(size_t(in.gcount()));
        auto pos=data.find(",\"rows\":[");
        if(pos!=std::string::npos)headers+=wide(data.substr(0,pos)+"}\n");
    }
    return headers;
}
Text probeResult(const Text& id) {
    if(!validId(id))throw Text(L"분석 기록 이름이 올바르지 않습니다.");
    auto p=folder()/(id+L".json");
    if(!fs::exists(p) || fs::file_size(p)>64000000)throw Text(L"분석 기록을 확인하세요.");
    std::ifstream file(p,std::ios::binary);
    return wide(std::string(std::istreambuf_iterator<char>(file),{}));
}

Text probeDictionary(bool refresh,const std::function<void(Text)>& publish){
    fs::create_directories(folder());
    ensureDictionary();
    const auto cache=folder()/L"dictionary.cache";
    auto local=dictionaryKey(true);
    if(!refresh && !local.empty()){
        std::ifstream in(cache,std::ios::binary|std::ios::ate);
        auto size=in.tellg();
        if(size>0 && size<64000000){
            in.seekg(0);
            std::string header;
            if(std::getline(in,header) && header.starts_with(local+":")){
                std::string data(size_t(size-in.tellg()),0);
                if(!data.empty() && in.read(data.data(),data.size()) && data.front()=='[' && data.back()==']'){
                    if(publish){
                        publish(wide(data));
                        if(header==dictionaryKey())return {};
                    }else if(header==dictionaryKey())return wide(data);
                }
            }
        }
    }
    auto key=dictionaryKey();
    auto tags=dictionary({});
    std::string rows;
    for(auto& t:tags) {
        if(!rows.empty())rows+=',';
        rows+="{\"tag\":"+json(t.name)+",\"group\":"+json(t.groupName)+",\"sub\":"+json(t.sub)+",\"ko\":"+json(t.ko)+",\"alias\":"+json(t.alias)+",\"freq\":"+std::to_string(t.frequency)+",\"source\":"+std::to_string(t.category)+"}";
    }
    if(!key.empty() && key==dictionaryKey()){
        auto temp=cache.wstring()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::ofstream out(temp,std::ios::binary);
        out<<key<<"\n["<<rows<<"]";
        out.close();
        if(!out || !MoveFileExW(temp.c_str(),cache.c_str(),MOVEFILE_REPLACE_EXISTING))DeleteFileW(temp.c_str());
    }
    return L"["+wide(rows)+L"]";
}

Text probeCommand(const Text& action,const Progress& report) {
    auto start=Clock::now();
    fs::create_directories(folder());
    if(action.starts_with(L"add-tag ") || action.starts_with(L"alias ") || action.starts_with(L"category "))return changeTag(action);
    if(action==L"probe-dict")return probeDictionary(false,{});
    const Text models=modelCommand(L"models",report);
    if(action==L"probe-list") {
        auto tags=dictionary({});
        std::map<std::string,int> counts;
        for(auto& t:tags)++counts[t.groupName];
        Text result=std::to_wstring(tags.size());
        for(auto& [key,n]:counts)result+=L"\t"+wide(key)+L"="+std::to_wstring(n);
        return result+L"\n"+models;
    }
    std::wistringstream args(action.substr(6));
    Text mode,model[2],filter,category;
    std::getline(args,mode,L'|');std::getline(args,model[0],L'|');std::getline(args,model[1],L'|');
    std::getline(args,category,L'|');
    const bool buildVectors=mode==L"inspect-build";
    const bool inspect=buildVectors||mode==L"inspect";
    const bool current=inspect||mode==L"prompt";
    if(!current)std::getline(args,filter);
    if(!current && mode!=L"fast" && mode!=L"standard" && mode!=L"full" && mode!=L"all") throw Text(L"분석 범위를 확인하세요.");
    int count=model[1].empty()?1:2;
    if(model[0]==model[1])throw Text(L"서로 다른 모델을 선택하세요.");
    for(int i=0;i<count;++i)
        if(model[i].empty() || model[i].find_first_of(L"\r\n")!=Text::npos ||
           (L"\n"+models+L"\n").find(L"\n"+model[i]+L"\n")==Text::npos)throw Text(L"지원하는 SDXL 원본을 선택하세요.");
    Work cleanup;
    fs::remove(folder()/L"cancel.flag");
    std::ofstream(folder()/L"active.flag")<<"active";
    std::vector<Tag> tags;
    if(current){
        report(1,inspect?L"UNet 반응도 검사":L"현재 프롬프트",L"측정 항목 확인 중");
        std::set<std::string> seen;
        for(Text line;std::getline(args,line);){
            if(line.empty())continue;
            if(line.size()>8000||line.find_first_of(L"\r\t\v\f\u0085\u2028\u2029")!=Text::npos)
                throw Text(L"프롬프트 문구의 길이 또는 줄바꿈을 확인하세요.");
            auto name=utf8(line);
            std::replace(name.begin(),name.end(),' ','_');
            if(!seen.insert(name).second)continue;
            Tag t;t.name=name;t.groupName="other";t.sub="기타";tags.push_back(std::move(t));
        }
        if(tags.empty()||model[1].size()||!category.empty())throw Text(L"측정할 프롬프트를 확인하세요.");
        if(inspect&&tags.size()!=1)throw Text(L"검사할 문구를 한 줄로 입력하세요.");
        // Enrichment is optional. Prompt probes work without Autocomplete Plus.
        try{
            std::map<std::string,Tag*> wanted;
            for(auto& t:tags)wanted.emplace(t.name,&t);
            if(!inspect)for(auto& t:dictionary({}))if(auto it=wanted.find(t.name);it!=wanted.end())*it->second=std::move(t);
        }catch(const Text&){}
    }else{
        report(1,L"사전 분류",L"Autocomplete Plus");
        tags=dictionary(filter);
    }
    auto key=utf8(category);
    if(!key.empty())std::erase_if(tags,[&](const Tag& t){return t.groupName!=key && t.groupName+":"+t.sub!=key;});
    if(tags.empty())throw Text(L"조건에 맞는 태그가 없습니다.");
    auto found=tags.size();
    size_t limit=mode==L"fast"?512:mode==L"standard"?4096:found;
    auto ids=shortlist(tags,limit,[&](auto i,auto j){return tags[i].frequency>tags[j].frequency;});
    std::vector<Tag> chosen;
    for(auto i:ids)chosen.push_back(std::move(tags[i]));
    tags=std::move(chosen);
    for(size_t i=0;i<ids.size();++i)ids[i]=i;
    ModelCache cache[2];
    std::array<double,4> totals{};
    size_t reused[2]{},referenceCount=0;
    auto run=[&](bool unet){
        std::vector<size_t> missing[2];
        Estimate eta;
        eta.rate=unet?0.060:0.003;
        eta.load=unet?15:10;
        eta.clip=!unet;
        for(int m=0;m<count;++m){
            if(!unet){cache[m].open(model[m]);cache[m].writeback=!current;}
            for(auto i:ids){
                auto& s=cache[m].rows[tags[i].name];
                if(current||!(unet?s.tested&&s.offset!=noDirection:s.encoded))missing[m].push_back(i);
            }
            eta.total+=missing[m].size();
            eta.blocks+=!missing[m].empty();
            if(unet)reused[m]=ids.size()-missing[m].size();
            else if(current)eta.following=ids.size()*0.060+15;
            else if(mode==L"all"){
                size_t remaining=0;
                for(auto i:ids)if(cache[m].rows.at(tags[i].name).offset==noDirection)++remaining;
                if(remaining)eta.following+=remaining*0.060+15;
            }
        }
        for(int m=0;m<count;++m){
            auto& todo=missing[m];
            if(!todo.empty() && !measure(model[m],tags,todo,unet,m,report,cache[m],eta)){
                // Insufficient VRAM for simultaneous CLIP and UNet residency.
                constexpr size_t block=1024;
                eta.blocks+=(todo.size()-1)/block;
                for(size_t i=0;i<todo.size();i+=block){
                    std::vector<size_t> batch(todo.begin()+i,todo.begin()+std::min(todo.size(),i+block));
                    measure(model[m],tags,batch,unet,m,report,cache[m],eta);
                }
            }
            std::vector<double> values(unet?4*ids.size():0);
            for(size_t i=0;i<ids.size();++i){
                auto& tag=tags[ids[i]];
                auto& s=cache[m].rows.at(tag.name);
                if(unet)for(int k=0;k<4;++k)values[k*ids.size()+i]=s.rms[k];
                else tag.clip[m]=s.clip;
            }
            if(unet&&current){
                // Normalize against all available model measurements, not just a small prompt.
                totals.fill(0);
                size_t samples=0;
                for(auto& [name,sample]:cache[m].rows)if(sample.tested){
                    for(int k=0;k<4;k++)totals[k]+=sample.rms[k];
                    ++samples;
                }
                referenceCount=samples;
                for(auto i:ids){
                    auto& tag=tags[i];tag.tested=true;tag.rms[m]=cache[m].rows.at(tag.name).rms;
                    for(int k=0;k<4;k++)if(totals[k]>0)tag.score[m]+=25*tag.rms[m][k]*samples/totals[k];
                }
            }else if(unet)normalize(tags,ids,m,values);
        }
    };
    if(inspect){
        auto& c=cache[0];c.open(model[0]);c.writeback=buildVectors;
        c.inspectKey=tags.front().name;
        if(buildVectors){
            c.saveQuery=c.rows.contains(c.inspectKey)&&c.rows.at(c.inspectKey).tested&&c.rows.at(c.inspectKey).offset==noDirection;
            for(const auto& [name,s]:c.rows)if(s.tested&&s.offset==noDirection&&name!=c.inspectKey){
                ids.push_back(tags.size());
                Tag tag;tag.name=name;tags.push_back(std::move(tag));
            }
            if(fs::space(folder()).available<(ids.size()-1+c.saveQuery)*sizeof(Direction))
                throw Text(L"반응 벡터를 저장할 디스크 공간이 부족합니다.");
        }
    }
    else run(false);
    auto clipEnd=Clock::now();
    auto priority=[&](size_t i){return std::max(tags[i].clip[0],tags[i].clip[1]);};
    if(!current && mode!=L"all")ids=shortlist(tags,mode==L"fast"?96:mode==L"standard"?384:1024,[&](auto i,auto j){return priority(i)>priority(j);});
    run(true);
    if(inspect){
        checkCancel();
        report(99,L"코사인 유사도 비교",L"네 조건의 UNet 출력 차이");
        return inspectResponse(cache[0],tags.front(),model[0],totals,referenceCount);
    }
    auto end=Clock::now();
    auto seconds=[](auto a,auto b){return std::chrono::duration<double>(b-a).count();};
    report(99,L"결과 저장",L"CSV · JSON");
    Text id=newId();
    std::stable_sort(tags.begin(),tags.end(),[](auto& a,auto& b){return a.score[0]>b.score[0];});
    std::ofstream j(folder()/L"result.tmp",std::ios::binary),f(folder()/L"table.tmp",std::ios::binary);
    j<<std::setprecision(8)<<"{\"id\":"<<json(utf8(id))<<",\"model\":"<<json(utf8(model[0]))<<",\"other\":"<<json(utf8(model[1]))
        <<",\"referenceCount\":"<<referenceCount<<",\"cacheVersion\":1,\"mode\":"<<json(utf8(mode))<<",\"category\":"<<json(utf8(category))<<",\"filter\":"<<json(utf8(filter))
        <<",\"reusedA\":"<<reused[0]<<",\"reusedB\":"<<reused[1]<<",\"matched\":"<<found<<",\"tested\":"<<ids.size()<<",\"seconds\":"<<seconds(start,end)
        <<",\"clipSeconds\":"<<seconds(start,clipEnd)<<",\"unetSeconds\":"<<seconds(clipEnd,end)<<",\"rows\":[";
    f<<std::setprecision(12)<<"\xef\xbb\xbf" "tag,group,source_category,frequency,clip_A,clip_B,score_A,score_B,group_A,group_B,diff_A_B,common,rms_A1,rms_A2,rms_A3,rms_A4,rms_B1,rms_B2,rms_B3,rms_B4,subgroup,korean\r\n";
    bool first=true;
    for(auto& t:tags) {
        if(!first)j<<',';
        first=false;
        j<<"{\"tag\":"<<json(t.name)<<",\"group\":"<<json(t.groupName)<<",\"sub\":"<<json(t.sub)<<",\"ko\":"<<json(t.ko)<<",\"source\":"<<t.category<<",\"freq\":"<<t.frequency;
        f<<csv(t.name)<<','<<t.groupName<<','<<t.category<<','<<t.frequency;
        auto value=[&](const char* key,double d,bool present){
            f<<',';
            if(present){j<<",\""<<key<<"\":"<<d;f<<d;}
        };
        value("ca",t.clip[0],true);value("cb",t.clip[1],count==2);
        value("a",t.score[0],t.tested);value("b",t.score[1],t.tested && count==2);
        value("ga",t.relative[0],t.tested&&!current);value("gb",t.relative[1],t.tested && count==2);
        value("delta",t.score[0]-t.score[1],t.tested && count==2);
        value("common",std::min(t.score[0],t.score[1]),t.tested && count==2);
        for(int m=0;m<2;++m)for(auto x:t.rms[m]) {f<<',';if(t.tested && m<count) f<<x;}
        f<<','<<csv(t.sub)<<','<<csv(t.ko)<<"\r\n";j<<'}';
    }
    j<<"]}";j.close();f.close();
    if(!j || !f)throw Text(L"분석 파일을 저장할 수 없습니다.");
    checkCancel();
    fs::rename(folder()/L"table.tmp",folder()/(id+L".csv"));
    fs::rename(folder()/L"result.tmp",folder()/(id+L".json"));
    report(100,L"분석 완료",std::to_wstring(tags.size())+L"개 중 "+std::to_wstring(ids.size())+L"개 UNet 측정 · 재사용 "+std::to_wstring(reused[0]+reused[1])+L"개");
    return id;
}
