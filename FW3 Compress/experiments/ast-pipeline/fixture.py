"""Rebuild only the fixed benchmark inputs, never the reference times."""
from pathlib import Path
from hashlib import sha256
import sys

data = Path(sys.argv[1]).read_bytes()
if sha256(data).hexdigest() != '549254ee19a23768f8632b8ba3a76bdc934c6958cfc47112db07e61c6f7bd31a':
    raise ValueError("different corpus")
root = Path("corpus")
root.mkdir()
pos = 0
for i in range(3112):
    n = int.from_bytes(data[pos:pos+4], 'little')
    pos += 4
    folder = root / str(i % 32)
    folder.mkdir(exist_ok=True)
    (folder / str(i)).write_bytes(data[pos:pos+n])
    pos += n
assert pos == len(data)
