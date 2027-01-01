from pathlib import Path
exec(Path(__file__).with_name('selected.py').read_text())
sub('    void prioritize(){','public:\n    U option=0,ranks=0;\nprivate:\n    void prioritize(){')
sub('        if(mapped*4<jobs.size())return;', '        if(mapped*4<jobs.size())return;\n        ++ranks;')
sub('if(joinPrior && linked && !heavy)prioritize();','if(option && joinPrior && linked && !heavy)prioritize();')
main=driver(main).replace('decoder.option=arm;', 'decoder.option=arm;decoder.ranks=0;')
main=main.replace('links,saved,depth");','links,saved,depth,ranks");').replace(r'printf(",%u\n",depth);',r'printf(",%u,%u\n",depth,decoder.ranks);')
(dst/'auto.cpp').write_text(main)
