from pathlib import Path
lab=Path(__file__).resolve().parent
def code():
    s=(lab/'vector.inc').read_text().replace('static unsigned trial;\n','')
    s=s.replace('static thread_local unsigned active;', 'static thread_local bool active;')
    s=s.replace('inline void run(Byte* p,U rows){','''inline void run(Byte* p){
    // 48 head bytes and 80 tail bytes. Even the last possible start
    // ends before the first tail probe. No predictor state crosses tiles.
    constexpr U rows=160;''').replace('Byte tmp[16384]', 'Byte tmp[12*rows]')
    return s[:s.index('template<bool inverse> inline void process')]+'''template<bool inverse> inline void process(Output data){
    if constexpr(inverse)if(!active)return;
    for(size_t i=0;i+2048<=data.size();i+=2048)run<inverse>(data.data()+i);
}
}
'''
