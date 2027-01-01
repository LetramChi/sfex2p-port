#!/usr/bin/env python3
"""A router for tests/net/router_test.c: NAT-PMP or UPnP. It writes what it is asked for.

  gcc -Isrc/net/room -o /tmp/rt tests/net/router_test.c src/net/room/line.c src/net/monocypher/*.c -lpthread
  unshare -n sh -c "ip link set lo up; ip link add d0 type veth peer name d1
    ip addr add 192.168.77.1/24 dev d0; ip addr add 192.168.77.2/24 dev d0; ip link set d0 up; ip link set d1 up
    ip route add default via 192.168.77.1 src 192.168.77.2
    python3 tests/net/router_fake.py MODE 17 & sleep 0.5; /tmp/rt 9; wait"

MODE: pmp, pmpdrop (it does not answer for a while), upnp, forever (it only opens ports without a time).
With a time of 4 s, it has to be asked for again every 2, and shut at the end."""
import socket,struct,sys,threading,time,re
mode=sys.argv[1]; ip='192.168.77.1'; t0=time.time()
def log(*a): print('  router %.1f'%(time.time()-t0),*a,flush=True)
def pmp():
    s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind((ip,5351)); n=0
    while 1:
        d,a=s.recvfrom(99)
        if d[1]==0: s.sendto(struct.pack('>BBHI',0,128,0,1)+bytes([200,1,2,3]),a); continue
        i,o,l=struct.unpack('>HHI',d[4:12]); n+=1; log('pmp',i,o,l)
        if mode=='pmpdrop' and 3<=n<=8: continue
        s.sendto(struct.pack('>BBHIHHI',0,129,0,1,i,o if l and o!=27000 else 30001 if l else 0,l),a)
def ssdp():
    s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind(('',1900))
    s.setsockopt(socket.IPPROTO_IP,socket.IP_ADD_MEMBERSHIP,socket.inet_aton('239.255.255.250')+socket.inet_aton(ip))
    o=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); o.bind((ip,0))
    while 1:
        d,a=s.recvfrom(2000); o.sendto(b'HTTP/1.1 200 OK\r\nLOCATION: http://192.168.77.1:5000/x.xml\r\n\r\n',a)
def web():
    s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind((ip,5000)); s.listen(5)
    while 1:
        c,_=s.accept(); c.settimeout(1); d=b''
        try:
            while b'\r\n\r\n' not in d: d+=c.recv(4096)
            m=re.search(rb'Content-Length: (\d+)',d)
            while m and len(d.split(b'\r\n\r\n',1)[1])<int(m[1]): d+=c.recv(4096)
        except Exception: pass
        st='200 OK'
        if d.startswith(b'GET'): b='<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/c</controlURL>'
        else:
            act=re.search(rb'#(\w+)"',d)[1].decode(); lease=re.search(rb'LeaseDuration>(\d+)',d); b='<NewExternalIPAddress>200.1.2.3</NewExternalIPAddress>'
            log('upnp',act,re.search(rb'ExternalPort>(\d+)',d) and re.search(rb'ExternalPort>(\d+)',d)[1].decode(),lease and lease[1].decode())
            if mode=='forever' and lease and lease[1]!=b'0': st='500 X'; b='<errorCode>725</errorCode>'
        c.sendall(f'HTTP/1.0 {st}\r\nContent-Length: {len(b)}\r\n\r\n{b}'.encode()); c.close()
for f in ([pmp] if mode.startswith('pmp') else [ssdp,web]): threading.Thread(target=f,daemon=True).start()
time.sleep(float(sys.argv[2]))
