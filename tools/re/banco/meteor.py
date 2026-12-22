from sim import *
import time
def meteor(path,who,shots=(),stage=None,frames=560,quiet=False):
    s=Sim(path)
    p,v=(P2,P1) if who==2 else (P1,P2)
    if stage: s.wb(0x801E6678,stage)
    for f in range(20): s.frame()
    s.wb(v+0x17aa,0x1d); s.wb(p+0x17aa,0x19); s.wb(p+0x17af,6)
    for o in(4,5,6,7): s.wb(p+o,0)
    last=None; mx=0; t0=time.time()
    for f in range(frames):
        try: s.frame()
        except Exception as e: print('CUADRO',f,'t',s.u(p+0x1654),e); break
        try: H=s.heap()
        except AssertionError as e: print('HEAP cuadro',f,'t',s.u(p+0x1654),e); break
        used=sum(n for a,n,u in H if u); mx=max(mx,used)
        k=(hex(s.b(p+0x17aa)),s.b(p+5),s.b(p+7),bool(s.u(0x8002BFE0)))
        if k!=last and not quiet: print(f,'t',s.u(p+0x1654),k,'bloques',sum(1 for x in H if x[2]),'usado',hex(used)); 
        last=k
        if f in shots: s.img(SAL+'/s%d.png'%f)
    print('fin cuadro',f,'max usado',hex(mx),'vidas',s.b(p+0x17ac),s.b(v+0x17ac),'sin cubrir',hex(C.c_ulonglong.in_dll(L,'unk').value))
    return s
if __name__=='__main__':
    meteor(sys.argv[1],2,(150,200,260,330))
