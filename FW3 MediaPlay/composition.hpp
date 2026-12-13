#pragma once
#include "audio_tools.hpp"
namespace fw3::media {
constexpr UINT sceneError=WM_APP+78;
bool composite_export(const std::wstring& tool,const Clips&,const Encoding&,const std::filesystem::path&,const std::function<bool()>&);
inline bool styled(const Layer& l){return l.picture&&!l.disabled&&(l.titleOnly||l.visual!=Visual{});}
struct SceneHit {
    size_t index=SIZE_MAX;
    bool text{};
    int horizontal{},vertical{};
    float xx{},xy{},yx{},yy{},rx{},ry{};
};
struct SceneBox {
    SceneHit hit;
    float x,y,grip;
    int shape;
    float left,top,right,bottom;
};
class ScenePreview {
    std::vector<SceneBox> boxes;
    size_t selected=SIZE_MAX;
    bool textSelected{};
    std::mutex mutex;
    std::condition_variable_any ready;
    std::shared_ptr<const Clips> source;
    double time{};
    unsigned serial{};
    int width{},height{};
    std::jthread thread;
    void run(HWND,std::stop_token);
public:
    std::atomic<unsigned> presents{};
    SceneHit hit(POINT);
    void select(size_t index=SIZE_MAX,bool text=false);
    void request(HWND,const Clips&,double,int,int,bool);
    void stop();
};
}
