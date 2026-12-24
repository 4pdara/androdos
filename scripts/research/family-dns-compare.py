#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""What the public family DNS services refuse, beside an unfiltered resolver
(docs/BLOCKING-PLAN.md). A name counts as refused only when the unfiltered
resolver has an address for it that is not 0.0.0.0.

  python3 -I family-dns-compare.py names.txt
"""
import sys,struct,base64,urllib.request,json,random,re,csv,concurrent.futures as cf,collections,time
S={'cloudflare':'https://family.cloudflare-dns.com/dns-query','adguard':'https://family.adguard-dns.com/dns-query','cb-adult':'https://doh.cleanbrowsing.org/doh/adult-filter/','cb-family':'https://doh.cleanbrowsing.org/doh/family-filter/','opendns':'https://doh.familyshield.opendns.com/dns-query','plain':'https://cloudflare-dns.com/dns-query'}
def q(n): return b'\0\0\1\0\0\1\0\0\0\0\0\0'+b''.join(bytes([len(p)])+p.encode() for p in n.split('.'))+b'\0\0\1\0\1'
def name(b,i):
    o=[];j=None
    while b[i]:
        if b[i]&0xc0==0xc0: j=j or i+2; i=((b[i]&63)<<8)|b[i+1]; continue
        o.append(b[i+1:i+1+b[i]].decode('latin1')); i+=1+b[i]
    return '.'.join(o),(j or i+1)
def ask(s,n):
    e=''
    for t in range(4):
        try:
            u=S[s]+'?dns='+base64.urlsafe_b64encode(q(n)).decode().rstrip('=')
            b=urllib.request.urlopen(urllib.request.Request(u,headers={'accept':'application/dns-message','User-Agent':'curl/8'}),timeout=20).read()
            rc=b[3]&15; an=struct.unpack('>H',b[6:8])[0]; _,i=name(b,12); i+=4; A=[];C=[]
            for _ in range(an):
                _,i=name(b,i); ty,_,ttl,l=struct.unpack('>HHIH',b[i:i+10]); i+=10
                if ty==1:A.append('.'.join(map(str,b[i:i+4])))
                if ty==5:C.append(name(b,i)[0])
                i+=l
            return rc,A,C
        except Exception as x: e=str(x)[:50]; time.sleep(1+t)
    return 'err',[e],[]
def blocked(s,r):
    rc,A,C=r
    if rc=='err': return 'error'
    if s=='cloudflare': return 'blocked' if '0.0.0.0' in A else 'found' if A else 'none'
    if s=='adguard': return 'blocked' if any(a.startswith('94.140.14.') for a in A) or '0.0.0.0' in A else 'found' if A else 'none'
    if s=='opendns': return 'blocked' if any(a.startswith(('146.112.61.','146.112.255.')) for a in A) else 'found' if A else 'none'
    return 'found' if A else 'nx' if rc==3 else 'none'      # cleanbrowsing: NXDOMAIN; compared with 'plain'
if __name__=='__main__':
    L=[l.strip() for l in open(sys.argv[1]) if l.strip()]
    with cf.ThreadPoolExecutor(24) as ex:
        for n,r in zip(L,ex.map(lambda n:{s:ask(s,n) for s in S},L)):
            p=r['plain'];live=p[0]==0 and p[1] and '0.0.0.0' not in p[1]
            print(n,'live' if live else 'dead',*(f"{s}={'no-address' if not live else 'refused' if blocked(s,r[s]) in ('blocked','nx') else blocked(s,r[s])}" for s in S if s!='plain'),flush=True)
