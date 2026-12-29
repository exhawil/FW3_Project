#pragma once
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <algorithm>

// Separate profile, settings, window and ADB serial. Only the SDK is shared.
inline bool lab=false;
inline constexpr UINT bootProgressMessage=WM_APP+32;
enum class BootStep : unsigned { prepare=1, emulator, connect, system, input, finish };
inline const wchar_t* playerClass(){return lab?L"FW3AppPlayerLab":L"FW3AppPlayer";}
inline const wchar_t* emulatorTitle(){return lab?L"Android Emulator - FW3Lab:5578":L"Android Emulator - FW3:5576";}
inline const wchar_t* avdIndex(){return lab?L"avd/FW3Lab.ini":L"avd/FW3.ini";}
inline const wchar_t* serial(){return lab?L"emulator-5578":L"emulator-5576";}
inline std::filesystem::path profile(const std::filesystem::path& root){return lab?root/L"Lab":root;}

struct Device {
    static constexpr int speeds[]={5,10,20,35,50,100};
    int wheelPercent=10;
    bool discrete=true,screenKeyboard=false;
    int mode=0,width=1920,height=1080,dpi=320,cpu=4,ram=4096,fps=60;
    static constexpr int low[]={0,480,480,100,1,2048,24};
    static constexpr int high[]={3,4096,4096,640,8,16384,144};
    static constexpr const char* keys[]={"","hw.lcd.width","hw.lcd.height","hw.lcd.density","hw.cpu.ncore","hw.ramSize","hw.lcd.vsync"};
    int& field(int i){
        int* values[]={&mode,&width,&height,&dpi,&cpu,&ram,&fps};
        return *values[i];
    }
    void load(const std::filesystem::path& dir){
        wheelPercent=10;
        discrete=true;
        std::ifstream f(dir/L"device.txt");
        for(int i=0;i<7;i++){
            int v;
            if(!(f>>v))break;
            field(i)=std::clamp(v,low[i],high[i]);
        }
        int speed{};
        if(f>>speed && std::find(std::begin(speeds),std::end(speeds),speed)!=std::end(speeds))
            wheelPercent=speed;
        int modeValue{};
        if(f>>modeValue)discrete=modeValue!=0;
        screenKeyboard=(f>>modeValue)&&modeValue==1;
    }
    bool save(const std::filesystem::path& dir){
        auto tmp=dir/L"device.tmp";
        std::ofstream f(tmp);
        for(int i=0;i<7;i++)f<<field(i)<<'\n';
        f<<wheelPercent<<'\n';
        f<<int(discrete)<<'\n'<<int(screenKeyboard)<<'\n';
        f.close();
        return f&&MoveFileExW(tmp.c_str(),(dir/L"device.txt").c_str(),MOVEFILE_REPLACE_EXISTING);
    }
    void resolve(HWND w){
        if(mode==0){
            MONITORINFOEXW m{};m.cbSize=sizeof(m);
            DEVMODEW d{};d.dmSize=sizeof(d);
            if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTOPRIMARY),&m)&&
               EnumDisplaySettingsW(m.szDevice,ENUM_CURRENT_SETTINGS,&d)){
                width=int(d.dmPelsWidth);height=int(d.dmPelsHeight);
            }
        }else if(mode==1){width=1920;height=1080;}
        else if(mode==2){width=2560;height=1440;}
    }
    bool apply(const std::filesystem::path& dir){
        auto file=dir/(lab?L"avd/FW3Lab.avd/config.ini":L"avd/FW3.avd/config.ini"),tmp=file;tmp+=L".tmp";
        std::ifstream src(file);
        if(!src)return false;
        std::string line,data;
        while(std::getline(src,line)){
            auto key=line.substr(0,line.find_first_of(" =\t"));
            // The old Pixel 6 profile enables a fixed punch-hole overlay at boot.
            if(key=="hw.device.name"){
                auto value=line.find_first_not_of(" \t=",key.size());
                if(value!=std::string::npos && line.substr(value)=="pixel_6")continue;
            }
            if(key=="hw.initialOrientation"||std::find(keys+1,keys+7,key)!=keys+7)continue;
            if(!line.empty())data+=line+"\n";
        }
        if(!src.eof())return false;
        src.close();
        std::ofstream out(tmp);
        out<<data<<"hw.initialOrientation = "<<(width>=height?"landscape":"portrait")<<"\n";
        for(int i=1;i<7;i++)out<<keys[i]<<" = "<<field(i)<<"\n";
        out.close();
        return out&&MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING);
    }
};
