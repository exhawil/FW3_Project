from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:3])
dst.mkdir()
def stage(file,old,new):
    s=(src/file).read_text(encoding='utf8')
    assert s.count(old)==1,old
    (dst/file).write_bytes(s.replace(old,new).encode())
stage('main.cpp','    void issue(View x){','''    bool allocation=true;
    void reserveGroup(size_t size){
        if(!uncached || !allocation || size<4*chunk)return;
        if(bytes>uint64_t(INT64_MAX)-size-block)return;
        FILE_ALLOCATION_INFO info{};
        info.AllocationSize.QuadPart=(bytes+size+block-1)&~uint64_t(block-1);
        allocation=SetFileInformationByHandle(h,FileAllocationInfo,&info,sizeof(info))!=0;
    }
    void issue(View x){''')
stage('stream.hpp','        dst.write({info.data(),12+4*batch.count});','''        if constexpr(requires{dst.reserveGroup(size_t{});}){
            size_t length=12+4*batch.count;
            for(const auto& job:batch.jobs)length+=job.length;
            dst.reserveGroup(length);
        }
        dst.write({info.data(),12+4*batch.count});''')
