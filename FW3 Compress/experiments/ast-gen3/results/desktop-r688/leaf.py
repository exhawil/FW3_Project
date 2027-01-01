from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
s=(dst/'schedule.hpp').read_text()
body=s[s.index('            for(U k=0;k<j.borrow.count;++k){'):s.index('            if(lend && depth && nodes[i].first!=SIZE_MAX){')]
sub(body,'''            if(lend && depth && nodes[i].first==SIZE_MAX && option && (option<4 || cursor.load(std::memory_order_relaxed)>=order.size())){
                U action=(option-1)%3;
                bool move=action==0 || (action==2 && j.borrow.length>=131072);
                if(!move)splice(i,prior);
                post(i,move);
                return;
            }
            splice(i,prior);
''')
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
    void splice(size_t i,bool prior){
        auto& j=jobs[i];
'''+body+'''    }
    void post(size_t i,bool move){
        auto k=posted.fetch_add(1,std::memory_order_relaxed);
        need(k<jobs.size());
        checks[k].store(U(i+1)+(move?U(maxJoinedJobs):0),std::memory_order_release);
    }
    void claim(U slot){
        if(slot>maxJoinedJobs){
            slot-=U(maxJoinedJobs);
            need(slot<=jobs.size());
            splice(slot-1,pastKind(jobs[slot-1].wire()[11]));
        }
        verifyFrame(slot-1);
    }''')
sub('''                auto at=posted.fetch_add(1,std::memory_order_relaxed);
                need(at<jobs.size());
                checks[at].store(U(i+1),std::memory_order_release);''','''                post(i,false);''')
sub('                verifyFrame(slot-1);\n                return true;','                claim(slot);\n                return true;')
sub('''                need(slot && slot<=jobs.size());
                verifyFrame(slot-1);''','''                need(slot && slot<=maxJoinedJobs*2);
                claim(slot);''')
(dst/'leaf.cpp').write_text(driver(main))
