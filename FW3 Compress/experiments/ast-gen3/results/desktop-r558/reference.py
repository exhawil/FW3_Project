# R604 reuses the R557 stream headers. Apply backend.py separately via dll.ps1.
from pathlib import Path
import runpy
runpy.run_path(str(Path(__file__).resolve().parent.parent/'desktop-r525/reference.py'))
