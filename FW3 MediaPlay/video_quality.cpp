#include "video_quality.hpp"
#include <filesystem>

namespace fw3::media {
bool QualityFilter::apply(MpvEngine& player,VideoQuality wanted) {
    failed_=false;
    if(wanted==active_)return true;
    if(scale_.empty()){
        scale_=utf8(player.text("scale"));
        chroma_=utf8(player.text("cscale"));
        anti_=utf8(player.text("scale-antiring"));
        grain_=utf8(player.text("deband-grain"));
    }
    auto configure=[&](VideoQuality q){
        std::vector<std::string> paths;
        if(q.noise||q.scale){
            std::wstring file(32768,L'\0');
            const DWORD n=GetModuleFileNameW(nullptr,file.data(),DWORD(file.size()));
            if(!n||n>=file.size())return false;
            file.resize(n);
            const auto root=std::filesystem::path(file).parent_path()/L"Shaders";
            auto add=[&](const std::wstring& name){
                const auto path=root/(name+L".glsl");
                std::error_code error;
                if(!std::filesystem::is_regular_file(path,error))return false;
                paths.push_back(utf8(path.native()));
                return true;
            };
            if(q.noise&&!add(L"FW3Clean"+std::to_wstring(q.noise)))return false;
            if(q.scale==1&&!add(L"FW3Detail"))return false;
            if(q.scale==2&&(!add(L"Anime4K_Clamp_Highlights")||!add(L"Anime4K_Restore_CNN_Soft_M")||
                    !add(L"Anime4K_Upscale_CNN_x2_M")))return false;
            if(q.scale==4&&!add(L"FSR"))return false;
            if(q.scale==3&&!add(L"CuNNy_fast_SOFT"))return false;
        }
        return player.set("scale",q.scale?(q.scale==1?"ewa_lanczossharp":"ewa_lanczos"):scale_)&&
            player.set("cscale",q.scale?"spline36":chroma_)&&
            player.set("scale-antiring",q.scale?"0.7":anti_)&&
            player.set("deband-grain",q.deband?"0":grain_)&&
            player.set("deband",q.deband?"yes":"no")&&player.set_shaders(std::move(paths));
    };
    if(!configure(wanted)){
        configure({});
        active_={};
        failed_=true;
        return false;
    }
    active_=wanted;
    return true;
}
std::wstring QualityFilter::description() const {
    if(failed_)return L"적용 실패 · 기본 출력";
    std::wstring text=active_.scale?scales[active_.scale]:L"";
    const auto append=[&](const std::wstring& value){
        if(!text.empty())text+=L" · ";
        text+=value;
    };
    if(active_.noise)append(std::wstring(L"잡티 ")+strengths[active_.noise]);
    if(active_.deband)append(L"색 띠 제거");
    return text;
}
}
