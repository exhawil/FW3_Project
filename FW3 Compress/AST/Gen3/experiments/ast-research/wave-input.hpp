#pragma once
static void load(Bytes& data,const fs::path& base,bool mixed){
    static constexpr const char* dirs[]={"01-easy","02-medium","03-hard","04-random"};
    if(!mixed){
        size_t filled=0;
        for(unsigned i=0;filled<data.size();++i){
            char name[32];std::snprintf(name,sizeof(name),"%04u.bin",i);
            std::ifstream file(base/dirs[1]/name,std::ios::binary|std::ios::ate);
            check(bool(file));
            auto bytes=std::min(data.size()-filled,size_t(file.tellg()));
            file.seekg(0);check(bool(file.read(data.data()+filled,bytes)));filled+=bytes;
        }
        return;
    }
    // Interleave 17 complete frames per group, spaced across the first
    // four large files. No file names or group labels enter scheduling.
    for(size_t i=0;i<data.size()/block;++i){
        unsigned j=unsigned(i/3);
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",j%4);
        std::ifstream file(base/dirs[i%3]/name,std::ios::binary|std::ios::ate);
        check(bool(file));size_t total=size_t(file.tellg());check(total>=block);
        file.seekg((total-block)*(j/4)/4);
        check(bool(file.read(data.data()+i*block,block)));
    }
}
