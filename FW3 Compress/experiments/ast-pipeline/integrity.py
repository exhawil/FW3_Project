"""Exercise cross-file dependencies only on locally generated data."""
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

exe = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=Path.cwd()) as work:
    root = Path(work)
    rng = random.Random(791)
    sample = rng.randbytes(65536)
    block = rng.randbytes(1 << 20)
    local = b"]" + rng.randbytes(32767)
    examples = (sample, sample, block*2, local*2)
    for i in range(3112):
        path = root / "corpus" / str(i % 32) / str(i)
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(examples[i] if i < len(examples) else bytes([i % 251])*256)

    def run(op, success, threads="1"):
        result = subprocess.run([exe,op,threads,"ast"], cwd=root, timeout=60)
        if result.returncode != (0 if success else 1):
            raise ValueError((op,result.returncode))
        if op=="verify" and (root/"out").exists():
            raise ValueError("verify created an output directory")

    archive = root/"trial.bin"
    run("pack",True)
    data = archive.read_bytes()
    run("pack",False)
    if data != archive.read_bytes():
        raise ValueError("unexpected overwrite")
    first = struct.unpack_from("<Q",data)[0]
    second = struct.unpack_from("<Q",data,24)[0]
    if data[second] != 128:
        raise ValueError("reference was not exercised")
    third = struct.unpack_from("<Q", data, 48)[0]
    if data[third] != 0:
        raise ValueError("expected independent first block")
    repeat = third + 5 + struct.unpack_from("<I", data, third+1)[0]
    if data[repeat] != 128 or int.from_bytes(data[repeat+10:repeat+13],"little") != 2*len(sample):
        raise ValueError("expected a reference to the first block of the same file")
    fourth = struct.unpack_from("<Q", data, 72)[0]
    local_start = sum(map(len, examples[:3]))
    if (data[fourth] != 128 or int.from_bytes(data[fourth+7:fourth+10],"little") != len(local)
            or int.from_bytes(data[fourth+10:fourth+13],"little") != local_start):
        raise ValueError("expected a local prefix reference")
    run("verify",True)
    run("verify",True,"20")
    run("unpack",True)
    if (root/"out/corpus/1/1").read_bytes() != sample:
        raise ValueError("reference reconstruction")
    if (root/"out/corpus/2/2").read_bytes() != block*2:
        raise ValueError("intra-file reconstruction")
    if (root/"out/corpus/3/3").read_bytes() != local*2:
        raise ValueError("local reconstruction")
    if list(root.glob(".fw3-ast-*.part")):
        raise ValueError("successful operation left staging files")
    marker=root/"out/marker"
    marker.write_bytes(sample)
    run("unpack",False,"20")
    if marker.read_bytes()!=sample:
        raise ValueError("existing destination was overwritten")
    (root/"out").rename(root/"valid")

    for name, offset in [("index",0),("filter",first),("payload",first+10),
                         ("count",second+6),("position",second+12),
                         ("length",second+15),("self",repeat+10),
                         ("future",repeat+10),("overrun",repeat+10),
                         ("overlap",fourth+10),("tail",None),("last",len(data)-1)]:
        bad = bytearray(data)
        if offset is None:
            bad.pop()
        elif name == "overlap":
            bad[offset:offset+3] = (local_start+1).to_bytes(3,"little")
        elif name in ("self","future","overrun"):
            start = 2*len(sample)
            address = start + {"self":len(block),"future":len(block)+1,"overrun":1}[name]
            bad[offset:offset+3] = address.to_bytes(3,"little")
        else:
            bad[offset] ^= 128
        archive.write_bytes(bad)
        run("verify",False,"20")
        before=set(root.glob(".fw3-ast-*.part"))
        run("unpack",False)
        if (root/"out").exists():
            raise ValueError("incomplete directory published in "+name)
        pending=set(root.glob(".fw3-ast-*.part"))-before
        if name=="last":
            if len(pending)!=1 or (next(iter(pending))/"corpus/0/0").read_bytes()!=sample:
                raise ValueError("late failure did not exercise a completed group")
        elif any((p/"corpus/0/0").exists() for p in pending):
            raise ValueError("invalid group written in "+name)
    archive.unlink()
    (root/"corpus/7/3111").unlink()
    run("pack",False)
    if archive.exists():
        raise ValueError("incomplete archive published")
    print("Reference, collision, metadata, truncation and late failure checks passed.")
