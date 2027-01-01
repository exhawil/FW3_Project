/* Private one-shot frames only. Each sequence consumes at least 3 input bytes. */
__declspec(thread) unsigned borderMode;
__declspec(thread) BYTE borderSide[43696];
__declspec(thread) size_t borderCount;
static size_t borderCode(BYTE* dst,size_t cap,const void* raw,size_t len,void* ws,size_t size){
    HUF_CREATE_STATIC_CTABLE(table,255);
    HUF_repeat repeat=HUF_repeat_none;
    size_t bytes=0;
    RETURN_ERROR_IF(len>131072 || cap<6+len,dstSize_tooSmall,"border");
    if(len){
        bytes=HUF_compress4X_repeat(dst+6,cap-6,raw,len,255,11,ws,size,table,&repeat,0);
        FORWARD_IF_ERROR(bytes,"border");
        if(!bytes || bytes>=len){ZSTD_memcpy(dst+6,raw,len);bytes=len;}
    }
    MEM_writeLE24(dst,(U32)len);
    MEM_writeLE24(dst+3,(U32)bytes);
    return bytes+6;
}
