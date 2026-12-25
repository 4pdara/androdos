#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Host names written in the published libraries (AAR, JAR) of ad networks
(docs/BLOCKING-PLAN.md). Downloads the newest version of each library and its
own dependencies from the public Maven servers, keeps nothing of them.

  python3 -I ad-sdk-hosts.py ad-sdks.txt out.json

Hidden (encoded) names are not found: a library without a name here is not one
without servers.
"""
import re,struct,io,zipfile,json,sys,urllib.request,concurrent.futures as cf
REPOS=['https://repo1.maven.org/maven2/','https://dl.google.com/dl/android/maven2/','https://artifact.bytedance.com/repository/pangle/','https://dl-maven-android.mintegral.com/repository/mbridge_android_sdk_oversea/','https://artifactory.bidmachine.io/bidmachine/','https://android-sdk.is.com/','https://verve.jfrog.io/artifactory/verve-gradle-release/','https://repo.pubmatic.com/artifactory/public-repos/','https://maven.ogury.co/','https://sdk.tapjoy.com/','https://s3.amazonaws.com/smaato-sdk-releases/','https://cboost.jfrog.io/artifactory/chartboost-ads/','https://imobile.github.io/adnw-sdk-android/','https://imobile-maio.github.io/maven/','https://artifactory.appodeal.com/appodeal-public/','https://android-sdk.criteo.com/','https://jitpack.io/','https://adcolony.bintray.com/AdColony/','https://teads.jfrog.io/artifactory/SDKAndroid-maven-prod/','https://dl.appnext.com/','https://developer.huawei.com/repo/','https://taboolapublic.jfrog.io/artifactory/mobile-release/','https://jfrog.anythinktech.com/artifactory/overseas_sdk/','https://artifactory.superawesome.tv/artifactory/publicsdk/','https://maven.pkg.jetbrains.space/','https://maven.kidoz.net/','https://mobilefuse.jfrog.io/artifactory/mobilefuse-android-sdk/']
SKIP=('androidx','org.jetbrains','com.android.','com.google.android.material','com.google.code','com.squareup','io.ktor','org.jacoco','com.google.protobuf','junit','com.google.dagger','javax','com.google.errorprone','com.google.guava','io.coil','com.airbnb','com.github.bumptech','org.slf4j','io.grpc')
def get(u,t=90): return urllib.request.urlopen(urllib.request.Request(u,headers={'User-Agent':'Mozilla/5.0'}),timeout=t).read()
def find(g,a,v,ext):
    for r in REPOS:
        try: d=get(f"{r}{g.replace('.','/')}/{a}/{v}/{a}-{v}.{ext}",60)
        except Exception: continue
        if (ext=='pom' and b'<project' in d) or d[:2]==b'PK': return d,r
    return None,None
def release(g,a):
    for r in REPOS:
        try: m=get(f"{r}{g.replace('.','/')}/{a}/maven-metadata.xml",30).decode()
        except Exception: continue
        x=re.search('<release>([^<]*)',m) or re.search('<latest>([^<]*)',m)
        if x: return x[1]
        x=re.findall('<version>([^<]*)',m)
        if x: return x[-1]
def strings(c):
    if c[:4]!=b'\xca\xfe\xba\xbe': return []
    n=struct.unpack('>H',c[8:10])[0]; i=10; k=1; o=[]
    while k<n:
        t=c[i]
        if t==1: l=struct.unpack('>H',c[i+1:i+3])[0]; o.append(c[i+3:i+3+l]); i+=3+l
        elif t in(3,4,9,10,11,12,17,18): i+=5
        elif t in(5,6): i+=9; k+=1
        elif t in(7,8,16,19,20): i+=3
        elif t==15: i+=4
        else: break
        k+=1
    return o
TLD='com|net|org|io|co|tv|ru|cn|app|dev|me|mobi|de|eu|info|ai|gg|ms|cloud|il|us|uk|fr|jp|in|sg|media|link|bid|biz|ly|sh|to|xyz|network|games|studio|tech|cc'
H=re.compile(rb'(?<![A-Za-z0-9._@$-])((?:[a-z0-9%][a-z0-9%-]{0,60}\.){1,5}(?:'+TLD.encode()+rb'))(?![A-Za-z0-9._-])')
def scan(d,o,tag):
    for n in (z:=zipfile.ZipFile(io.BytesIO(d))).namelist():
        if n.endswith('/'): continue
        b=z.read(n)
        if n.endswith('.class'): S=strings(b)
        elif n.endswith(('.jar','.zip')): scan(b,o,tag); continue
        else: S=[b]
        for s in S:
            for h in H.findall(s): 
                u=b'://' in s and (b'://'+h) in s
                o.setdefault(h.decode(),set()).add('url' if u else 'str')
def lib(coord):
    q=[tuple(coord.split(':'))]; seen=set(); o={}; got=[]; miss=[]
    root=q[0][0]
    while q and len(seen)<60:
        g,a,v=q.pop(); 
        if (g,a) in seen: continue
        seen.add((g,a)); v=v.strip('[]').split(',')[-1]
        p,_=find(g,a,v,'pom'); d=None
        order=['aar','jar'] if not p or b'<packaging>jar' not in p else ['jar','aar']
        if p and b'<packaging>pom' in p: order=[]
        for e in order:
            d,r=find(g,a,v,e)
            if d: break
        if d: 
            got.append(f'{g}:{a}:{v} {len(d)}')
            try: scan(d,o,a)
            except Exception as x: miss.append(f'{a} {x}')
        elif order: miss.append(f'{g}:{a}:{v}')
        if p:
            p=p.decode(errors='replace'); p=re.sub(r'<dependencyManagement>.*?</dependencyManagement>','',p,flags=re.S)
            for dep in re.findall(r'<dependency>(.*?)</dependency>',p,re.S):
                f=lambda t:(re.search(f'<{t}>([^<]*)',dep) or [0,''])[1].strip()
                G,A,V=f('groupId').replace('${project.groupId}',g),f('artifactId'),f('version').replace('${project.version}',v)
                if f('scope') in('test','provided') or G.startswith(SKIP) or not V or '$' in V: continue
                if G.startswith('com.google.android.gms') and 'ads' not in A: continue
                q.append((G,A,V))
    return coord,got,miss,{h:sorted(s) for h,s in sorted(o.items())}
if __name__=='__main__':
    C=[l.split('#')[0].strip() for l in open(sys.argv[1])]; C=[c for c in C if c]
    def one(c):
        try:
            if c.count(':')==1:
                v=release(*c.split(':'))
                if not v: return c,[],['no version found'],{}
                c+=':'+v
            return lib(c)
        except Exception as e: return c,[],[repr(e)],{}
    with cf.ThreadPoolExecutor(8) as ex: json.dump([dict(zip(('sdk','got','missing','hosts'),r)) for r in ex.map(one,C)],open(sys.argv[2],'w'),indent=1)
