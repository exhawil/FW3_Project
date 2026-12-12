#include "runtime.hpp"
#include <iostream>
#include <fcntl.h>
#include <io.h>
int wmain(int argc,wchar_t** argv) {
    _setmode(_fileno(stdout),_O_U8TEXT);
    _setmode(_fileno(stderr),_O_U8TEXT);
    Text cmd=argc>1?argv[1]:L"--help";
    try {
        if(argc<=2 && cmd==L"--help") {
            std::wcout<<L"FW3 WSL2 " FW3_VERSION "\nfw3wsl status | list | scan | repair | install [auto|cpu] | start [auto|cpu] | stop | run <desktop-id>\n"
                         L"fw3wsl mode [fast|standard] reads or sets the GPU mode for the next start (default fast).\n"
                         L"New installs use the auto preset (NVIDIA CUDA or CPU). cpu installs CPU-only PyTorch.\n"
                         L"install downloads ComfyUI and dependencies (several GB). start installs if needed and prints the local URL.\n"
                         L"scan discovers WSLg desktop apps. run opens the selected graphical app.\n"
                         L"fw3wsl models lists supported SDXL checkpoints.\n"
                         L"fw3wsl convert <checkpoint.safetensors> [fast|balanced|compact] writes a new file (default fast).\n";
            return 0;
        }
        if(cmd==L"mode" && argc==2) {
            std::wcout<<(fastMode()?L"fast\n":L"standard\n");
            return 0;
        }
        if(cmd==L"mode" && argc==3 && (Text(argv[2])==L"fast" || Text(argv[2])==L"standard")) {
            const DWORD fast=Text(argv[2])==L"fast";
            if(!fw3::data::write(group,L"fast",&fast,sizeof(fast))) throw Text(L"실행 모드를 저장할 수 없습니다.");
            std::wcout<<argv[2]<<L"\n";
            return 0;
        }
        if(argc==2 && (cmd==L"status" || cmd==L"list")) {
            bool ready=installed();
            if(cmd==L"status") std::wcout<<L"platform="<<(platform()?L"ready":L"unavailable")<<L"\n";
            std::wcout<<L"comfyui="<<(!ready?L"not-installed":running()?L"running":L"installed")<<L"\n";
            if(ready && cmd==L"list") for(auto& id:apps()) std::wcout<<id<<L"\n";
            return 0;
        }
        Preset preset=Preset::automatic;
        if(argc==3 && (cmd==L"install" || cmd==L"start") && (Text(argv[2])==L"auto" || Text(argv[2])==L"cpu"))
            preset=Text(argv[2])==L"cpu"?Preset::cpu:Preset::automatic;
        else if((argc==3 || argc==4) && cmd==L"convert")
            cmd+=L" "+Text(argc==4?argv[3]:L"fast")+L" "+argv[2];
        else if(argc==3 && cmd==L"run") cmd+=L" "+Text(argv[2]);
        else if(argc!=2 || (cmd!=L"models" && cmd!=L"install" && cmd!=L"start" && cmd!=L"stop" && cmd!=L"scan" && cmd!=L"repair")) {
            std::wcerr<<L"Invalid arguments. See fw3wsl --help\n"; return 2;
        }
        std::wcout<<perform(cmd,[](int p,const Text& stage,const Text& detail){
            std::wcerr<<p<<L"% "<<stage<<L" · "<<detail<<L"\n";
        },preset)<<L"\n";
        return 0;
    } catch(const Text& msg) {std::wcerr<<msg<<L"\n";}
      catch(const std::exception& e) {std::wcerr<<e.what()<<L"\n";}
    return 1;
}
