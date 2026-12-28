"""Checks AZW3 files against the EPUBs they were made from: every word, page, link, chapter and picture. Shares no code with the converter."""
import html,os,posixpath,re,struct,sys,zipfile,urllib.parse as U,xml.dom.minidom as X
from html.parser import HTMLParser
def be(f,b,o): return struct.unpack_from('>'+f,b,o)[0]
def records(d):
    n=be('H',d,76);o=[be('I',d,78+8*i) for i in range(n)]+[len(d)]
    return [d[o[i]:o[i+1]] for i in range(n)]
def unpalm(s):
    o=bytearray();i=0
    while i<len(s):
        c=s[i];i+=1
        if 1<=c<=8: o+=s[i:i+c];i+=c
        elif c<128:o.append(c)
        elif c>=192:o+=bytes((32,c^128))
        else:
            c=c<<8|s[i];i+=1;m=(c>>3)&0x7ff;n=(c&7)+3
            assert 0<m<=len(o),'bad distance'
            for _ in range(n):o.append(o[-m])
    return bytes(o)
def trail(r,flags):
    n=0;f=flags>>1
    while f:
        if f&1:
            v=0;s=0;p=len(r)-n-1
            while True:
                b=r[p];v|=(b&127)<<s;s+=7;p-=1
                if b&128 or s>=28:break
            n+=v
        f>>=1
    if flags&1:n+=(r[len(r)-n-1]&3)+1
    return n
def vwi(b,p):
    v=0;q=p
    while True:
        c=b[q] if q<len(b) else 128;q+=1;v=v<<7|c&127
        if c&128:return v,q
