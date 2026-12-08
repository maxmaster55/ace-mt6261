import sys; import os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import mtk_compressed as M
D=__import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '../../')+'unpacked/decompressed/'
f=open(__import__('os').path.join(__import__('os').path.dirname(__import__('os').path.abspath(__file__)), '../../')+'dump/ace-mt6261-flash-4mb.bin','rb').read()
z=open(D+'zimage_0xF0310000.bin','rb').read()
print('zimage identity repack == original:', M.repack_zimage(f,z)==f)
d=open(D+'dcm_17_2001091f_0xF03E5200.bin','rb').read()
print('dcm17 identity repack == original:', M.repack_dcm(f,17,d)==f)
# modify: patch 16 bytes in dcm17 at 0x1ab4 (code) and roundtrip
m=bytearray(d); m[0x1ab4:0x1ab4+0x40]=bytes.fromhex('014b18470000')+b'\0'*(0x40-6)  # LDR R3,[PC,#4]; BX R3 stub + zero fill
out=M.repack_dcm(f,17,bytes(m))
_,dimgs=M.unpack(out)
from bcj import bcj_decode
print('dcm17 modified roundtrip:', bcj_decode(dimgs[17][1])==bytes(m), 'others unchanged:', all(dimgs[k][1]==M.unpack(f)[1][k][1] for k in range(21) if k!=17))
m2=bytearray(z); m2[0x8a6bc:0x8a6bc+0x74]=bytes.fromhex('014b18470000')+b'\0'*(0x74-6)
out2=M.repack_zimage(f,bytes(m2)); zi,_=M.unpack(out2)
print('zimage modified roundtrip:', bcj_decode(zi[0][1])==bytes(m2))
