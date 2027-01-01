from analysis import *
if __name__=='__main__':
    for p,g in zip(names+['programs','fonts','images','holdout','wow','late','ttc','rotated'],panels(names+['programs','fonts','images','holdout','wow','late','ttc','rotated'])):
        for wi,w in enumerate(windows(g)):
            assert sorted(r['ordinal'] for r in w)==list(range(len(w)))
            last=max(w,key=lambda r:r['end'])
            print(p,wi,len(w),*[round(slack(w,lambda r:r[k]),3) for k in ('estimate','raw','ms')],last['idx'],last['ordinal'],round(last['ms'],3),round(last['cy'],2))
        if p=='inverted':
            print('last job in first window',[(r['idx'],r['ordinal'],r['words'],r['d4'],r['local'],round(r['unit'],3),round(r['ms'],3)) for r in windows(g)[0] if r['ordinal']==len(windows(g)[0])-1])
