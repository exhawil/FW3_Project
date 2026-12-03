#pragma once

// Bucket by observed byte distribution. For OpenType fonts the table directory
// gives a stronger family signature than the distribution of the font header.
static unsigned solid_bucket(const fs::path& path) {
    Handle file;
    file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file.h==INVALID_HANDLE_VALUE)fail("Cannot sample 7z input");
    unsigned char sample[4096];DWORD read=0;
    if(!ReadFile(file.h,sample,sizeof(sample),&read,nullptr))fail("Cannot sample 7z input");
    if(read>=12 && (!memcmp(sample,"OTTO",4) || !memcmp(sample,"\0\1\0\0",4))) {
        unsigned tables=(unsigned(sample[4])<<8)|sample[5];
        if(tables>0 && tables<=(read-12)/16) {
            for(unsigned i=0;i<tables;i++) {
                const auto* tag=sample+12+16*i;
                if(!memcmp(tag,"glyf",4))return 8;
                if(!memcmp(tag,"CFF ",4) || !memcmp(tag,"CFF2",4))return 9;
            }
        }
    }
    if(read<4)return 0;
    unsigned zeros=0,text=0,distinct=0;bool seen[256]{};
    for(DWORD i=0;i<read;i++) {
        unsigned c=sample[i];zeros+=c==0;text+=(c>=32 && c<127) || c==9 || c==10 || c==13;
        if(!seen[c]){seen[c]=true;++distinct;}
    }
    if(zeros>read/4)return 1;
    if(text>read*9/10)return 2;
    return distinct<64?3:distinct<192?4:5;
}

