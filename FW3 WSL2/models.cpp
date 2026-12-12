#include "runtime.hpp"
#include <algorithm>
#include <sstream>

namespace {
// Model policy belongs to the launcher. Only tensor I/O and CUDA operations
// run in the existing ComfyUI environment, without a separate installed tool.
struct Recipe {
    const wchar_t* id;
    const wchar_t* suffix;
    int fp8;
};
constexpr Recipe recipes[]={
    {L"fast",L"FFNin_NVFP4",0},
    {L"balanced",L"Mix_FFN",60},
    {L"compact",L"Mix_FFN_Attn",420}
};
constexpr auto adapter=LR"py(
import sys, os, json, tempfile, shutil
from pathlib import Path
from collections import Counter
from safetensors import safe_open
def destination(p,suffix):
    return p.with_name(p.stem+('' if p.stem.endswith('_') else '_')+suffix+'.safetensors')
def path_ok(p):
    return (not p.is_absolute() and '..' not in p.parts and p.suffix.lower()=='.safetensors'
        and not any(ord(c)<32 or c in '|\\' for c in str(p))
        and not any(x.is_symlink() for x in (p,*p.parents)) and p.is_file())
def layout(f,extra):
    if 'fw3_recipe' in (f.metadata() or {}):return None
    nv=[]
    fp=[]
    keys=set(f.keys())
    if not all(any(k.startswith(prefix) for k in keys) for prefix in
            ('first_stage_model.decoder.','conditioner.embedders.0.','conditioner.embedders.1.')):
        return None
    shapes=Counter()
    for k in sorted(keys):
        if k.endswith(('.comfy_quant','.weight_scale','.weight_scale_2')): return None
        if not k.startswith('model.diffusion_model.') or '.transformer_blocks.' not in k:continue
        t=f.get_slice(k)
        shape=tuple(t.get_shape())
        if k.endswith('.ff.net.0.proj.weight'):
            nv.append(k)
            shapes[shape]+=1
        elif extra and k.endswith('.ff.net.2.weight') and shape==(1280,5120):
            fp.append(k)
        elif extra==420 and shape==(1280,1280) and ('.attn1.' in k or '.attn2.' in k) and k.endswith(('.to_q.weight','.to_k.weight','.to_v.weight','.to_out.0.weight')):
            fp.append(k)
        else:continue
        if t.get_dtype() not in ('F16','BF16'):return None
    if shapes=={(10240,1280):60,(5120,640):10} and len(fp)==extra:return nv,fp
if sys.argv[1]=='list':
    for p in sorted(Path('.').rglob('*'),key=lambda p:str(p).casefold()):
        try:
            if path_ok(p):
                with safe_open(str(p),framework='numpy') as f:
                    if layout(f,0):
                        flags=sum(1<<i for i,s in enumerate(suffixes) if os.path.lexists(destination(p,s)))
                        print('model',flags,p)
        except Exception:continue
    print('done')
    sys.exit()
p=Path(sys.argv[1])
if not path_ok(p):sys.exit(41)
out=destination(p,suffix)
if len(os.fsencode(out.name))>255:sys.exit(48)
if os.path.lexists(out):sys.exit(42)
def identity():
    s=p.lstat()
    return s.st_ino,s.st_size,s.st_mtime_ns
initial=identity()
with safe_open(str(p),framework='numpy') as f:
    if 'fw3_recipe' in (f.metadata() or {}) or any(k.endswith(('.comfy_quant','.weight_scale','.weight_scale_2')) for k in f.keys()):sys.exit(47)
    targets=layout(f,extra)
    if not targets:sys.exit(41)
if min(shutil.disk_usage(out.parent).free,host_free)<initial[1]+67108864:sys.exit(43)
print('device')
import torch
if not torch.cuda.is_available() or torch.cuda.get_device_capability()[0]<10:sys.exit(44)
from comfy_kitchen.tensor.nvfp4 import TensorCoreNVFP4Layout as NV
from comfy_kitchen.tensor.fp8 import TensorCoreFP8Layout as FP
from safetensors.torch import save_file
torch.set_num_threads(4)
with safe_open(str(p),framework='pt') as f:
    nv,fp=targets
    d={k:f.get_tensor(k) for k in f.keys()}
    meta=dict(f.metadata() or {})
    meta.update(format='pt',fw3_recipe=suffix)
    for i,k in enumerate(nv+fp,1):
        x=d[k].cuda()
        scale=x.abs().amax().float()
        if not torch.isfinite(scale):sys.exit(45)
        is4=i<=len(nv)
        scale=torch.where(scale>0,scale/(2688 if is4 else 448),torch.ones_like(scale))
        q,s=(NV if is4 else FP).quantize(x,scale=scale)
        d[k]=q.cpu()
        if is4:
            d[k+'_scale']=s.block_scale.view(torch.uint8).cpu()
            d[k+'_scale_2']=s.scale.cpu()
        else:d[k+'_scale']=s.scale.cpu()
        fmt='nvfp4' if is4 else 'float8_e4m3fn'
        d[k[:-6]+'comfy_quant']=torch.tensor(list(json.dumps({'format':fmt}).encode()),dtype=torch.uint8)
        if i%5==0:print('layer',i)
    print('save')
    fd,tmp=tempfile.mkstemp(dir=out.parent,prefix='.fw3-',suffix='.part')
    os.close(fd)
    try:
        save_file(d,tmp,metadata=meta)
        print('check',0)
        with safe_open(tmp,framework='pt') as g:
            if set(g.keys())!=set(d):sys.exit(46)
            total=sum(v.numel()*v.element_size() for v in d.values())
            done=last=0
            for k,v in d.items():
                if not torch.equal(v.reshape(-1).view(torch.uint8),g.get_tensor(k).reshape(-1).view(torch.uint8)):sys.exit(46)
                done+=v.numel()*v.element_size()
                if (done*100//total)>=last+5:
                    last=done*100//total
                    print('check',last)
        if initial!=identity():sys.exit(46)
        with open(tmp,'rb') as file:os.fsync(file.fileno())
        try:os.link(tmp,out)
        except FileExistsError:sys.exit(42)
    finally:os.unlink(tmp)
    print('result',out)
)py";
Text fromUtf8(const std::string& line) {
    Text value(line.size(),0);
    value.resize(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),int(line.size()),value.data(),int(value.size())));
    return value;
}
}
Text modelCommand(const Text& action,const Progress& report) {
    const bool list=action==L"models" || action==L"catalog";
    Text arg=L"list",script,output;
    int count=70;
    if(list) {
        script=L"suffixes=[";
        for(const auto& r:recipes) script+=Text(L"'")+r.suffix+L"',";
        script+=L"]\n";
    } else {
        auto pos=action.find(L' ',8);
        auto id=action.substr(8,pos-8);
        auto r=std::find_if(std::begin(recipes),std::end(recipes),[&](const Recipe& x){return id==x.id;});
        if(pos==Text::npos || r==std::end(recipes)) throw Text(L"fast, balanced, compact 중 하나를 선택하세요.");
        arg=action.substr(pos+1);
        if(arg.empty() || arg==L"list" || arg.size()>4096 || arg.find_first_of(L"\r\n|\\\"")!=Text::npos)
            throw Text(L"체크포인트 목록의 상대 경로를 사용하세요.");
        count+=r->fp8;
        script=Text(L"suffix='")+r->suffix+L"'\nextra="+std::to_wstring(r->fp8)+
            L"\nhost_free="+std::to_wstring(std::filesystem::space(home()).available)+L"\n";
        report(1,L"모델 검사",arg);
    }
    bool complete=false;
    auto status=torchAdapter(script+adapter,arg,[&](const std::string& line){
        if(list) {
            if(line=="done") complete=true;
            if(line.starts_with("model ") && line.size()>8 && line[7]==' ') {
                if(!output.empty()) output+=L"\n";
                output+=fromUtf8(line.substr(action==L"catalog"?6:8));
            }
            return;
        }
        std::istringstream tokens(line);
        std::string phase;
        int index=0;
        tokens>>phase>>index;
        if(phase=="device") report(5,L"CUDA 준비",L"GPU 및 양자화 라이브러리 확인 중");
        if(phase=="layer" && index>0 && index<=count)
            report(10+55*index/count,index<=70?L"NVFP4 변환":L"FP8 변환",
                std::to_wstring(index)+L" / "+std::to_wstring(count)+L" 레이어");
        if(phase=="save") report(70,L"복사본 저장",L"원본 옆에 임시 체크포인트 작성 중");
        if(phase=="check" && index>=0 && index<=100)
            report(80+19*index/100,L"무결성 검사",L"가중치 비교 "+std::to_wstring(index)+L"%");
        if(line.starts_with("result ")) {output=fromUtf8(line.substr(7));complete=!output.empty();}
    });
    switch(status) {
    case 41: throw Text(L"지원하는 SDXL FP16 또는 BF16 통합 체크포인트를 선택하세요.");
    case 42: throw Text(L"변환본이 이미 있어 덮어쓰지 않았습니다. 모델 폴더를 확인하세요.");
    case 43: throw Text(L"Windows와 Linux 디스크에 원본 크기 이상의 여유 공간이 필요합니다.");
    case 44: throw Text(L"NVFP4 변환에는 Blackwell 이상 NVIDIA GPU 및 CUDA 환경이 필요합니다.");
    case 45: throw Text(L"대상 레이어에 유효하지 않은 가중치가 있습니다.");
    case 46: throw Text(L"원본이 변경됐거나 저장 검증에 실패했습니다.");
    case 47: throw Text(L"이미 양자화된 모델입니다. 변환 전 원본만 사용할 수 있습니다.");
    case 48: throw Text(L"변환본 파일명이 너무 깁니다.");
    }
    if(status || !complete) throw Text(list?L"모델 폴더를 읽을 수 없습니다.":L"모델 변환 실패 · 실행 로그를 확인하세요.");
    if(!list) report(100,L"변환 완료",output);
    return output;
}
