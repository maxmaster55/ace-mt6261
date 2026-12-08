import sys
sys.path.insert(0, "tests"); sys.path.insert(0, "hook/tests")
import emu_module as M
E = M.E
image = open("hook/build/patch/ace-mt6261-flash-4mb-20261207-mtkclient-ace.bin", "rb").read()
player = open("build/aceplayer.bin", "rb").read()
clip = open(sys.argv[1], "rb").read()
class P(M.PlayerPhone):
    def fs_open(self):
        name, flags = self.wstr(self.arg(0)), self.arg(1)
        if flags == 0x10000:                       # FS_CREATE (log append)
            self.written.setdefault(name, bytearray())
            self.files[name] = self.written[name]
            h = 0x900 + len(self.log); self.log.append(("open", name, flags))
            self.handles[h] = [self.files[name], len(self.files[name]), name]
            return h
        return super().fs_open()
    def fs_write(self):
        h, buf, n, wr = (self.arg(i) for i in range(4))
        name = self.handles[h][2]
        self.written.setdefault(name, bytearray()); self.written[name] += self.uc.mem_read(buf, n)
        self.w32(wr, n); return 0
p = P(image, player, {"E:\\aceplayer.bin": player, E.VIDEO_PATH: clip})
try:
    p.launch()
finally:
    print("stock calls:", p.stock_calls)
    for k, v in getattr(p, "written", {}).items():
        print("==", k); print(bytes(v).decode(errors="replace"))
print("screen:", p.screen if hasattr(p, "screen") else None, "timers:", list(getattr(p, "timers", {}))[:3])
nz = sum(1 for y in range(0, 320, 8) for x in range(0, 240, 8) if p.fb_px(x, y))
print("non-black sample pixels:", nz, "of", 40 * 30, "| px(120,160)=", hex(p.fb_px(120, 160)))
