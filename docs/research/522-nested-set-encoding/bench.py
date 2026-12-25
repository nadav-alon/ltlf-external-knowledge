# bench.py PATTERN ENCODINGS TIMEOUT : run mona -q -w -n on m/PATTERN*.ENC.mona, append to results.tsv
import glob,os,re,subprocess,sys,time,resource,hashlib
S=os.path.dirname(os.path.abspath(__file__)); pat,encs,T=sys.argv[1],sys.argv[2],float(sys.argv[3])
for phi in sorted(glob.glob(f'{S}/phi/{pat}')):
    b=os.path.basename(phi)
    for e in encs:
        f=f'{S}/m/{b}.{e}.mona'; t=open(f).read()
        nv=len(set(re.findall(r'_ek(?:pos|set)\d+',t)))+(len(re.search(r'var2 (.*?);',t)[1].split(',')) if 'var2' in t else 0)
        t0=time.time(); o=open(f'{S}/out.txt','wb')
        p=subprocess.Popen(['/usr/bin/time','-f','RSS %M','timeout',str(T),'stdbuf','-o0','mona','-q','-w','-n',f],stdout=o,stderr=subprocess.PIPE)
        err=p.communicate()[1].decode(errors='replace'); dt=time.time()-t0; o.close()
        out=open(f'{S}/out.txt',errors='replace').read(); m=re.search(r'RSS (\d+)',err); rss=int(m[1])//1024
        st=re.search(r'DFA for formula.*?states?:? *(\d+)|Automaton has (\d+) states',out); 
        body=out
        if p.returncode==0:
            r='ok'; h=hashlib.md5(out.encode()).hexdigest()[:8]
        elif p.returncode==124: r='timeout'; h='-'
        else: r=f'rc{p.returncode}:'+(re.sub(r'\s+',' ',(out[-160:]+' '+err)).strip())[-220:]; h='-'
        line='\t'.join(map(str,[b,e,nv,f'{dt:.2f}',rss,h,r])); print(line,flush=True); open(f'{S}/results.tsv','a').write(line+'\n')
