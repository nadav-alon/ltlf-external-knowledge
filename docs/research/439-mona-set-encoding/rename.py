# Rename each bound _ekposN to a name keyed by its paren depth (disjoint sibling scopes reuse names).
import re, sys
src = open(sys.argv[1]).read()
out=[]; depth=0; stack=[]  # stack of dicts per depth: old->new
binders={}  # active mapping old->new with depth
tok = re.compile(r'\(|\)|(ex1|all1) (_ekpos\d+):|_ekpos\d+|[^()_ea]+|[ea_]')
active=[]  # list of (depth, old, new)
i=0
for m in tok.finditer(src):
    t=m.group(0)
    if t=='(':
        depth+=1; out.append(t)
    elif t==')':
        # close scopes opened at this depth
        while active and active[-1][0]==depth: active.pop()
        depth-=1; out.append(t)
    elif m.group(1):
        old=m.group(2); new=f"_d{depth}"
        # if new already active (enclosing binder at same depth), add suffix
        n=0
        while any(a[2]==new for a in active): n+=1; new=f"_d{depth}_{n}"
        active.append((depth,old,new)); out.append(f"{m.group(1)} {new}:")
    elif t.startswith('_ekpos'):
        for a in reversed(active):
            if a[1]==t: out.append(a[2]); break
        else: raise SystemExit("unbound "+t)
    else: out.append(t)
open(sys.argv[2],'w').write(''.join(out))
