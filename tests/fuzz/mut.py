import random,subprocess,sys,glob,os
T=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..')
files=glob.glob(T+'/fixtures/*.mp4')+glob.glob(T+'/fixtures/*.avi')+glob.glob(T+'/data/*.mp4')
random.seed(int(sys.argv[1]) if len(sys.argv)>1 else 1)
N=int(sys.argv[2]) if len(sys.argv)>2 else 300
bad={}
for it in range(N):
    f=random.choice(files); d=bytearray(open(f,'rb').read())
    if len(d)>3_000_000: d=d[:3_000_000]
    # header-biased mutations: first 4KB and last 4KB-ish region (moov/idx1)
    for _ in range(random.randint(1,6)):
        r=random.random()
        if r<0.5: p=random.randrange(min(len(d),6000))
        elif r<0.8: p=random.randrange(max(0,len(d)-8000),len(d))
        else: p=random.randrange(len(d))
        m=random.random()
        if m<0.3: d[p]=random.randrange(256)
        elif m<0.6 and p+4<=len(d): d[p:p+4]=random.choice([b'\0\0\0\0',b'\xff\xff\xff\xff',b'\x80\0\0\0',b'\0\0\0\1',b'\xff\xff\xff\xf0'])
        elif m<0.8: d[p]^=1<<random.randrange(8)
        else: d=d[:p+1]
    open('cur.bin','wb').write(d)
    try: r=subprocess.run(['./fuzz','cur.bin'],capture_output=True,timeout=20)
    except subprocess.TimeoutExpired: r=None
    if r is None or r.returncode!=0:
        key=(r.stderr.decode(errors='ignore').split('\n')[0:3] if r else ['timeout'])
        k=' | '.join(x for x in key)[:150]
        if k not in bad:
            bad[k]=f'bad_{len(bad)}.bin'; open(bad[k],'wb').write(d); print(bad[k],f,k,flush=True)
print('done',len(bad))
