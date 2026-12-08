import os; D=os.path.dirname(os.path.abspath(sys.argv[1])); exec(open(D+'/lib.py').read()); exec(open(D+'/sw.py').read())
for blx,base in [(0x1021d46e,0x4559),(0x1021d502,0x5050+8),(0x1021d556,0x5050+0xf9)]:
    print('--- table @%x base %d'%(blx,base))
    for i,t in sw8(blx):
        ea,tgt,o=follow(t)
        print(' msg %d (0x%x): %x -> %s'%(base+i,base+i,t,hex(tgt) if tgt else o[:2]))
