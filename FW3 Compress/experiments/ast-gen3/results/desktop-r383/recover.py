def trace(path):
    # D530 lost the newline between records. The following arm is always
    # exactly one digit. Each record contains 15 commas and 16 fields.
    header,line=path.read_text().splitlines()
    names=header.split(',')
    data=line.split(',')
    assert len(data)%15==1 and len(names)==16
    for i in range(0,len(data)-1,15):
        first=data[i][-1]
        last=data[i+15][:-1] if i+16<len(data) else data[i+15]
        assert first in '013'
        yield dict(zip(names,[first]+data[i+1:i+15]+[last]))
