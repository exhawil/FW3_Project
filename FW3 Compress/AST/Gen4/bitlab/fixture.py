"""Exact logical input used by the G4-01 positive control, no external codec."""
from pathlib import Path
import random

rng = random.Random(8801)
for period in [173, 1577, 8099, 23711, 39653]:
    v = rng.getrandbits(period)
size = 1 << 19
x = sum(v << i for i in range(0, size, period)) & ((1 << size)-1)
Path("fixture.bin").write_bytes(x.to_bytes(size//8, "little"))
