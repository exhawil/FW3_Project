from pathlib import Path
exec(Path(__file__).with_name('tools.py').read_text())
patch('../../src/ast/duo-api.cpp','        if(tag!=fixedTag && tag!=fixedTag+1 && tag!=175)return 0;','''        if(tag==1){
            // stockProfile emits a single plain frame only below 4 KiB.
            if(mapped || cap>=4096 || ZSTD_findFrameCompressedSize(src+10,n-10)!=n-10)return 0;
        }else if(tag!=fixedTag && tag!=fixedTag+1 && tag!=175)return 0;''')
