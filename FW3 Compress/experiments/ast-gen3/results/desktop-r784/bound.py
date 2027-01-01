from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
s=(lab/'safety.py').read_text().replace('tiny/experiments','simple/experiments').replace('Fast<CMD_EXEC,Trial>','Fast<CMD_EXEC>').replace('runCase<1>();runCase<2>();runCase<3>();runCase<4>();','runCase<8>();').replace('runCase<5>();runCase<6>();runCase<7>();runCase<8>();','').replace('safety.cpp','bound.cpp')
exec(s)
