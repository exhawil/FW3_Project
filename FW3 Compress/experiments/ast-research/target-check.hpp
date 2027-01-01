// Separate local inputs, never sent to the benchmark host.
static int targetCheck(int argc,char** argv){
    const bool extent=std::string_view(argv[1])=="--extent-check";
    const bool overlap=std::string_view(argv[1])=="--overlap-check";
    const std::array<unsigned,4> ids=overlap?std::array<unsigned,4>{573,584,588,596}:
        extent?std::array<unsigned,4>{548,567,572,573}:std::string_view(argv[1])=="--density-check"?
        std::array<unsigned,4>{420,534,548,550}:std::string_view(argv[1])=="--scan-check"?
        std::array<unsigned,4>{420,488,507,534}:std::array<unsigned,4>{420,466,485,486};
    Codec encoder;
    Codec decoder;
    puts("input,bytes,xxh3,trial,mode,packed,filtered,frames,enc_us,dec_us");
    for(int arg=2;arg<argc;++arg){
        std::ifstream file(argv[arg],std::ios::binary|std::ios::ate);
        expect(bool(file));
        auto n=size_t(file.tellg());
        expect(n>0 && n<=256u*1024*1024);
        std::vector<Byte> raw(n),restored(n);
        file.seekg(0);expect(bool(file.read((char*)raw.data(),n)));
        auto digest=XXH3_64bits(raw.data(),n);
        const size_t frames=(n+limit-1)/limit,capacity=limit+limit/8;
        std::vector<Byte> packed(frames*capacity);
        std::vector<size_t> lengths(frames);
        std::vector<Byte> reference;
        std::vector<size_t> sizes;
        for(int t=-1;t<8;++t)for(int j=0;j<4;++j){
            unsigned mode=ids[(t+1+j)%4];
            auto a=Clock::now();
            for(size_t i=0;i<frames;++i)
                lengths[i]=encoder.pack(mode,Input(raw).subspan(i*limit,std::min(limit,n-i*limit)),
                                        Output(packed).subspan(i*capacity,capacity));
            auto b=Clock::now();
            std::fill(restored.begin(),restored.end(),Byte(0xcd));
            auto c=Clock::now();
            for(size_t i=0;i<frames;++i)
                decoder.unpack(Input(packed).subspan(i*capacity,lengths[i]),
                               Output(restored).subspan(i*limit,std::min(limit,n-i*limit)),mode);
            auto d=Clock::now();
            expect(raw==restored);
            if(extent || (overlap && (mode==584 || mode==596))){
                if(t==-1 && j==(overlap?1:0)){reference=packed;sizes=lengths;}
                expect(sizes==lengths);
                for(size_t i=0;i<frames;++i)
                    expect(!std::memcmp(packed.data()+i*capacity,reference.data()+i*capacity,sizes[i]));
            }
            size_t count=0;
            for(size_t i=0;i<frames;++i)count+=packed[i*capacity]==243;
            printf("%d,%zu,%016llx,%d,%u,%zu,%zu,%zu,%.2f,%.2f\n",arg-2,n,
                   (unsigned long long)digest,t,mode,
                   std::accumulate(lengths.begin(),lengths.end(),size_t{}),count,frames,
                   std::chrono::duration<double,std::micro>(b-a).count(),
                   std::chrono::duration<double,std::micro>(d-c).count());
        }
        fflush(stdout);
    }
    return 0;
}
