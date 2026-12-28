# Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md
"""A STUN server for the tests: it tells each one the address it comes from.  python3 stun.py ADDRESS"""
import socket,struct,sys
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind((sys.argv[1],3478))
while 1:
    d,a=s.recvfrom(600)
    if len(d)<20 or d[:2]!=b'\0\1': continue
    m=d[4:8]; ip=bytes(x^y for x,y in zip(socket.inet_aton(a[0]),m)); v=b'\0\1'+struct.pack('>H',a[1]^0x2112)+ip
    s.sendto(b'\1\1'+struct.pack('>H',4+len(v))+d[4:20]+b'\0\x20'+struct.pack('>H',len(v))+v,a)
