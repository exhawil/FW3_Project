#include "../Android/file_transfer.cpp"

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_FolderWindowTest_transfer(
    JNIEnv* env, jobject socket, jint count) {
    try {
        using namespace fw3::android;
        Link link(env, socket);
        Transfer job(env,socket);
        auto parts=job.receive_folder(bytes("tree"),bytes("hash"),bytes("list"),count,"peer");
        receive_folder_files(link,parts,count,[&](int i,bool announced){
            if(!announced)link.send(number(i+1));
            link.file_timeout(20000);
        });
        link.file_timeout(8000);
        link.file_timeout(8000);
        link.file_timeout(20000);
    } catch (const std::exception& error) {
        if (!env->ExceptionCheck()) env->ThrowNew(env->FindClass("java/lang/RuntimeException"),error.what());
    }
}

extern "C" JNIEXPORT void JNICALL Java_com_fw3_transfer_viewer_FolderWindowTest_payload(
    JNIEnv* env, jobject socket, jint count, jstring path) {
    try {
        Link link(env,socket);
        Transfer job(env,socket);
        auto parts=job.receive_folder(bytes("tree"),bytes("hash"),bytes("list"),count,"peer");
        auto chars=env->GetStringChars(path,nullptr);
        if(!chars)return;
        std::wstring root(reinterpret_cast<const wchar_t*>(chars),env->GetStringLength(path));
        env->ReleaseStringChars(path,chars);
        receive_folder_files(link,parts,count,[&](int i,bool announced){
            auto name=root+L"\\"+std::to_wstring(i)+L".part";
            int fd=_wopen(name.c_str(),_O_BINARY|_O_RDWR|(announced?_O_CREAT|_O_EXCL:0),_S_IREAD|_S_IWRITE);
            if(fd<0)invalid();
            struct Close { int file; ~Close(){_close(file);} } close{fd};
            receive_payload(job,link,fd,4,announced);
        });
    } catch(const std::exception& error) {
        if(!env->ExceptionCheck())env->ThrowNew(env->FindClass("java/lang/RuntimeException"),error.what());
    }
}
