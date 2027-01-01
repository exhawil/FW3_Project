from pathlib import Path
import sys,subprocess
lab=Path(__file__).resolve().parent
out=Path(sys.argv[1])
subprocess.run([sys.executable,'-X','utf8',str(lab/'preview.py'),str(out)],check=True)
def edit(f,a,b):
    path=out/f
    s=path.read_text()
    assert s.count(a)==1,a
    path.write_text(s.replace(a,b))
edit('archive.cpp','start>=last && last && tail<=(48u<<20)','start>last && last && tail<=(32u<<20)')
edit('archive.cpp','arm==163?4u:arm==164?8u:16u','arm==166?4u:arm==167?8u:4u')
edit('archive.cpp','if(arm>=160 && ahead.size()>=64)launch();','if(arm>=160 && peek)launch();')
edit('archive.cpp','if(arm<160 && sent==data.size()', 'if(!opening.valid() && sent==data.size()')
edit('main.cpp','    if(reserved)file.h=exchange(reserved->h,INVALID_HANDLE_VALUE);','''    if(filled && (!reserved || reserved->h==INVALID_HANDLE_VALUE))fail("Missing reserved output");
    if(reserved)file.h=exchange(reserved->h,INVALID_HANDLE_VALUE);''')
edit('ast_commands.h','\n        temp.emplace(path,&file);','''\n        temp.emplace(path,&file);
        if(size>=(16ull<<20) && size<=(256ull<<20)){
            const auto arm=std::getenv("AST_TRIAL");
            if(arm && std::atoi(arm)==168){
                FILE_ALLOCATION_INFO alloc{};alloc.AllocationSize.QuadPart=size;
                SetFileInformationByHandle(file.h,FileAllocationInfo,&alloc,sizeof(alloc));
            }
        }''')
edit('archive.cpp','auto done=us();','auto done=us();')
