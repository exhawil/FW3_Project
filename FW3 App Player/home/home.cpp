#include <android/native_activity.h>
#include <android/configuration.h>
#include <algorithm>
#include <cstdio>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace {
struct Env {
    JNIEnv* j;
    jstring str(const char* s){return j->NewStringUTF(s);}
    jmethodID method(jobject obj,const char* name,const char* sig){
        return j->GetMethodID(j->GetObjectClass(obj),name,sig);
    }
    template<class... Args> jobject get(jobject obj,const char* name,const char* sig,Args... args){
        return j->CallObjectMethod(obj,method(obj,name,sig),args...);
    }
    template<class... Args> void call(jobject obj,const char* name,const char* sig,Args... args){
        j->CallVoidMethod(obj,method(obj,name,sig),args...);
    }
    template<class... Args> jobject invoke(const char* cls,const char* name,const char* sig,Args... args){
        auto c=j->FindClass(cls);
        return j->CallStaticObjectMethod(c,j->GetStaticMethodID(c,name,sig),args...);
    }
};

int resource(Env e,jobject activity,const char* type,const char* name){
    auto res=e.get(activity,"getResources","()Landroid/content/res/Resources;");
    return e.j->CallIntMethod(res,e.method(res,"getIdentifier","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I"),
        e.str(name),e.str(type),e.str("com.fw3.home"));
}
jclass homeFrame(Env e,jobject activity){
    auto loader=e.get(activity,"getClassLoader","()Ljava/lang/ClassLoader;");
    return static_cast<jclass>(e.get(loader,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;",
        e.str("com.fw3.home.HomeFrame")));
}

void persistLabels(std::string path,std::string labels){
    static std::mutex mutex;
    static std::atomic_uint revision{};
    const unsigned current=++revision;
    std::thread([path=std::move(path),labels=std::move(labels),current]{
        std::lock_guard lock(mutex);
        if(current!=revision)return;
        if(auto existing=fopen(path.c_str(),"rb")){
            std::string old;
            char chunk[4096];
            for(size_t count;(count=fread(chunk,1,sizeof chunk,existing));){
                old.append(chunk,count);
                if(old.size()>labels.size())break;
            }
            const bool readOk=!ferror(existing);
            fclose(existing);
            if(readOk&&old==labels)return;
        }
        const auto temp=path+".tmp";
        if(auto file=fopen(temp.c_str(),"wb")){
            const bool written=fwrite(labels.data(),1,labels.size(),file)==labels.size();
            const bool closed=fclose(file)==0;
            if(!written||!closed||current!=revision||rename(temp.c_str(),path.c_str())!=0)
                remove(temp.c_str());
        }
    }).detach();
}

