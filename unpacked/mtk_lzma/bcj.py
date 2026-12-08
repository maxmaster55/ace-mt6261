def bcj_decode(buf, off=0):
    """Exact port of ROM sub_10048998 (ARM-Thumb BL abs->rel), position i is index+off."""
    b=bytearray(buf); n=len(b)
    i=0
    while i<=n-4:
        v5=b[i+1]
        if v5>>3==30:
            v6=b[i+3]
            if v6>>3 in (31,29):
                x=(b[i+2] | (v5<<19) | (b[i]<<11) | ((v6<<8)&0x7FF))
                v7=((2*x - (i+off) - 4)&0xFFFFFFFF)>>1
                b[i+1]=(((v7<<10)&0xFFFFFFFF)>>29) - 16 & 0xFF
                b[i]=(v7>>11)&0xFF
                b[i+3]=((8*(v6>>3)) | (((v7<<21)&0xFFFFFFFF)>>29))&0xFF
                b[i+2]=v7&0xFF
                i+=2
        i+=2
    return bytes(b)
def bcj_encode(buf, off=0):
    """Inverse: rel->abs."""
    b=bytearray(buf); n=len(b); i=0
    while i<=n-4:
        v5=b[i+1]
        if v5>>3==30:
            v6=b[i+3]
            if v6>>3 in (31,29):
                rel=((v5&7)<<19)|(b[i]<<11)|((v6&7)<<8)|b[i+2]
                x=((rel*2 + (i+off) + 4)&0x7FFFFF)>>1   # 22-bit
                b[i+1]=0xF0|((x>>19)&7); b[i]=(x>>11)&0xFF
                b[i+3]=(v6&0xF8)|((x>>8)&7); b[i+2]=x&0xFF
                i+=2
        i+=2
    return bytes(b)
