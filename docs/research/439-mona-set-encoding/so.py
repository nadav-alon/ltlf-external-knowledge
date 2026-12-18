# Parse encode_mirror's FO M2L-Str dump back into a hash-consed past-formula DAG,
# then emit the set-variable form: one ex2 set per distinct temporal subformula,
# defined by its one-step recurrence.  Usage: so.py in.mona out.mona
import re, sys
sys.setrecursionlimit(100000)
TOK = re.compile(r'\s*(<=>|=>|<=|>=|[()~&|:=<>;,-]|[A-Za-z_][A-Za-z0-9_\']*|\d+)')
def lex(s):
    out=[]; i=0
    while i < len(s):
        m = TOK.match(s, i)
        if not m:
            if s[i:].strip()=='' : break
            raise SystemExit('lex at '+s[i:i+40])
        out.append(m.group(1)); i = m.end()
    return out
NODES={}; ORDER=[]
def mk(*key):
    if key not in NODES: NODES[key]=len(ORDER); ORDER.append(key)
    return NODES[key]
class P:
    def __init__(s,t): s.t=t; s.i=0
    def pk(s,k=0): return s.t[s.i+k]
    def eat(s,x=None):
        v=s.t[s.i]
        if x is not None and v!=x: raise SystemExit(f'expected {x} got {v} at {s.i}: {" ".join(s.t[s.i-5:s.i+10])}')
        s.i+=1; return v
    def skip_upto(s,x):  # skip tokens until x at depth 0 (consumes x)
        d=0
        while True:
            v=s.eat()
            if v==x and d==0: return
            if v=='(': d+=1
            elif v==')': d-=1
            elif v==x and d==0: return
    def f(s):  # parse one Trans output; returns node id
        s.eat('(')
        a=s.pk()
        if a=='true' and s.pk(1)==')': s.eat(); s.eat(')'); return mk('tt')
        if a=='false' and s.pk(1)==')': s.eat(); s.eat(')'); return mk('ff')
        if a=='true' and s.pk(1)=='&':
            s.eat(); kids=[]
            while s.pk()=='&': s.eat(); kids.append(s.f())
            s.eat(')'); return mk('and',*kids)
        if a=='false' and s.pk(1)=='|':
            s.eat(); kids=[]
            while s.pk()=='|': s.eat(); kids.append(s.f())
            s.eat(')'); return mk('or',*kids)
        if a=='~' and s.t[s.i+1:s.i+6]==['(', s.pk(2), '=', '0', ')']:  # strong Y
            s.i+=6; s.eat('&'); s.eat('('); s.eat('ex1'); s.eat(); s.eat(':'); s.skip_upto('&')
            c=s.f(); s.eat(')'); s.eat(')'); return mk('Y',c)
        if a=='~':
            s.eat(); c=s.f(); s.eat(')'); return mk('not',c)
        if a=='(' and s.t[s.i+2:s.i+5]==['=','0',')']:  # weak Y
            s.i+=5; s.eat('|'); s.eat('('); s.eat('ex1'); s.eat(); s.eat(':'); s.skip_upto('&')
            c=s.f(); s.eat(')'); s.eat(')'); return mk('wY',c)
        if a in ('ex1','all1'):
            q=s.eat(); s.eat(); s.eat(':'); s.eat(); s.eat('<='); s.eat()  # J<=P
            if q=='ex1':
                s.eat('&'); c1=s.f()
                if s.pk()==')': s.eat(')'); return mk('O',c1)
                s.eat('&'); s.eat('('); s.eat('all1'); s.eat(); s.eat(':'); s.eat('(')
                s.eat(); op=s.eat(); s.skip_upto(')'); s.eat('=>'); c2=s.f(); s.eat(')'); s.eat(')')
                return mk('S',c2,c1) if op=='>' else mk('ST',c1,c2)  # S(f1,f2)=mirror f1 U f2: f2 at j; ST(f1,f2): f1 at j
            s.eat('=>')
            if s.pk()=='(' and s.pk(1)=='(' :
                pass
            # Trigger: (A | (ex1 K: (K>J & K<=P) & B))  vs Hist of something
            save=s.i
            if s.pk()=='(' :
                s.eat('('); 
                try:
                    c2=s.f()
                    if s.pk()=='|' and s.pk(1)=='(' and s.pk(2)=='ex1':
                        s.eat('|'); s.eat('('); s.eat('ex1'); s.eat(); s.eat(':'); s.eat('('); s.skip_upto(')'); s.eat('&')
                        c1=s.f(); s.eat(')'); s.eat(')'); s.eat(')'); return mk('T',c1,c2)
                except SystemExit: pass
                s.i=save
            c=s.f(); s.eat(')'); return mk('H',c)
        if a=='(':  # binary (A op B)
            x=s.f(); op=s.eat(); y=s.f(); s.eat(')')
            return mk({'=>':'imp','<=>':'iff','|':'or','&':'and'}[op],x,y)
        # atom (P in A)
        s.eat(); s.eat('in'); ap=s.eat(); s.eat(')'); return mk('ap',ap)
