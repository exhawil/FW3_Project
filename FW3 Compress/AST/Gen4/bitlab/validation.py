"""Fresh, local, test-only inputs with no dependency in the codec itself."""
from controls import emit, pack
from pathlib import Path
import os
import bz2
import lzma

def run():
    out="validation"
    Path(out).mkdir()
    windows=Path(os.environ["WINDIR"])
    sdk=Path(os.environ["ProgramFiles(x86)"])/"Windows Kits/10"
    version=sorted(p for p in (sdk/"Include").iterdir() if (p/"um").is_dir())[-1]
    print("sdk",version.name)
    for label,folder,pattern in [
        ("source",version/"um","*.h"),
        ("library",sdk/"Lib"/version.name/"um/x64","*.lib"),
        ("fonts",windows/"Fonts","*.ttf")
    ]:
        found={}
        used=0
        for p in sorted(folder.glob(pattern)):
            if not p.is_file() or p.is_symlink() or p.stat().st_size+used>32000000:
                continue
            chunk=p.read_bytes()
            if chunk and chunk not in found:
                found[chunk]=True
                used+=len(chunk)
        print(label,"objects",len(found))
        assert used
        data=b"".join(found)
        emit(label,data,out)
        for n in (1,9): emit(label+str(n),pack(data,n),out)
        if label=="source":
            emit("bz",bz2.compress(data),out)
            emit("xz",lzma.compress(data,preset=4),out)
    prior=set()
    for base in ("Wallpaper","Screen"):
        for p in sorted((windows/"Web"/base).rglob("*.jpg")):
            if p.is_file() and not p.is_symlink(): prior.add(p.read_bytes())
    fresh={}
    for base in ("4K","touchkeyboard"):
        for p in sorted((windows/"Web"/base).rglob("*.jpg")):
            if p.is_file() and not p.is_symlink():
                data=p.read_bytes()
                if data not in prior: fresh[data]=True
    print("newphotos","objects",len(fresh))
    if fresh: emit("newphotos",b"".join(fresh),out)
if __name__=="__main__":run()
