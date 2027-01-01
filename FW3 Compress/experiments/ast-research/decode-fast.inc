/* The common case consumes one reservoir. Preserve the native path for
   the final sequence and any packet spanning a refill. No format change. */
#ifndef AST_FIXED_LOOP
static __declspec(thread) unsigned activeLoop;
__declspec(dllexport) void setLoop(unsigned mode){activeLoop=mode;}
#else
#define activeLoop AST_FIXED_LOOP
#endif

FORCE_INLINE_TEMPLATE seq_t astRead(seqState_t* s,ZSTD_longOffset_e wide,int last,unsigned mode){
    const ZSTD_seqSymbol ll=s->stateLL.table[s->stateLL.state];
    const ZSTD_seqSymbol ml=s->stateML.table[s->stateML.state];
    const ZSTD_seqSymbol of=s->stateOffb.table[s->stateOffb.state];
    BIT_DStream_t* const stream=&s->DStream;
    U32 const ol=of.nbAdditionalBits,mm=ml.nbAdditionalBits,li=ll.nbAdditionalBits;
    U32 const extra=ol+mm+li;
    U32 const state=ll.nbBits+ml.nbBits+of.nbBits;
    U32 const count=extra+state;
    seq_t out;
    size_t low;
    if(UNLIKELY(!MEM_64bits() || last || ((mode==1 || mode==10 || mode==13) ? extra>=31 :
               stream->bitsConsumed+count>64)))
        return ZSTD_decodeSequence(s,wide,last);
    if(mode==5 || mode==11){
        U32 const end=64-stream->bitsConsumed;
        U64 const word=stream->bitContainer;
        U32 const split=end-extra;
        low=BIT_getMiddleBits(word,end-ol,ol);
        out.matchLength=ml.baseValue+BIT_getMiddleBits(word,split+li,mm);
        out.litLength=ll.baseValue+BIT_getMiddleBits(word,split,li);
        s->stateLL.state=ll.nextState+BIT_getMiddleBits(word,split-ll.nbBits,ll.nbBits);
        s->stateML.state=ml.nextState+BIT_getMiddleBits(word,split-state+of.nbBits,ml.nbBits);
        s->stateOffb.state=of.nextState+BIT_getMiddleBits(word,split-state,of.nbBits);
        stream->bitsConsumed+=count;
    }else{
        low=BIT_readBits(stream,ol);
        out.matchLength=ml.baseValue+BIT_readBits(stream,mm);
        out.litLength=ll.baseValue+BIT_readBits(stream,li);
        if(mode==3 || mode==9 || mode==13 || mode==16){
            U32 const all=(U32)BIT_readBits(stream,state);
            s->stateOffb.state=of.nextState+(all&((1u<<of.nbBits)-1));
            s->stateML.state=ml.nextState+((all>>of.nbBits)&((1u<<ml.nbBits)-1));
            s->stateLL.state=ll.nextState+(all>>(of.nbBits+ml.nbBits));
        }else{
            s->stateLL.state=ll.nextState+BIT_readBits(stream,ll.nbBits);
            s->stateML.state=ml.nextState+BIT_readBits(stream,ml.nbBits);
            s->stateOffb.state=of.nextState+BIT_readBits(stream,of.nbBits);
        }
    }
    BIT_reloadDStream(stream);
    {
        size_t const a=s->prevOffset[0],b=s->prevOffset[1],c=s->prevOffset[2];
        size_t const value=of.baseValue+low;
        U32 const empty=ll.baseValue==0;
        if(mode==12 || mode==13){
            size_t const recent=value+empty;
            size_t const which=ol>1?4:recent;
            size_t const minus=a==1?(size_t)-1:a-1;
            s->prevOffset[2]=which>=2?b:c;
            s->prevOffset[1]=which?a:b;
            out.offset=which==4?value:which==3?minus:which==2?c:which==1?b:a;
        }else if(mode==14 || mode==16){
            /* Resolve the common rep0 swap directly. Only a one-bit
               offset can reference the third distance or subtract one. */
            size_t const useOld=ol==0;
            size_t const prior=empty?b:a;
            size_t const which=value+empty;
            size_t const minus=a==1?(size_t)-1:a-1;
            out.offset=useOld?prior:ol>1?value:which==1?b:which==2?c:minus;
            s->prevOffset[2]=(useOld || (ol==1 && which==1))?c:b;
            s->prevOffset[1]=useOld && !empty?b:a;
        }else if(mode==15){
            if(UNLIKELY(ol==1)){
                size_t const which=value+empty;
                size_t const d=which==3?a-1:which==2?c:b;
                if(which!=1)s->prevOffset[2]=b;
                s->prevOffset[1]=a;
                out.offset=d?d:(size_t)-1;
            }else{
                s->prevOffset[2]=ol?b:c;
                s->prevOffset[1]=(ol || empty)?a:b;
                out.offset=ol?value:empty?b:a;
            }
        }else if(mode==4 || mode>=9){
            size_t const which=value+empty;
            size_t const minus=a==1?(size_t)-1:a-1;
            size_t const recent=which==3?minus:which==2?c:which==1?b:a;
            s->prevOffset[2]=(ol>1 || which>=2)?b:c;
            s->prevOffset[1]=(ol>1 || which!=0)?a:b;
            out.offset=ol>1?value:recent;
        }else if(ol>1){
            s->prevOffset[2]=b;
            s->prevOffset[1]=a;
            out.offset=value;
        }else if(ol==0){
            s->prevOffset[1]=empty?a:b;
            out.offset=empty?b:a;
        }else{
            size_t const which=value+empty;
            size_t const d=which==3?a-1:which==2?c:b;
            if(which!=1)s->prevOffset[2]=b;
            s->prevOffset[1]=a;
            out.offset=d?d:(size_t)-1;
        }
        s->prevOffset[0]=out.offset;
    }
    return out;
}
