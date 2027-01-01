import sys,csv,collections
groups=collections.defaultdict(lambda:collections.defaultdict(list))
for row in csv.reader(open(sys.argv[1])):
    panel,r,mode,arm=row[:4]
    id_,size,offset,n,start,ready,end=map(int,row[4:])
    assert 0<=start<=ready<=end
    groups[(panel,r,mode,arm)][id_].append((offset,n,size,start,ready,end))
assert len(groups)==16
print('panel round pass arm largest_bytes ranges read_wall_us worker_us total_us')
for key,files in groups.items():
    assert len(files)==1000 and sum(f[0][2] for f in files.values())==610000000
    for parts in files.values():
        off=0
        for offset,n,size,*_ in sorted(parts):
            assert off==offset and size==parts[0][2]
            off+=n
        assert off==size
    largest=max(files.values(),key=lambda f:f[0][2])
    assert largest[0][2]==200000000 and largest[0][0]==0
    # The first file starts at offset zero. Separate 80 MiB groups do not overlap.
    windows=collections.defaultdict(list)
    for offset,n,size,start,ready,end in largest:
        assert offset//(80<<20)==(offset+n-1)//(80<<20)
        windows[offset//(80<<20)].append((ready,end))
    assert len(windows)==3
    wall=sum(max(b for _,b in v)-min(a for a,_ in v) for v in windows.values())
    busy=sum(x[5]-x[4] for x in largest)
    print(*key,largest[0][2],len(largest),wall,busy,max(x[5] for x in largest)-min(x[3] for x in largest))
