#!/usr/bin/env python3
"""Create the Lumen prism boot logo as a high-quality 24-bit BMP (Python stdlib only)."""
import array, math, os, struct, sys
OUT=sys.argv[1] if len(sys.argv)>1 else "extras/Logo.bmp"
W,H,S=640,420,2
RW,RH=W*S,H*S
px=array.array("I",[0x0B1020])*(RW*RH)
def put(x,y,c,a=255):
    if 0<=x<RW and 0<=y<RH:
        i=y*RW+x;o=px[i];q=255-a
        px[i]=((((c>>16)&255)*a+((o>>16)&255)*q)//255<<16)|((((c>>8)&255)*a+((o>>8)&255)*q)//255<<8)|(((c&255)*a+(o&255)*q)//255)
def color(t):
    a=(125,235,255);b=(101,169,255);c=(196,160,255)
    p,q,u=(a,b,t/.52) if t<.52 else (b,c,(t-.52)/.48)
    v=[round(p[i]*(1-u)+q[i]*u) for i in range(3)]
    return v[0]<<16|v[1]<<8|v[2]
def line(x0,y0,x1,y1,c,w=2,a=255):
    x0=int(x0*S);y0=int(y0*S);x1=int(x1*S);y1=int(y1*S);n=max(abs(x1-x0),abs(y1-y0),1);r=max(1,int(w*S/2))
    for k in range(n+1):
        x=round(x0+(x1-x0)*k/n);y=round(y0+(y1-y0)*k/n)
        for yy in range(y-r,y+r+1):
            for xx in range(x-r,x+r+1):
                if (xx-x)**2+(yy-y)**2<=r*r:put(xx,yy,c,a)
def polygon(points,c,a):
    p=[(x*S,y*S) for x,y in points]
    for y in range(min(v[1] for v in p),max(v[1] for v in p)+1):
        hits=[]
        for i in range(len(p)):
            x1,y1=p[i];x2,y2=p[(i+1)%len(p)]
            if y1!=y2 and min(y1,y2)<=y<max(y1,y2):hits.append(int(x1+(y-y1)*(x2-x1)/(y2-y1)))
        hits.sort()
        for i in range(0,len(hits)-1,2):
            for x in range(hits[i],hits[i+1]+1):put(x,y,c,a)
for y in range(RH):
    for x in range(RW):
        d=math.sqrt(((x/RW-.5)*1.25)**2+((y/RH-.46)*1.25)**2)
        a=max(0,int((1-d)*22))
        if a:put(x,y,0x20345a,a)
polygon([(320,48),(505,345),(135,345)],0x1b2c4b,72)
for a,b in [((320,48),(505,345)),((505,345),(135,345)),((135,345),(320,48))]:
    for w,a0 in ((16,12),(9,24),(4,70),(2,255)):
        for k in range(100):
            t=k/99;c=color(t)
            line(a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t,a[0]+(b[0]-a[0])*(t+.001),a[1]+(b[1]-a[1])*(t+.001),c,w,a0)
for a,b in [((320,48),(320,345)),((320,48),(225,345)),((320,48),(415,345)),((225,345),(320,195)),((320,195),(415,345))]:line(*a,*b,0x7debff,2,190)
line(135,345,505,345,0xc4a0ff,2,235)
font={"L":("10000","10000","10000","10000","10000","10000","11111"),"U":("10001","10001","10001","10001","10001","10001","01110"),"M":("10001","11011","10101","10101","10001","10001","10001"),"E":("11111","10000","10000","11110","10000","10000","11111"),"N":("10001","11001","10101","10011","10001","10001","10001"),"O":("01110","10001","10001","10001","10001","10001","01110"),"S":("01111","10000","10000","01110","00001","00001","11110")}
word="LUMEN OS";scale=3;cw=6*scale;start=(RW-(len(word)*cw-3)*S)//2
for ci,ch in enumerate(word):
    if ch==" ":continue
    for yy,row in enumerate(font[ch]):
        for xx,on in enumerate(row):
            if on=="1":
                c=color((ci+xx/5)/8)
                for y in range((380+yy*scale)*S,(380+(yy+1)*scale)*S):
                    for x in range(start+(ci*cw+xx*scale)*S,start+(ci*cw+(xx+1)*scale)*S):put(x,y,c)
small=array.array("I",[0])*(W*H)
for y in range(H):
    for x in range(W):
        s=[px[(y*2+dy)*RW+x*2+dx] for dy in (0,1) for dx in (0,1)]
        small[y*W+x]=sum((sum((c>>sh)&255 for c in s)//4)<<sh for sh in (16,8,0))
stride=(W*3+3)&~3;body=bytearray()
for y in range(H-1,-1,-1):
    row=bytearray()
    for x in range(W):
        c=small[y*W+x];row.extend((c&255,(c>>8)&255,(c>>16)&255))
    row.extend(b"\0"*(stride-len(row)));body.extend(row)
header=b"BM"+struct.pack("<IHHI",54+len(body),0,0,54)+struct.pack("<IiiHHIIiiII",40,W,H,1,24,0,len(body),2835,2835,0,0)
os.makedirs(os.path.dirname(OUT) or ".",exist_ok=True)
with open(OUT,"wb") as f:f.write(header);f.write(body)
print("Generated %s (640x420, 24-bit BMP)"%OUT)