src=open(sys.argv[1]).read()
hdr,body=src.split('ex1',1)
t=lex('ex1'+body)
p=P(t); p.eat('ex1'); p.eat(); p.eat(':'); p.eat('('); p.skip_upto(')'); p.eat('&')
root=p.f(); p.eat(';')
TEMP={'Y','wY','O','H','S','T','ST'}
temps=[n for n,k in enumerate(ORDER) if k[0] in TEMP]
def E(n,pos):
    k=ORDER[n]; o=k[0]
    if o=='ap': return f'({pos} in {k[1]})'
    if o=='tt': return 'true'
    if o=='ff': return 'false'
    if o in TEMP: return f'({pos} in _eks{n})'
    if o=='not': return f'(~{E(k[1],pos)})'
    if o=='and': return '(' + ' & '.join(E(c,pos) for c in k[1:]) + ')'
    if o=='or': return '(' + ' | '.join(E(c,pos) for c in k[1:]) + ')'
    if o=='imp': return f'({E(k[1],pos)} => {E(k[2],pos)})'
    if o=='iff': return f'({E(k[1],pos)} <=> {E(k[2],pos)})'
    raise SystemExit(o)
prev=lambda n: f'(ex1 _ekq: _ekq=_ekp-1 & (_ekq in _eks{n}))'
def D(n):
    k=ORDER[n]; o=k[0]; p='_ekp'; z='(_ekp=0)'
    if o=='Y':  return f'(~{z} & (ex1 _ekq: _ekq=_ekp-1 & {E(k[1],"_ekq")}))'
    if o=='wY': return f'({z} | (ex1 _ekq: _ekq=_ekp-1 & {E(k[1],"_ekq")}))'
    if o=='O':  return f'({E(k[1],p)} | (~{z} & {prev(n)}))'
    if o=='H':  return f'({E(k[1],p)} & ({z} | {prev(n)}))'
    if o=='S':  return f'({E(k[2],p)} | ({E(k[1],p)} & ~{z} & {prev(n)}))'
    if o=='T':  return f'({E(k[2],p)} & ({E(k[1],p)} | {z} | {prev(n)}))'   # T(f1,f2)
    if o=='ST': return f'({E(k[2],p)} & ({E(k[1],p)} | (~{z} & {prev(n)})))' # ST(f1,f2)
sets=', '.join(f'_eks{n}' for n in temps)
cons=' & '.join(f'(all1 _ekp: (_ekp in _eks{n}) <=> {D(n)})' for n in temps) or 'true'
out=hdr + (f'ex2 {sets}: ' if temps else '') + f'{cons} & (ex1 _ekl: (all1 _ekr: _ekr<=_ekl) & {E(root,"_ekl")});\n'
open(sys.argv[2],'w').write(out)
print(f'nodes={len(ORDER)} temporal={len(temps)} bytes={len(out)}', file=sys.stderr)
