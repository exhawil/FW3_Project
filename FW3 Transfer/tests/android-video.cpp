#include <jni.h>
#include "../Android/video_burst.hpp"

extern "C" JNIEXPORT jint JNICALL Java_com_fw3_transfer_viewer_VideoSocketTest_receive(
    JNIEnv* env, jclass, jobject lane, jlong frame, jbyteArray result, jint slots) {
    namespace wire = fw3::transfer::remote::video_datagram;
    fw3::android::VideoBurst burst;
    if (slots < 1 || slots > 8) return -1;
    auto output = env->NewDirectByteBuffer(burst.bytes.data(), slots * burst.stride);
    auto read = env->GetMethodID(env->GetObjectClass(lane), "readBurst", "(Ljava/nio/ByteBuffer;I)I");
    if (!output || !read) return -2;
    auto size = env->GetArrayLength(result);
    int offset = 0, calls = 0;
    while (offset < size) {
        auto count = env->CallIntMethod(lane, read, output, 1500);
        if (env->ExceptionCheck() || count <= 0) return -3;
        ++calls;
        bool stopped = false;
        try {
            burst.visit(count, [&](auto h, auto data) {
                if (h.frame != frame || stopped) throw 1;
                if (h.kind == wire::Kind::checkpoint && data.empty()) { stopped = true; return; }
                if (h.kind != wire::Kind::data || h.size != size || h.index * wire::fragmentSize != offset ||
                    data.size() != std::min<std::size_t>(size - offset, wire::fragmentSize)) throw 2;
                env->SetByteArrayRegion(result, offset, static_cast<jsize>(data.size()),
                                        reinterpret_cast<const jbyte*>(data.data()));
                offset += static_cast<int>(data.size());
            });
        } catch (...) { return -4; }
        if (stopped) return 0;
    }
    return calls;
}
