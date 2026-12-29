#include "runtime.hpp"
#include "../FW3 UI_Core/Fw3Json.hpp"
#include <algorithm>
#include <iostream>
#include <fstream>
#include <fcntl.h>
#include <io.h>
int wmain(int argc,wchar_t** argv) {
    _setmode(_fileno(stdout),_O_U8TEXT);
    _setmode(_fileno(stderr),_O_U8TEXT);
    Text cmd=argc>1?argv[1]:L"--help";
    try {
        if(argc<=2 && cmd==L"--help") {
            std::wcout<<L"FW3 WSL2 " FW3_VERSION "\nfw3wsl status | list | scan | repair | install [auto|cpu] | start [auto|cpu] | stop | run <desktop-id>\n"
                         L"fw3wsl settings --json reads mode, VRAM policy and output folder without starting WSL.\n"
                         L"fw3wsl mode [fast|standard] reads or sets the GPU mode for the next start (default fast).\n"
                         L"fw3wsl vram [auto|estimate] reads or sets VRAM management for the next GPU start.\n"
                         L"fw3wsl disk [clean | compact (terminates FW3-WSL2, may require admin)]\n"
                         L"fw3wsl updates | upgrade <core|autocomplete|torch> | rollback\n"
                         L"New installs use the auto preset (NVIDIA CUDA or CPU). cpu installs CPU-only PyTorch.\n"
                         L"install downloads ComfyUI and dependencies (several GB). start installs if needed and prints the local URL.\n"
                         L"scan discovers WSLg desktop apps. run opens the selected graphical app.\n"
                         L"fw3wsl output-folder [directory|--default]\n"
                         L"fw3wsl layer-models | layer-sampling | layer <UTF-8 settings.json or FW3 preset.json> [--view] (model, prompt, negative, width, height, seed, steps, sampler_name, scheduler, cfg, rescale, loras [{name,model,clip,enabled}], hires {method: pixel|latent,scale,steps,denoise: 0..1,preserve: 0..100,source: optional FW3 PNG filename}, count=0 continuous, Ctrl+C stops after current image)\n"
                         L"  autoProfile=true (default): analyze once per checkpoint and injection method, then reuse. Set false to bypass.\n"
                         L"fw3wsl category <tag> <group-id> <sub> | reset-category <tag>\n"
                         L"fw3wsl alias <tag> <text> | reset-alias <tag>\n"
                         L"fw3wsl add-tag <tag> <alias> <group> <sub> | probe-prompt <SDXL model> <phrase> [phrase...]\n"
                         L"fw3wsl probe-inspect <SDXL model> <phrase> [--build-vectors] (JSON, top 20 cosine matches)\n"
                         L"fw3wsl tags (JSON) | probe-list | probe <model> [fast|standard|full|all] [--compare <model>] [--filter <text>] [--group <id[:subgroup]>]\n"
                         L"probe uses Autocomplete Plus, writes CSV and JSON, prints the JSON path. probe-cancel stops a running analysis.\n"
                         L"fw3wsl models lists supported SDXL checkpoints.\n"
                         L"fw3wsl convert <checkpoint.safetensors> [fast|balanced|compact] writes a new file (default fast).\n";
            return 0;
        }
        if(cmd==L"settings" && argc==3 && Text(argv[2])==L"--json"){
            const auto folder=fw3::json::quoted_text<wchar_t>(imageFolder().native());
            std::wcout<<L"{\"mode\":\""<<(fastMode()?L"fast":L"standard")
                      <<L"\",\"vram\":\""<<(dynamicVram()?L"auto":L"estimate")
                      <<L"\",\"outputFolder\":"<<folder<<L"}\n";
            return std::wcout.flush()?0:1;
        }
        if(cmd==L"output-folder"&&(argc==2||argc==3)){
            if(argc==3)setImageFolder(Text(argv[2])==L"--default"?std::filesystem::path{}:std::filesystem::path(argv[2]));
            std::wcout<<imageFolder().native()<<L"\n";return 0;
        }
        if(cmd==L"vram" && (argc==2 || (argc==3 && (Text(argv[2])==L"auto"||Text(argv[2])==L"estimate")))){
            if(argc==3){
                DWORD value=Text(argv[2])==L"auto";
                if(!fw3::data::write(group,L"dynamicVram",&value,sizeof(value)))throw Text(L"VRAM 설정을 저장할 수 없습니다.");
            }
            std::wcout<<(dynamicVram()?L"auto\n":L"estimate\n");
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
        if((cmd==L"category" && argc==5)||(cmd==L"reset-category" && argc==3)){
            if(Text(argv[2]).find(L'\t')!=Text::npos)return 2;
            Text value=argc==5?Text(argv[3])+L"\t"+argv[4]:L"";
            std::wcout<<perform(Text(L"category ")+argv[2]+L"\t"+value,[](int,const Text&,const Text&){})<<L"\n";
            return 0;
        }
        if((cmd==L"alias" && argc==4)||(cmd==L"reset-alias" && argc==3)){
            if(Text(argv[2]).find(L'\t')!=Text::npos)return 2;
            std::wcout<<perform(Text(L"alias ")+argv[2]+L"\t"+(argc==4?argv[3]:L""),[](int,const Text&,const Text&){})<<L"\n";
            return 0;
        }
        if(cmd==L"add-tag"&&argc==6){
            Text tag=argv[2];std::replace(tag.begin(),tag.end(),L' ',L'_');
            std::wcout<<perform(L"add-tag "+tag+L"\t"+argv[3]+L"\t"+argv[4]+L"\t"+argv[5],[](int,const Text&,const Text&){})<<L"\n";
            return 0;
        }
        if(cmd==L"probe-inspect"&&(argc==4||(argc==5&&Text(argv[4])==L"--build-vectors"))){
            auto result=perform(Text(argc==5?L"probe inspect-build|":L"probe inspect|")+argv[2]+L"|||"+argv[3],[](int,const Text&,const Text&){});
            std::wcout<<result<<L"\n";return 0;
        }
        if(cmd==L"probe-prompt"&&argc>=4){
            Text action=Text(L"probe prompt|")+argv[2]+L"|||";
            for(int i=3;i<argc;i++)action+=Text(argv[i])+L"\n";
            auto id=perform(action,[](int p,const Text& s,const Text& d){std::wcerr<<p<<L"% "<<s<<L" "<<d<<L"\n";});
            std::wcout<<probeResult(id)<<L"\n";return 0;
        }
        if(cmd==L"tags" && argc==2) {
            auto result=perform(L"probe-dict",[](int,const Text&,const Text&){});
            std::wcout<<result<<L"\n";
            return 0;
        }
        if(cmd==L"probe-cancel" && argc==2) {cancelProbe();return 0;}
        if(cmd==L"probe" && argc>=3) {
            Text mode=L"fast",other,filter,category;
            int i=3;
            if(i<argc && !Text(argv[i]).starts_with(L"--")) mode=argv[i++];
            while(i<argc) {
                Text flag=argv[i++];
                if(i==argc || (flag!=L"--compare" && flag!=L"--filter" && flag!=L"--group")) return 2;
                (flag==L"--compare"?other:flag==L"--group"?category:filter)=argv[i++];
            }
            cmd=L"probe "+mode+L"|"+argv[2]+L"|"+other+L"|"+category+L"|"+filter;
            std::wcout<<((home()/L"KeywordProbe")/(perform(cmd,[](int p,const Text& stage,const Text& detail){
                std::wcerr<<p<<L"% "<<stage<<L" · "<<detail<<L"\n";
            })+L".json")).wstring()<<L"\n";
            return 0;
        }
        if(cmd==L"layer" && (argc==3||(argc==4&&Text(argv[3])==L"--view"))){
            std::ifstream f(argv[2],std::ios::binary|std::ios::ate);
            if(!f||f.tellg()<=0||f.tellg()>4000000)throw Text(L"설정 파일 크기 또는 경로 오류");
            auto n=int(f.tellg());f.seekg(0);std::string b(n,0);
            if(!f.read(b.data(),n))throw Text(L"설정 파일 읽기 실패");
            if(b.starts_with("\xef\xbb\xbf"))b.erase(0,3);
            Text opt(n,0);opt.resize(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b.data(),int(b.size()),opt.data(),n));
            resetLayers();
            SetConsoleCtrlHandler([](DWORD type)->BOOL{if(type!=CTRL_C_EVENT)return FALSE;stopLayers();return TRUE;},TRUE);
            std::wcout<<perform((argc==4?L"layer-view ":L"layer ")+opt,[](int p,const Text& stage,const Text& detail){
                std::wcerr<<p<<L"% "<<stage<<L" · "<<detail<<L"\n";
            })<<L"\n";
            return 0;
        }
        if(cmd==L"--compact-detached-fw3"&&argc==2)return int(compactFw3File());
        if(cmd==L"disk"){
            if(argc==3&&(Text(argv[2])==L"clean"||Text(argv[2])==L"compact"))cmd+=L"-"+Text(argv[2]);
            else if(argc!=2)return 2;
            std::wcout<<perform(cmd,[](int,const Text&,const Text&){})<<L"\n";
            return 0;
        }
        if(cmd==L"updates"&&argc==2){std::wcout<<checkUpdates();return 0;}
        Preset preset=Preset::automatic;
        if(argc==3 && (cmd==L"install" || cmd==L"start") && (Text(argv[2])==L"auto" || Text(argv[2])==L"cpu"))
            preset=Text(argv[2])==L"cpu"?Preset::cpu:Preset::automatic;
        else if(cmd==L"upgrade"&&argc==3)cmd+=L" "+Text(argv[2]);
        else if(cmd==L"rollback"&&argc==2){}
        else if((argc==3 || argc==4) && cmd==L"convert")
            cmd+=L" "+Text(argc==4?argv[3]:L"fast")+L" "+argv[2];
        else if(argc==3 && cmd==L"run") cmd+=L" "+Text(argv[2]);
        else if(argc!=2 || (cmd!=L"layer-models" && cmd!=L"layer-sampling" && cmd!=L"probe-list" && cmd!=L"models" && cmd!=L"install" && cmd!=L"start" && cmd!=L"stop" && cmd!=L"scan" && cmd!=L"repair")) {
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
