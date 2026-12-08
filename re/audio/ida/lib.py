import ida_xref, ida_name
def fn(ea):
    f=ida_funcs.get_func(ea); return f.start_ea if f else None
def drefs(ea):
    return [x for x in idautils.DataRefsTo(ea)]
def callers(ea):
    r=set()
    for x in idautils.CodeRefsTo(ea,0):
        r.add((fn(x),x))
    for x in idautils.DataRefsTo(ea):
        r.add((fn(x),x))
    return sorted(r,key=lambda t:(t[0] or 0,t[1]))
def P(*a):
    print(*a)
def strref_funcs(sea):
    out=set()
    for x in drefs(sea):
        f=fn(x)
        if f: out.add(f)
        # literal pool: find who loads this pool slot
        for y in drefs(x):
            f2=fn(y)
            if f2: out.add(f2)
    return sorted(out)
