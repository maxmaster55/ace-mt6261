def sw8(blx_ea):
    t=blx_ea+4
    n=ida_bytes.get_byte(t)
    ents=[ida_bytes.get_byte(t+1+i) for i in range(n+1)]
    return [(i, t+2*e) for i,e in enumerate(ents)]
def follow(ea):
    # resolve B chains; return first BL target in the handler block
    for k in range(6):
        m=idc.print_insn_mnem(ea)
        if m=='B':
            ea=idc.get_operand_value(ea,0); continue
        break
    out=[]
    e=ea
    for k in range(6):
        if not idc.is_code(idc.get_full_flags(e)): idc.create_insn(e)
        m=idc.print_insn_mnem(e)
        out.append(idc.generate_disasm_line(e,0))
        if m in('BL','BLX'): return ea,idc.get_operand_value(e,0),out
        if m in ('POP','B','BX'): return ea,None,out
        e=idc.next_head(e,e+8)
    return ea,None,out
