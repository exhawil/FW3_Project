from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
start=s.index('        for(;;){\n            if(end-cursor<12)')
stop=s.index('found:',start)
s=s[:start]+'''        // One bounds test per miss. No speculative pointer beyond the block.
        static_assert(trial==2);
        if(end-cursor<12)goto done;
        for(;;){
            if(attempt.template operator()<false,false>(cursor))break;
            U32 delta=step+(U32(cursor-anchor)>>7);
            if(delta>U32(end-cursor)-12)goto done;
            cursor+=delta;
        }
'''+s[stop:]
f.write_bytes(s.encode())