// Use the system launcher catalog, including localized labels and actual icons.
void refreshCatalog(JNIEnv* j,jobject a){
    if(j->PushLocalFrame(96)<0)return;
    Env e{j};
    auto package=e.str("com.fw3.home");
    auto res=e.get(a,"getResources","()Landroid/content/res/Resources;");
    auto icon=resource(e,a,"layout","icon"),button=resource(e,a,"id","launch");
    auto grid=e.get(a,"findViewById","(I)Landroid/view/View;",resource(e,a,"id","apps"));
    if(!grid){j->PopLocalFrame(nullptr);return;}
    auto config=e.get(res,"getConfiguration","()Landroid/content/res/Configuration;");
    auto configClass=j->GetObjectClass(config);
    int size=std::max(1,j->GetIntField(config,j->GetFieldID(configClass,"densityDpi","I"))*52/160);
    int cols=std::max(1,(j->GetIntField(config,j->GetFieldID(configClass,"screenWidthDp","I"))-48)/108);
    e.call(grid,"setColumnCount","(I)V",cols);

    auto launcher=e.get(a,"getSystemService","(Ljava/lang/String;)Ljava/lang/Object;",e.str("launcherapps"));
    auto user=e.invoke("android/os/Process","myUserHandle","()Landroid/os/UserHandle;");
    auto list=e.get(launcher,"getActivityList","(Ljava/lang/String;Landroid/os/UserHandle;)Ljava/util/List;",nullptr,user);
    if(!list){j->PopLocalFrame(nullptr);return;}
    e.call(grid,"removeAllViews","()V");
    int n=j->CallIntMethod(list,e.method(list,"size","()I"));
    auto rv=j->FindClass("android/widget/RemoteViews");
    auto ctor=j->GetMethodID(rv,"<init>","(Ljava/lang/String;I)V");
    // Only launcher labels, never app data. The Windows picker checks package
    // names against the current Android package manager before using labels.
    char path[512]{};
    auto dir=e.get(a,"getExternalFilesDir","(Ljava/lang/String;)Ljava/io/File;",nullptr);
    if(dir){
        auto name=(jstring)e.get(dir,"getAbsolutePath","()Ljava/lang/String;");
        auto p=j->GetStringUTFChars(name,nullptr);
        snprintf(path,sizeof(path),"%s/labels.tsv",p);
        j->ReleaseStringUTFChars(name,p);
    }
    std::string labels;
    for(int i=0;i<n;i++){
        if(j->PushLocalFrame(64)<0)break;
        auto info=e.get(list,"get","(I)Ljava/lang/Object;",i);
        auto component=e.get(info,"getComponentName","()Landroid/content/ComponentName;");
        auto intent=e.invoke("android/content/Intent","makeMainActivity","(Landroid/content/ComponentName;)Landroid/content/Intent;",component);
        auto action=e.invoke("android/app/PendingIntent","getActivity",
            "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;",a,0,intent,0x04000000);
        auto view=j->NewObject(rv,ctor,package,icon);
        e.call(view,"setOnClickPendingIntent","(ILandroid/app/PendingIntent;)V",button,action);
        auto tile=e.get(view,"apply","(Landroid/content/Context;Landroid/view/ViewGroup;)Landroid/view/View;",a,grid);
        auto label=e.get(info,"getLabel","()Ljava/lang/CharSequence;");
        if(*path&&label){
            auto pkg=(jstring)e.get(component,"getPackageName","()Ljava/lang/String;");
            auto name=(jstring)e.get(label,"toString","()Ljava/lang/String;");
            auto p=j->GetStringUTFChars(pkg,nullptr);
            auto text=j->GetStringUTFChars(name,nullptr);
            if(p&&text){
                labels+=p;
                labels+='\t';
                labels.append(text,strcspn(text,"\t\r\n"));
                labels+='\n';
            }
            if(text)j->ReleaseStringUTFChars(name,text);
            if(p)j->ReleaseStringUTFChars(pkg,p);
        }
        auto drawable=e.get(info,"getIcon","(I)Landroid/graphics/drawable/Drawable;",0);
        if(drawable){
            e.call(drawable,"setBounds","(IIII)V",0,0,size,size);
            e.call(tile,"setCompoundDrawables","(Landroid/graphics/drawable/Drawable;Landroid/graphics/drawable/Drawable;Landroid/graphics/drawable/Drawable;Landroid/graphics/drawable/Drawable;)V",nullptr,drawable,nullptr,nullptr);
        }
        e.call(tile,"setText","(Ljava/lang/CharSequence;)V",label);
        e.call(grid,"addView","(Landroid/view/View;)V",tile);
        j->PopLocalFrame(nullptr);
    }
    if(*path)persistLabels(path,std::move(labels));
    j->PopLocalFrame(nullptr);
}
}
extern "C" JNIEXPORT void JNICALL Java_com_fw3_home_HomeFrame_refreshCatalog(
    JNIEnv* j,jclass,jobject activity){
    refreshCatalog(j,activity);
}
extern "C" __attribute__((visibility("default"))) void ANativeActivity_onCreate(ANativeActivity* a,void*,size_t){
    // Let Android's view hierarchy draw and dispatch touch and keyboard events.
    Env e{a->env};
    auto window=e.get(a->clazz,"getWindow","()Landroid/view/Window;");
    e.call(window,"takeSurface","(Landroid/view/SurfaceHolder$Callback2;)V",nullptr);
    e.call(window,"takeInputQueue","(Landroid/view/InputQueue$Callback;)V",nullptr);
    e.call(a->clazz,"setContentView","(I)V",resource(e,a->clazz,"layout","home"));
    a->callbacks->onWindowFocusChanged=[](ANativeActivity* a,int focus){
        if(!focus)return;
        Env e{a->env};
        auto win=e.get(a->clazz,"getWindow","()Landroid/view/Window;");
        auto bars=e.get(win,"getInsetsController","()Landroid/view/WindowInsetsController;");
        if(bars){
            e.call(bars,"setSystemBarsBehavior","(I)V",2);
            e.call(bars,"hide","(I)V",7);
        }
    };
    a->callbacks->onResume=[](ANativeActivity* a){
        auto j=a->env;
        Env e{j};
        auto frame=homeFrame(e,a->clazz);
        auto grid=e.get(a->clazz,"findViewById","(I)Landroid/view/View;",resource(e,a->clazz,"id","apps"));
        if(frame&&grid)j->CallStaticVoidMethod(frame,j->GetStaticMethodID(frame,"schedule",
            "(Landroid/app/NativeActivity;Landroid/view/View;)V"),a->clazz,grid);
    };
    a->callbacks->onPause=[](ANativeActivity* a){
        auto j=a->env;
        auto frame=homeFrame(Env{j},a->clazz);
        if(frame)j->CallStaticVoidMethod(frame,j->GetStaticMethodID(frame,"cancel","()V"));
    };
}

// Map filtered catalog indices to a four-slot page, retaining the selected slot.
extern "C" JNIEXPORT jint JNICALL Java_com_fw3_home_Picker_select(
    JNIEnv* j,jobject,jobjectArray names,jstring query,jintArray rows,int index,int action){
    Env e{j};
    auto contains=e.method(query,"contains","(Ljava/lang/CharSequence;)Z");
    int count=0;
    for(int i=0;i<j->GetArrayLength(names);++i){
        auto name=j->GetObjectArrayElement(names,i);
        if(name&&j->CallBooleanMethod(name,contains,query))
            j->SetIntArrayRegion(rows,count++,1,&i);
        if(name)j->DeleteLocalRef(name);
    }
    if(!count)return -1;
    if(action==4||action==-4)index=index/4*4;
    if(index+action>=0&&index+action<count)index+=action;
    return (count<<16)|std::clamp(index,0,count-1);
}
