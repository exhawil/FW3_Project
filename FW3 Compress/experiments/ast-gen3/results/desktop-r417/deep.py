from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('window.hpp','depth<=4','depth<=8')
patch('window.hpp','batches[4];Counts part[4];','batches[8];Counts part[8];')
patch('window.hpp','View slices[4];','View slices[8];')
patch('window.hpp','need(count<4)','need(count<8)')
patch('window.hpp','tasks[3];','tasks[7];')
patch('window.hpp','slots*4> storage;', 'slots*8> storage;')
main=main.replace('auto stats=depth?windowPack(src,dst,team,depth,depth==4 && width>=20)', '''auto rank=depth==4 && width>=20;
        unsigned span=!arm?depth:arm==1?8:arm==2?6:arm==3?5:arm==4?3:arm==5?8:4;
        if(arm==5 || arm==6)rank=true;
        auto stats=depth?windowPack(src,dst,team,span,rank)''')
(dst/'deep.cpp').write_text(main)
