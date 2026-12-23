import sys,struct,ctypes,random
sys.path.insert(0,'/home/claude/sfex2p-port/tools/re')
from pst import sections
from unicorn import *
from unicorn.mips_const import *
v,s=sections('/home/claude/re/Hs/H1.pst'); RAM=[x for x in s.values() if len(x)>=0x200000][0][:0x200000]
L=ctypes.CDLL('/tmp/cdt/cd.so'); cr=(ctypes.c_uint8*0x200000).in_dll(L,'ram'); q=ctypes.c_int.in_dll(L,'queue'); L.sfex_cd_activate()
uc=Uc(UC_ARCH_MIPS,UC_MODE_MIPS32|UC_MODE_LITTLE_ENDIAN); uc.mem_map(0,0x200000); uc.mem_map(0x1F800000,0x2000)
V=dict(STATE=(0x1D0E2C,4),HOLD=(0x1D0E30,4),REQ=(0x1D0E34,4),TRACK=(0x1D0E38,4),START=(0x1E4D40,4),END=(0x1E4D44,4),CHAN=(0x1E4D6C,2),LOOP=(0x1E4D6E,2),VOL=(0x1E4D70,4),WAIT=(0x1E4D76,2),MIX=(0x1E4D78,4),FILE=(0x1E4D50,8))
O=lambda a,n:bytes(uc.mem_read(a,n)); C=lambda a,n:bytes(cr[a:a+n])
def wr(a,b): uc.mem_write(a,b); cr[a:a+len(b)]=list(b)
last=[0]; cmds=[]; seekpos=[0]
def bcd(x): return x//10*16+x%10
def hook(u,a,size,_):
    p=a&0x1fffff; r=lambda x:u.reg_read(x)
    if p in(0x1CCD14,0x1CCE48):
        c=r(UC_MIPS_REG_A0); last[0]=c; cmds.append(c); v=1
        if c==0x11: seekpos[0]=struct.unpack('<I',C(0x1E4D48,4))[0]
    elif p==0x1CCBB8:
        v=2; b=r(UC_MIPS_REG_A1)
        if b:
            l=seekpos[0]+150
            u.mem_write((b+5)&0x1fffff,bytes([bcd(l//4500),bcd(l//75%60),bcd(l%75)]))
    elif p==0x1CCBA8: v=last[0]
    elif p==0x1CCF98: v=1
    else: return
    u.reg_write(UC_MIPS_REG_V0,v); u.reg_write(UC_MIPS_REG_PC,r(UC_MIPS_REG_RA))
uc.hook_add(UC_HOOK_CODE,hook)
def orig():
    uc.reg_write(UC_MIPS_REG_SP,0x801FF000); uc.reg_write(UC_MIPS_REG_RA,0x80010000)
    uc.emu_start(0x80144F98,0x80010000,count=200000)
W=lambda v,n=4:struct.pack('<I' if n==4 else '<H',v&(0xffffffff if n==4 else 0xffff))
def reset():
    uc.mem_write(0,RAM); cr[:]=list(RAM); wr(0x1D0E2C,W(0)); wr(0x1D0E30,W(0)); wr(0x1D0E34,W(0)); wr(0x1F4F18,b'\0'); q.value=0
total=bad=0; prev=[{}]; lag=[0]
def frame(t,name):
    global total,bad
    wr(0x1E64D8,W(t,2)); orig(); L.step(); total+=1
    d={k:(O(a,n).hex(),C(a,n).hex()) for k,(a,n) in V.items() if O(a,n)!=C(a,n)}
    d={k:v for k,v in d.items() if v[0]!=prev[0].get(k)}
    if any(O(a,n)!=C(a,n) for a,n in V.values()): lag[0]+=1
    prev[0]={k:C(a,n).hex() for k,(a,n) in V.items()}
    if d: 
        bad+=1
        if bad<12: print(name,'cuadro',t,d)
    return struct.unpack('<I',C(0x1D0E2C,4))[0]
for tr in range(33):
  for loop in(0,0x100):
    reset(); wr(0x1E5DBC,bytes([random.choice([0,3,8,15])])); wr(0x1F51E2,W(random.randrange(2),2)); wr(0x1D0E34,W(tr|loop)); seen=set()
    for t in range(1100):
        if t==200: wr(0x1E4D44,W(struct.unpack('<I',C(0x1E4D48,4))[0]+0x18B+300))   # acorta la pista
        st=frame(t,'pista %d/%x'%(tr,loop)); seen.add(st)
    if tr<2: print('pista',tr,'repite' if loop else 'una vez','estados',sorted(seen),'final',st)
for k in range(40):
    reset(); random.seed(k); wr(0x1E5DBC,bytes([15])); wr(0x1D0E34,W(random.randrange(33)|0x100)); seen=set()
    for t in range(900):
        r=random.random(); st=struct.unpack('<I',C(0x1D0E2C,4))[0]
        if t>60 and r<.012 and st in(9,10,11): wr(0x1D0E30,W(1)); wr(0x1D0E2C,W(12))      # PAUSE(1)
        elif t>60 and r<.04 and st==12: wr(0x1D0E30,W(0))                                  # PAUSE(0)
        elif r>.998 and st>=9: wr(0x1E4D6E,W(0,2)); wr(0x1D0E30,W(0)); wr(0x1D0E38,W(-1)); wr(0x1D0E2C,W(11)); wr(0x1D0E34,W(0))  # STOP
        elif st==0 and r>.95: wr(0x1D0E34,W(random.randrange(33)|random.choice([0,256])))
        seen.add(frame(t,'pausas %d'%k))
print('cuadros comparados',total,'con 1 cuadro de desfase',lag[0],'distintos',bad)
