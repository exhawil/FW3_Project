    // For k positions a result holds k keep bits then two spill bits.
    // Start with the empty suffix for each possible incoming overlap.
    // Prepend a position, leaving shorter suffixes intact until read.
    Transition(){
        bits[0]=(1u<<10)|(2u<<20);
        for(U n=1;n<65536;n*=4){
            for(U j=n;j--;){
                U prev=bits[j];
                U a=prev&1023,b=(prev>>10)&1023,c=prev>>20;
                U common=(a<<11)|(b<<21)|1;
                bits[4*j+3]=common|(c<<1);
                bits[4*j+2]=bits[4*j+1]=common|(b<<1);
                bits[4*j]=common|(a<<1);
            }
        }
    }
