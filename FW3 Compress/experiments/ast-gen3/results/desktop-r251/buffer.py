from pathlib import Path
aligned=False
exec(Path(__file__).with_name("build.py").read_text())
