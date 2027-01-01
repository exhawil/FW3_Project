from pathlib import Path
exec(Path(__file__).with_name('choice.py').read_text())
src=(lab/'fuse.py').read_text().replace("(lab/'fuse.inc').read_text()", "code()")
src=src[:src.index("patch(api,'extern")]+src[src.index("patch(api,'        auto z="):]
src=src.replace('triples::active=triples::trial;','').replace('Byte(129+triples::active)','130')
src=src.replace('src[0]>=130 && src[0]<=135?src[0]-129:0','src[0]==130')
src=src.replace('(s[0]>=130 && s[0]<=135)','s[0]==130')
src=src.replace('stripeData,flagged','stripeData')
exec(src)
