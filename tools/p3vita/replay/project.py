#!/usr/bin/env python3
"""Offline check of the replay reader: projects the DATE group's pass-2 meshes (pass 1 with a second argument) with main.c's parsing, CPU skinning and camera maths.

    project.py CAPTURE.p3f [1|all]   (all: every mesh draw, each with the camera current at its record; prints the clip w range)
"""
import struct,sys
d=open(sys.argv[1],'rb').read();o=0;assets=0;geo={};cam=None;p1=[];p2=[];seen=False;every=[]
while o<len(d):
    tag,size=struct.unpack_from('<II',d,o);p=o+8;o=p+size
    if tag==13: assets+=1
    elif tag==14:
        h=struct.unpack_from('<15I',d,p);a=p+92;pos=a;a+=sum(h[5:10]);tri=a;a+=h[10];s2b=a;a+=h[12];bi=a;a+=h[13];bw=a
        geo[assets]=(h,pos,tri,s2b,bi,bw);assets+=1
    elif tag==6: cam=struct.unpack_from('<II16f2f2f3f',d,p)
    elif tag in(9,10):
        if struct.unpack_from('<8B9I',d,p)[10]==0xffffff and not p2: seen=True;p1=[]
    if tag==8: every.append((p,struct.unpack_from('<6I16f',d,p+68),cam))
    if tag==8 and seen:
        s=struct.unpack_from('<8B9I',d,p);m=struct.unpack_from('<6I16f',d,p+68)
        if s[7] and p1: p2.append((p,m))
        elif s[9]==0x37fb and not p2: p1.append((p,m))
def rw(m,v): return [v[0]*m[i]+v[1]*m[4+i]+v[2]*m[8+i]+m[12+i] for i in range(3)]
def use(cam):
    global l,vw,n,f,view,A,B
    l=cam[2:18];vw=cam[18:20];n,f=cam[22],cam[23]
    view=[[l[j*4+i] for i in range(3)]+[-(l[12]*l[j*4]+l[13]*l[j*4+1]+l[14]*l[j*4+2])] for j in range(3)]
    A=(f+n)/(f-n);B=-2*f*n/(f-n)
use(cam)
def clip(w):
    c=[sum(view[j][i]*w[i] for i in range(3))+view[j][3] for j in range(3)]
    return (-c[0]/vw[0], c[1]/vw[1], A*c[2]+B, c[2])
tot=0
mode=sys.argv[2] if len(sys.argv)>2 else ''
for k,(p,m,*c) in enumerate(every if mode=='all' else [(p,m,cam) for p,m in (p1 if mode else p2)]):
    use(c[0])
    g,mat,fi,ic,sec,bc=m[:6];world=m[6:22];h,pos,tri,s2b,bi,bw=geo[g]
    nodes=p+156
    ws=[]
    for v in range(h[0]):
        P=struct.unpack_from('<3f',d,pos+12*v)
        if bc and h[11]:
            S=[0,0,0]
            for kk in range(4):
                b=d[bi+4*v+kk];w=struct.unpack_from('<f',d,bw+16*v+4*kk)[0]
                if w==0 or b>=bc: continue
                q=rw(struct.unpack_from('<16f',d,nodes+64*b),rw(struct.unpack_from('<16f',d,s2b+64*b),P))
                S=[S[i]+w*q[i] for i in range(3)]
            ws.append(S)
        else: ws.append(rw(world,P))
    xs=[];ys=[];behind=0;wr=[]
    for w in ws:
        c=clip(w);wr.append(c[3])
        if c[3]<=0: behind+=1;continue
        xs.append(480+480*c[0]/c[3]);ys.append(272-272*c[1]/c[3])
    tot+=ic
    box='x %.0f..%.0f y %.0f..%.0f'%(min(xs),max(xs),min(ys),max(ys)) if xs else 'all behind'
    print(k,'geo',g,'verts',h[0],'idx',ic,'behind',behind,'w %.0f..%.0f'%(min(wr),max(wr)),box)
print('pass1',len(p1),'pass2',len(p2),'pass2 indices',tot)
