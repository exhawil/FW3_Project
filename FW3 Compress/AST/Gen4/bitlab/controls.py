"""Create test-only inputs. No archive decoder or file type is exposed to the engine."""
from io import BytesIO
from pathlib import Path
import random
import sys
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
import zlib

def emit(name, data,folder="inputs"):
    with (Path(folder)/(name+".bin")).open("xb") as f:
        f.write(data)
    print(name, len(data))

def pack(data, level):
    out=BytesIO()
    info=ZipInfo("stream", date_time=(2000, 1, 1, 0, 0, 0))
    with ZipFile(out,"w",compression=ZIP_DEFLATED) as z:
        z.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=level)
    return out.getvalue()

def edit_bits(rng, x):
    # Separate equal-length chunks by changing the two sides unequally.
    # The target keeps neither byte boundaries nor a fixed edit length.
    out=0
    offset=0
    for j in range(0, len(x), 24):
        piece=x[j:j+24]
        if len(piece)<24:
            break
        a=1+rng.randrange(31)
        b=1+rng.randrange(31)
        n=192-a
        out|=(int.from_bytes(piece,"little")>>a)<<offset
        offset+=n
        out|=rng.getrandbits(b)<<offset
        offset+=b
    return out.to_bytes((offset+7)//8,"little")

def edited(rng):
    out=bytearray()
    for i in range(128):
        base=rng.randbytes(30720)
        clone=edit_bits(rng,base)
        block=base+clone
        assert len(block)<=65536
        out.extend(block+rng.randbytes(65536-len(block)))
    return out

def opaque():
    source=Path("../AST948Bench1231/silesia.tar")
    with source.open("rb") as f:
        data=f.read(64<<20)
    assert len(data)==64<<20
    for level in (1,6,9):
        emit("zip"+str(level),pack(data,level))
    emit("stream",zlib.compress(data,1))
    rng=random.Random(19470417)
    emit("edited",edited(rng))
    emit("plain",data)
    emit("noise",rng.randbytes(16<<20))

def holdout():
    import os
    root=Path(os.environ["ProgramFiles(x86)"])/"Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC"
    vc=sorted(p for p in root.iterdir() if (p/"include").is_dir())[-1]
    print("compiler", vc.name)
    for label, folder, match in [("headers",vc/"include","*"),("libs",vc/"lib/x64","*.lib")]:
        chunks={}
        size=0
        for p in sorted(folder.glob(match)):
            if not p.is_file() or p.is_symlink() or p.stat().st_size+size>48000000:
                continue
            data=p.read_bytes()
            if data and data not in chunks:
                chunks[data]=p.name
                size+=len(data)
        assert chunks
        print(label, "objects", len(chunks))
        emit(label,b"".join(chunks),"blind")
        for level in (1,9):
            out=BytesIO()
            with ZipFile(out,"w",compression=ZIP_DEFLATED) as z:
                for data, name in chunks.items():
                    info=ZipInfo(name,date_time=(2000,1,1,0,0,0))
                    z.writestr(info,data,compress_type=ZIP_DEFLATED,compresslevel=level)
            emit(label+str(level),out.getvalue(),"blind")
    photos={}
    for folder in ("Wallpaper","Screen"):
        base=Path(os.environ["WINDIR"])/"Web"/folder
        for p in sorted(base.rglob("*.jpg")):
            if p.is_file() and not p.is_symlink() and p.stat().st_size<24000000:
                photos[p.read_bytes()]=True
    if photos:
        print("photos",len(photos))
        emit("jpeg",max(photos,key=len),"blind")
        emit("photos",b"".join(photos),"blind")

if __name__=="__main__":
    if sys.argv[1:]==["dev"]:
        Path("inputs").mkdir(exist_ok=True)
        opaque()
    elif sys.argv[1:]==["holdout"]:
        Path("blind").mkdir(exist_ok=True)
        holdout()
    else:
        raise SystemExit("controls.py dev | holdout")
