from pathlib import Path
s=Path('base.c').read_text()
s='#include <intrin.h>\nstatic unsigned long long phase[5], mark;\n__declspec(dllexport) void readStats(unsigned long long *p){for(int i=0;i<5;i++){p[i]=phase[i];phase[i]=0;}}\n#define TICK(i) do{unsigned long long t=__rdtsc();phase[i]+=t-mark;mark=t;}while(0)\n'+s
def put(key,expr):
 global s
 assert s.count(key)==1,key
 s=s.replace(key,expr+key)
put('ht_matchfinder_init(&c->p.f.ht_mf);','mark=__rdtsc();')
put('deflate_finish_block(c, os, in_block_begin,\n\t\t\t\t     in_next - in_block_begin,\n\t\t\t\t     c->p.f.sequences','TICK(0);')
put('deflate_flush_block(c, os, block_begin, block_length, sequences,','TICK(1);')
put('best_cost = MIN(dynamic_cost, MIN(static_cost, uncompressed_cost));','TICK(2);')
put('deflate_compute_full_len_codewords(c, codes);','TICK(3);')
put('os->bitbuf = bitbuf;','TICK(4);')
Path('vendor/libdeflate/lib/deflate_compress.c').write_text(s)