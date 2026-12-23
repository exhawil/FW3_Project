#pragma once

// Only the tensor operations use the Python ABI of the installed ComfyUI.
// Candidate selection, ranking, comparison, output and scheduling live in C++.
inline constexpr auto probeTorch=LR"py(
import os,sys
from pathlib import Path
work=Path.cwd()
os.chdir('/home/fw3/ComfyUI')
sys.path.insert(0,os.getcwd())
phase=sys.argv[1]
sys.argv=sys.argv[:1]
def check():
    if (work/'cancel.flag').exists():sys.exit(63)
check()
import torch
import comfy.sd,comfy.model_management as mm
torch.set_grad_enabled(False)
torch.set_num_threads(4)
if not torch.cuda.is_available():sys.exit(61)
dev=torch.device('cuda')
if torch.cuda.mem_get_info()[0] < (6100 if phase=='unet' else 2800)*1048576:sys.exit(62)
model,*tags=(work/'request.txt').read_text(encoding='utf8').splitlines()
base=Path('models/checkpoints').resolve()
p=base/model
if not p.is_file() or p.resolve()!=p or not p.is_relative_to(base) or '..' in p.parts:sys.exit(64)
def load(part):
    return comfy.sd.load_checkpoint_guess_config(str(p),output_clip=part=='clip',output_model=part=='unet',output_vae=False,disable_dynamic=True,model_options={'dtype':torch.float16})
# Keep both encoders and the denoiser resident only when there is ample headroom.
resident=phase=='unet' and len(tags)>1024
if resident and torch.cuda.mem_get_info()[0]<10240*1048576:sys.exit(67)
_,clip,_,_=load('clip')
check()
clip.load_model()
enc=clip.cond_stage_model
enc.reset_clip_options()
enc.set_clip_options({'execution_device':dev,'layer':-2})
def encode(words,full):
    batch=[clip.tokenize(w.replace('(',r'\(').replace(')',r'\)')) for w in words]
    def run(k):
        if any(len(t[k])!=1 for t in batch):sys.exit(65)
        ids=[[v for v,w in t[k][0]] for t in batch]
        return getattr(enc,'clip_'+k)(ids)[:2]
    g,pool=run('g')
    if not full:return pool
    l,_=run('l')
    return torch.cat((l,g),dim=-1).half(),pool
def emit(y):
    y=y.cpu()
    if not torch.isfinite(y).all():sys.exit(66)
    print('values',*y.tolist())
if phase=='clip':
    origin=encode([''],False)
    for i in range(0,len(tags),48):
        check()
        pool=encode(tags[i:i+48],False)
        emit(1-torch.nn.functional.cosine_similarity(pool.float(),origin.float(),dim=-1))
    sys.exit()
import gc,base64
batch=4
net=None
conditions=[]
for seed,step in [(181,900),(912,650)]:
    x=torch.randn((1,4,48,48),generator=torch.Generator().manual_seed(seed)).half().cuda()
    ts=torch.full((batch,),step,device=dev,dtype=torch.float32)
    for c in range(2):conditions.append((x,ts,c))
def forward(x,ts,ctx,y):
    return net(x.expand(batch,-1,-1,-1),ts,context=ctx,y=y,transformer_options={}).float()
def capture():
    x,t,c=conditions[0]
    args=(x.clone(),t.clone(),v[0,:batch].clone(),adm[0,:batch].clone())
    stream=torch.cuda.Stream()
    stream.wait_stream(torch.cuda.current_stream())
    with torch.cuda.stream(stream):
        for _ in range(3):forward(*args)
    torch.cuda.current_stream().wait_stream(stream)
    graph=torch.cuda.CUDAGraph()
    with torch.cuda.graph(graph):result=forward(*args)
    def replay(*inputs):
        for a,b in zip(args,inputs):a.copy_(b)
        graph.replay()
        return result
    return replay
op=forward
def encode_block(block):
    # A bounded GPU workspace for two prompts per tag, including both references.
    n=len(block)+1
    size=((n+batch-1)//batch)*batch
    v=torch.empty((2,size,77,2048),device=dev,dtype=torch.float16)
    pooled=None
    for c,prefix in enumerate(('','illustration, ')):
        words=[prefix]+[prefix+t for t in block]
        for i in range(0,n,24):
            check()
            ctx,pool=encode(words[i:i+24],True)
            if pooled is None:
                pooled=pool.new_empty((2,size,pool.shape[1]))
            v[c,i:i+len(ctx)].copy_(ctx)
            pooled[c,i:i+len(ctx)].copy_(pool)
    if size>n:
        v[:,n:]=v[:,n-1:n]
        pooled[:,n:]=pooled[:,n-1:n]
    return v,pooled

def measure_block(n):
    refs=[]
    pending=[]
    directions=[]
    for i in range(0,n,batch):
        if not pending:check()
        values=[]
        deltas=[]
        for j,(x,ts,c) in enumerate(conditions):
            z=op(x,ts,v[c,i:i+batch],adm[c,i:i+batch])
            if i==0:refs.append(z[:1].clone())
            delta=(z[:n-i]-refs[j])[int(i==0):]
            values.append(delta.square().mean((1,2,3)).sqrt())
            deltas.append(delta.flatten(1))
        directions.append(torch.stack(deltas,dim=1))
        pending.append(torch.stack(values,dim=1))
        if len(pending)==4 or i+batch>=n:
            d=torch.cat(directions)
            scale=d.abs().amax(dim=2,keepdim=True).clamp_min_(1e-30)
            packed=(d/scale*127).round_().to(torch.int8).cpu().numpy()
            # Each line is below the host's 16 KiB pipe limit.
            for record in packed:
                for condition in record:
                    print('dir1',base64.b64encode(condition).decode('ascii'))
            directions.clear()
            emit(torch.cat(pending).flatten())
            pending.clear()

for offset in range(0,len(tags),1024):
    block=tags[offset:offset+1024]
    n=len(block)+1
    print('encoding')
    v,pooled=encode_block(block)
    if net is None:
        if not resident:
            mm.unload_all_models()
            del clip,enc
            gc.collect();torch.cuda.empty_cache()
        check()
        if torch.cuda.mem_get_info()[0]<5500*1048576:sys.exit(67 if resident else 62)
        print('loading')
        mp,_,_,_=load('unet')
        net=mp.model.diffusion_model.to(dev).eval()
        # SDXL ADM appends the same six geometry embeddings for every tag.
        dim=pooled.shape[-1]
        geometry=mp.model.encode_adm(pooled_output=torch.zeros(1,dim),width=1024,height=1024)[:,dim:].half().to(dev)
    adm=torch.cat((pooled.half(),geometry.expand(2,v.shape[1],-1)),dim=-1)
    del pooled
    if not offset and n>=97 and torch.cuda.mem_get_info()[0]>768*1048576:
        try:
            op=capture()
            print("graph")
        except RuntimeError as exc:
            print("CUDA graph skipped:",exc,file=sys.stderr)
            torch.cuda.empty_cache()
    measure_block(n)
    del v,adm
)py";
