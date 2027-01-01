from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
    bool suffix(){
        return option && cursor.load(std::memory_order_relaxed)>=order.size()+((option-1)%3)*workers.size()/3;
    }''')
sub('                if(lend)while(helpCheck()){}','                if(lend && !suffix())while(helpCheck()){}')
sub('                if(lend)helpCheck();','                if(lend && !suffix())helpCheck();')
sub('            if(lend && depth && nodes[i].first!=SIZE_MAX){','''            if(lend && depth && (nodes[i].first!=SIZE_MAX || (option>=4 && suffix()))){''')
(dst/'tail.cpp').write_text(driver(main))