def index(R,i):
    h=R[i];assert h[:4]==b'INDX';n=be('I',h,24);tagx=be('I',h,180);nc=be('I',h,52)
    assert h[tagx:tagx+4]==b'TAGX';tl=be('I',h,tagx+4);cb=be('I',h,tagx+8)
    T=[tuple(h[tagx+12+4*k:tagx+16+4*k]) for k in range((tl-12)//4)]
    cn=b''
    out=[]
    cnc={}
    for k in range(nc):
        r=R[i+1+n+k];p=0
        while p<len(r):
            l,q=vwi(r,p)
            if not l:break
            cnc[p+k*0x10000]=r[q:q+l];p=q+l
    for k in range(n):
        r=R[i+1+k];x=be('I',r,20);c=be('I',r,24);assert r[x:x+4]==b'IDXT'
        P=[be('H',r,x+4+2*j) for j in range(c)]+[x]
        for j in range(c):
            e=r[P[j]:P[j+1]];l=e[0];name=e[1:1+l];ctl=e[1+l:1+l+cb];p=1+l+cb;ci=0;todo=[]
            for tag,vpe,mask,end in T:
                if end:ci+=1;continue
                v=ctl[ci]&mask
                if not v:continue
                if v==mask and bin(mask).count('1')>1:
                    q,p=vwi(e,p);todo.append((tag,vpe,None,q))
                else:
                    s=mask
                    while not s&1:s>>=1;v>>=1
                    todo.append((tag,vpe,v,None))
            t={}
            for tag,vpe,cnt,nb in todo:
                L=[]
                if cnt is not None:
                    for _ in range(cnt*vpe):q,p=vwi(e,p);L.append(q)
                else:
                    st=p
                    while p<st+nb:q,p=vwi(e,p);L.append(q)
                t[tag]=L
            out.append((name,t))
    return T,out,cnc,(h,n,nc)
def load(path):
    d=open(path,'rb').read();R=records(d);r=R[0];n=be('H',r,8);fl=be('I',r,0xf0);txt=b''
    for i in range(1,n+1):
        x=R[i];t=trail(x,fl);u=unpalm(x[:len(x)-t] if t else x)
        txt+=u
    return d,R,txt,{k:be('I',r,o) for k,o in dict(length=4,ncx=0xf4,frag=0xf8,skel=0xfc,datp=0x100,guide=0x104,fdst=0xc0,nfdst=0xc4,first=0x6c,nonbook=0x50).items()}
class T(HTMLParser):
    def __init__(s):super().__init__(convert_charrefs=True);s.o=[];s.skip=0;s.body=0
    def handle_starttag(s,t,a):
        if t in('script','style','title','svg'):s.skip+=1
        if t=='body':s.body=1
    def handle_endtag(s,t):
        if t in('script','style','title','svg') and s.skip:s.skip-=1
        if t=='body':s.body=0
    def handle_startendtag(s,t,a):pass
    def handle_data(s,d):
        if s.body and not s.skip:s.o.append(d)
def words(x):
    p=T();p.feed(x);p.close();return re.sub(r'\s+','',''.join(p.o))
def b32(s):return int(s,32)
def check(ep,az):
    z=zipfile.ZipFile(ep);opf=re.search(r'full-path="([^"]+)"',z.read('META-INF/container.xml').decode()).group(1);o=z.read(opf).decode('utf8');base=posixpath.dirname(opf)
    items={}
    for m in re.findall(r'<item\b[^>]*>',o):
        a=dict(re.findall(r'([\w-]+)="([^"]*)"',m));items.setdefault(a['id'],[]).append(posixpath.normpath(posixpath.join(base,U.unquote(html.unescape(a['href'])))))
    spine=[items[i].pop(0) for i in re.findall(r'<itemref[^>]*idref="([^"]+)"',o)]
    d,R,t,H=load(az);r=R[0]
    assert len(t)==H['length'],'text length';f=R[H['fdst']];n=be('I',f,8);assert n==H['nfdst'] and be('I',f,12+8*n-4)==len(t),'FDST'
    F0=be('I',f,16);_,sk,_,_=index(R,H['skel']);_,fr,cnc,_=index(R,H['frag']);_,nc,lab,_=index(R,H['ncx'])
    assert len(sk)==len(spine),'pages';k=0;pages=[];starts=[]
    for i,(name,x) in enumerate(sk):
        at,ln=x[6][0],x[6][1];p=at+ln;page=t[at:p];assert p<=F0
        for _ in range(x[1][0]):
            nm,y=fr[k];ins=int(nm);L=y[6][1];assert y[3]==[i] and y[4]==[k] and y[6][0]==p-at-ln,(i,k,y)
            sel=re.fullmatch(rb"P-//\*\[@aid='(\w+)'\]",cnc[y[2][0]]).group(1);q=ins-at
            before=page[:q];tag=before.rfind(b'aid="'+sel+b'"');assert tag>=0,'aid not before insert point'
            page=page[:q]+t[p:p+L]+page[q:];starts.append((ins,L));p+=L;k+=1
        pages.append(page.decode('utf8'))
        import xml.dom.minidom as X;X.parseString(page)
    assert k==len(fr) and p==F0,'fragments'
    for path,page in zip(spine,pages):
        a=words(z.read(path).decode('utf8'));b=words(page);assert a==b,(path,len(a),len(b),next((a[i-40:i+40],b[i-40:i+40]) for i in range(min(len(a),len(b))) if a[i]!=b[i]) if a[:min(len(a),len(b))]!=b[:min(len(a),len(b))] else 'length')
    whole=''.join(pages).encode();assert len(whole)==F0
    links=re.findall(rb'kindle:pos:fid:(\w{4}):off:(\w{10})',t);
    for a,b in links:assert b32(a)<len(starts) and b32(b)<=starts[b32(a)][1],'link'
    good=0
    for nm,x in nc:
        at=x[1][0];fi,off=x[6];assert starts[fi][0]+off==at;w=words('<body>'+whole[at:at+3000].decode('utf8','ignore'));l=re.sub(r'\s+','',lab[x[3][0]].decode());good+=l.lower()[:12] in w.lower()
        assert whole[at:at+1]==b'<' or off==0,(at,whole[at-20:at+20])
    emb=[b32(e) for e in re.findall(rb'kindle:embed:(\w{4})',t)];last=H['fdst'];nimg=last-H['first'] if H['first']!=0xffffffff else 0;assert all(1<=e<=nimg for e in emb),'picture'
    # One clear pixel stands for a picture that couldn't be used: only right when it isn't in the EPUB, or is a drawing.
    names={x.lower() for x in z.namelist()};gone=set()
    for path in spine:
        for m in re.findall(r'<(?:img|image)\b[^>]*?(?:src|href)=["\']([^"\']+)',z.read(path).decode('utf8')):
            m=posixpath.normpath(posixpath.join(posixpath.dirname(path),U.unquote(html.unescape(m)))).lower()
            if m not in names or m.endswith('.svg'):gone.add(m)
    blank=sum(len(x)==43 and x[:4]==b'GIF8' for x in R[H['first']:last]) if nimg else 0;assert blank<=len(gone),('blank pictures',blank,len(gone))
    # The type that makes a Kindle take the cover from the file, and the small cover for its library.
    e=r.find(b'EXTH');q=e+12;E={}
    for _ in range(be('I',r,e+8)):
        k,l=be('I',r,q),be('I',r,q+4);E.setdefault(k,r[q+8:q+l]);q+=l
    assert E[501]==b'PDOC' and len(E[113])==36,'type'
    if 201 in E:
        c,s=(R[H['first']+be('I',E[k],0)] for k in (201,202));assert s[:3]==b'\xff\xd8\xff' and len(s)>400,'small cover'
        sof=next(m for m in re.finditer(rb'\xff[\xc0-\xc2]\x00.\x08',s,re.S));assert be('H',s,sof.end())<=500,'small cover size'
    nf=[b32(e) for e in re.findall(rb'kindle:flow:(\w{4})',t)];assert all(1<=e<n for e in nf)
    print('ok %-46s pages %d fragments %d (largest %d) chapters %d (%d start with their title) links %d pictures %d styles %d text %d file %d of %d'%(os.path.basename(az)[:46],len(sk),len(fr),max(L for _,L in starts),len(nc),good,len(links),nimg,n-1,len(t),len(d),os.path.getsize(ep)))
bad=0
for a in sys.argv[3:]:
    try:check(f'{sys.argv[1]}/{a}.epub',f'{sys.argv[2]}/{a}.azw3')
    except Exception:
        import traceback;bad=1;print('BAD',a);traceback.print_exc(limit=-2,file=sys.stdout)
sys.exit(bad)
