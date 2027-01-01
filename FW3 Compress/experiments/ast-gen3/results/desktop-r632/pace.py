from pathlib import Path
exec(Path(__file__).with_name('tools.py').read_text())
# Dense probes through 512 unmatched bytes. Keep the long-run bound.
patch('scout.inc','auto delta=step+size_t(cursor-anchor)/128;', '''auto delta=step+size_t(cursor-anchor)/512;''')
patch('scout.inc','''        for(;;){
            if(end-cursor<12)goto done;
            if(attempt.template operator()<false,trial==4 || trial==6 || trial==7>(cursor))break;''','''        static_assert(trial==2);
        if(end-cursor<12)goto done;
        for(;;){
            if(attempt.template operator()<false,trial==4 || trial==6 || trial==7>(cursor))break;''')
patch('scout.inc','''            if(delta>size_t(end-cursor))goto done;
            cursor+=delta;''','''            // The next probe needs twelve readable bytes. Merge the
            // cursor and tail checks before forming a new pointer.
            if(delta+12>size_t(end-cursor))goto done;
            cursor+=delta;''')
