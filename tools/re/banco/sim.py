"""Corre peleas reales con el codigo del port, fuera del juego.

SFEX_DISCO=<carpeta con los archivos del disco>  python3 meteor.py <savestate>
Compila solo harness.c y rast.c en /tmp/sfex_banco. Tras cada cuadro se puede
revisar la memoria de efectos con heap() y dibujar con img()."""
import os,subprocess,sys,struct,ctypes as C
AQUI=os.path.dirname(os.path.abspath(__file__)); RAIZ=os.path.join(AQUI,'../../..')
sys.path.insert(0,os.path.join(AQUI,'..'))
SAL='/tmp/sfex_banco'; os.makedirs(SAL,exist_ok=True)
subprocess.check_call(['gcc','-O2','-shared','-fPIC','-w','-I%s/psxrecomp/runtime/include'%RAIZ,'-I%s/src/port'%RAIZ,'-o',SAL+'/h.so',
    AQUI+'/harness.c',RAIZ+'/src/port/sfex_clones.c',RAIZ+'/src/port/sfex_practice_stage.c'])
subprocess.check_call(['gcc','-O2','-shared','-fPIC','-w','-o',SAL+'/rast.so',AQUI+'/rast.c','-lm'])
from pst import sections
from PIL import Image
P1=0x801E7FD0; SZ=0x187C; P2=P1+SZ
L=C.CDLL(SAL+'/h.so'); L.h_msg.restype=C.c_char_p; Rz=C.CDLL(SAL+'/rast.so')
for f in('h_v0','h_pc','h_ad','h_ra'): getattr(L,f).restype=C.c_uint32
class Sim:
    first=True; after=(0x801320b0,0x80145bb8,0x80144f98)
    def __init__(s,path,stage='original'):
        v,sec=sections(path); s.r=bytearray(sec[2]); s.buf=(C.c_uint8*len(s.r)).from_buffer(s.r)
        cpu=struct.unpack('<131I',sec[1]); s.vram=(C.c_uint16*(1024*1024))(); C.memmove(s.vram,sec[8],len(sec[8]))
        gg=(C.c_uint32*64).in_dll(L,'c2')
        for i in range(64): gg[i]=cpu[67+i]
        C.memmove((C.c_uint8*0x1000).in_dll(L,'S'),sec[3],1024)
        if Sim.first: L.h_init(s.buf,stage.encode()); Sim.first=False
        else: L.h_ram(s.buf)
    def u(s,a): return struct.unpack_from('<I',s.r,a&0x1fffff)[0]
    def w(s,a,v): struct.pack_into('<I',s.r,a&0x1fffff,v&0xffffffff)
    def h(s,a): return struct.unpack_from('<H',s.r,a&0x1fffff)[0]
    def wh(s,a,v): struct.pack_into('<H',s.r,a&0x1fffff,v&0xffff)
    def b(s,a): return s.r[a&0x1fffff]
    def wb(s,a,v): s.r[a&0x1fffff]=v&255
    def call(s,f,*a):
        a=[C.c_uint32(x) for x in list(a)+[0]*(4-len(a))]
        e=L.h_call(C.c_uint32(f),*a,C.c_uint32(0x801e4c48))
        if e: raise Exception('err %d pc %08x a %08x ra %08x %s'%(e,L.h_pc(),L.h_ad(),L.h_ra(),L.h_msg().decode()))
        return L.h_v0()
    def ot(s):
        o=s.u(0x801EB0D0)&0x1fffff; n=0x5b8*4
        s.n=n
        return o
    def frame(s,pad=None):
        i=s.u(0x801EB0EC)^1; s.w(0x801EB0EC,i); s.w(0x801EB0D0,0x801fabe0+i*0x1750); s.w(0x801EB0E8,s.u(0x801EB0E8)+1)
        o=(0x801fac50+i*0x1750)&0x1fffff; lo=o; hi=o+0x5b8*4
        for a in range(lo,hi,4): s.w(a,(a-4) if a>lo else 0xffffff)
        s.top=hi-4
        if L.h_vblank(): raise Exception('vblank '+L.h_msg().decode())
        fn=s.u(0x80100108+4*s.b(0x801E6670)); s.call(fn)
        for a in s.after: s.call(a)
    def heap(s):
        a=s.u(0x801E4D38); o=[]; prev=0
        while a:
            assert 0x800AC000<=a<0x800D0000 and s.u(a)==prev and len(o)<200,('lista rota',hex(a),hex(s.u(a)),hex(prev))
            o.append((a,s.u(a+12),s.u(a+8))); prev=a; a=s.u(a+4)
        assert sum(x[1]+16 for x in o)==0x24000-0,('suma',hex(sum(x[1]+16 for x in o)))
        return o
    def img(s,name,W=512,H=240,z=2):
        o=(C.c_uint8*(W*H*3))(); n=Rz.walk(s.buf,s.vram,C.c_uint32(s.top),o,W,H,0,0)
        Image.frombytes('RGB',(W,H),bytes(o)).resize((W*z*3//4,H*z)).save(name); return n,C.c_uint32.in_dll(Rz,'npoly').value
