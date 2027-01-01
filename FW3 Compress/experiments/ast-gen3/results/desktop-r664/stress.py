from pathlib import Path
exec(Path(__file__).with_name('guard.py').read_text())
patch('schedule.hpp','        lend=linked && joinPrior;', '''        lend=linked && joinPrior;
        if(lend)std::reverse(order.begin(),order.end());''')
patch('schedule.hpp','    void verifyFrame(size_t i){','''public:
    std::atomic<U> failedHelp{0},visits{0};
private:
    void verifyFrame(size_t i){''')
patch('schedule.hpp','                verifyFrame(slot-1);\n                return true;','''                visits.fetch_add(1);
                try{verifyFrame(slot-1);}catch(...){failedHelp.fetch_add(1);throw;}
                return true;''')
s=(dst/'guard.cpp').read_text()
s=s.replace('U pass=0,reject=0;', 'U pass=0,reject=0,seen=0,fail=0;')
s=s.replace('for(U width:{1,2,8,20})','for(U width:{2,8,20})').replace('for(bool alias:{false,true})','for(bool alias:{false})')
s=s.replace('{0,1,2,3,4,5,6,7,8,9,0}', '{0,8,0,8,0,8,0}')
s=s[:s.index('    }\n    printf("passed')]+r'''        seen+=pool.visits.load();fail+=pool.failedHelp.load();
    }
    need(fail && seen>fail);
    printf("passed,rejected,helped,caught\n%u,%u,%u,%u\n",pass,reject,seen,fail);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
'''
(dst/'stress.cpp').write_text(s)
