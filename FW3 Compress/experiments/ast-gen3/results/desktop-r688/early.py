from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
sub('        size_t first=SIZE_MAX;', '        size_t first=SIZE_MAX,early=SIZE_MAX;')
sub('                        nodes[k].first=SIZE_MAX;', '                        nodes[k].first=nodes[k].early=SIZE_MAX;')
sub('    bool lend=false;', '''public:
    U option=0;
private:
    bool lend=false;
    void attach(size_t parent,size_t child,size_t lo,size_t hi,bool prior){
        auto& j=jobs[parent];
        auto& n=nodes[parent];
        bool early=joinPrior && (option & (prior?2:1)) && (linkedKind(j.wire()[11]) || pastKind(j.wire()[11]));
        if(early){
            for(U i=0;i<j.borrow.count;++i){
                auto b=j.borrow.spans[i];
                if(b.dst>=hi)break;
                if(b.dst+b.length>lo){early=false;break;}
            }
        }
        auto& head=early?n.early:n.first;
        edges.push_back({child,head});head=edges.size()-1;
    }''')
sub('                                edges.push_back({i,nodes[p].first});nodes[p].first=edges.size()-1;', '''                                attach(p,i,r.src>pos?r.src-pos:0,std::min<size_t>(r.src+r.length-pos,out.size()),true);''')
sub('''                    edges.push_back({i,nodes[parent].first});
                    nodes[parent].first=edges.size()-1;''','''                    attach(parent,i,span.src,span.src+span.length,false);''')
sub('            if(nodes[i].pending.fetch_sub(1,std::memory_order_acq_rel)!=1)return;', '''            if(!depth)for(auto k=nodes[i].early;k!=SIZE_MAX;k=edges[k].next)finish(edges[k].child,depth+1);
            if(nodes[i].pending.fetch_sub(1,std::memory_order_acq_rel)!=1)return;''')
sub('            if(lend && depth && nodes[i].first!=SIZE_MAX){','''            if(lend && depth && (nodes[i].first!=SIZE_MAX || ((option&4) && nodes[i].early!=SIZE_MAX))){''')
(dst/'early.cpp').write_text(driver(main))
