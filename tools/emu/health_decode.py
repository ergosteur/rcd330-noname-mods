import sys,struct
d=open(sys.argv[1],'rb').read()
phoff,=struct.unpack_from('<I',d,0x1c); phnum,=struct.unpack_from('<H',d,0x2c)
segs=[struct.unpack_from('<IIIIIIII',d,phoff+i*32) for i in range(phnum)]
def rd(va):
    for t,off,v,p,fs,ms,fl,al in segs:
        if t==1 and v<=va<v+fs:
            o=off+va-v; return d[o:d.index(b'\0',o)].decode('latin1')
    return '?'
txt=open(sys.argv[2]).read()
cnt,tab=txt.split('TABLE')
cb=bytes(int(x,16) for x in cnt.split('\n',1)[1].split() if len(x)==2)
tb=bytes(int(x,16) for x in tab.split('PS')[0].split() if len(x)==2)
for i in range(len(tb)//24):
    g,p,a,b,c,e=struct.unpack_from('<6I',tb,i*24)
    print(i,hex(g),rd(p),a,b,c,e,'| cnt',cb[i*3:i*3+3].hex(' '))
