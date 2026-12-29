#include "../Android/file_transfer.cpp"

extern "C" JNIEXPORT jboolean JNICALL Java_com_fw3_transfer_viewer_FileRetryTest_payloadNative(
        JNIEnv* env, jobject obj, jstring path, jlong size, jboolean receiving, jboolean sequential, jboolean folder) {
    noSeek = sequential;
    try {
        const auto chars = env->GetStringChars(path,nullptr);
        if (!chars) return false;
        const std::wstring name(reinterpret_cast<const wchar_t*>(chars),env->GetStringLength(path));
        env->ReleaseStringChars(path,chars);
        const int fd = _wopen(name.c_str(),_O_BINARY | (receiving ? _O_RDWR : _O_RDONLY));
        if (fd<0) invalid();
        struct Close { int fd; ~Close(){ _close(fd); } } close{fd};
        Transfer job(env,obj);
        Link link(env,obj);
        try {
            if(receiving) receive_payload(job,link,fd,size);
            else {
                struct stat stamp{};
                if(::fstat(fd,&stamp)) invalid();
                send_payload(job,link,fd,size,folder ? SourceCheck{nullptr,0} : SourceCheck{&stamp});
            }
        } catch(const IoFailure&) {
            if (!job.retry(0)) throw;
            return false;
        }
        return true;
    } catch(const std::exception& e) {
        if(!env->ExceptionCheck()) env->ThrowNew(env->FindClass("java/lang/RuntimeException"),e.what());
        return false;
    }
}
