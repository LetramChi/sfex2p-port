import struct, zlib, sys
def sections(path):
    d=open(path,'rb').read()
    magic,ver,bios,entry,cg,abi,cgv,count,res=struct.unpack_from('<IIIIIiIII',d,0)
    assert magic==0x50535842, hex(magic)
    off=36; out={}
    for _ in range(count):
        tag,flags,ln=struct.unpack_from('<IIQ',d,off); off+=16
        p=d[off:off+ln]; off+=ln
        if flags==1:
            raw=struct.unpack_from('<I',p,0)[0]; p=zlib.decompress(p[4:]); assert len(p)==raw
        out[tag]=p
    return ver,out
if __name__=='__main__':
    v,s=sections(sys.argv[1]); print(v,{hex(k):len(x) for k,x in s.items()})
