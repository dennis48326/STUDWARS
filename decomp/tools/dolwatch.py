"""Watch the player creature's grounded byte (+0x285) in a running Dolphin, once per game frame.

Finds MEM1 (a 32 MB mapped region starting with the game id), then polls:
  frame counter DAT_8040AFC4 (main 800A0844: +1 per frame), creature base DAT_80409430 (0x1098 each),
and for the first creature with +0x20C & 0x1800000 == 0x1000000 logs one line per new frame.
usage: python dolwatch.py <seconds> <out.tsv> [pid]  (pid: the Dolphin running the game, if several are open)
"""
import ctypes, ctypes.wintypes as W, struct, sys, time, subprocess

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
PROCESS_VM_READ, PROCESS_QUERY_INFORMATION = 0x10, 0x400


class MBI(ctypes.Structure):
    _fields_ = [("BaseAddress", ctypes.c_void_p), ("AllocationBase", ctypes.c_void_p), ("AllocationProtect", W.DWORD),
                ("PartitionId", W.WORD), ("RegionSize", ctypes.c_size_t), ("State", W.DWORD), ("Protect", W.DWORD),
                ("Type", W.DWORD)]


def dolphin_pid():
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq Dolphin.exe", "/FO", "CSV", "/NH"], capture_output=True,
                         text=True).stdout
    for line in out.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) > 1 and parts[0].lower().startswith("dolphin"):
            return int(parts[1])
    return None


def main():
    secs, out = float(sys.argv[1]), sys.argv[2]
    pid = int(sys.argv[3]) if len(sys.argv) > 3 else dolphin_pid()
    assert pid, "Dolphin not running"
    h = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    assert h, ctypes.get_last_error()
    buf = ctypes.create_string_buffer(0x1100)
    nread = ctypes.c_size_t()

    def rd(addr, n):
        if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, n, ctypes.byref(nread)):
            return None
        return buf.raw[:n]

    mem1 = None
    addr, mbi = 0, MBI()
    while k32.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
        if mbi.RegionSize == 0x2000000 and mbi.Type == 0x40000 and mbi.State == 0x1000:
            b = rd(mbi.BaseAddress, 6)
            if b == b"GL5E4F":
                mem1 = mbi.BaseAddress
                break
        addr = (mbi.BaseAddress or 0) + mbi.RegionSize
    assert mem1, "MEM1 with GL5E4F not found (is the game running?)"
    print(f"MEM1 at {mem1:#x}")

    def u32(a):
        b = rd(mem1 + (a & 0x1FFFFFF), 4)
        return struct.unpack(">I", b)[0]

    with open(out, "w") as f:
        f.write("frame\tdt\tcreature\tf285\tf1065\tf107C\tvel_y\tpos_y\tf20C\tpad_held\tpad_pressed\n")
        last, t_end, lines = -1, time.time() + secs, 0
        while time.time() < t_end:
            fr = u32(0x8040AFC4)
            if fr == last:
                continue
            base = u32(0x80409430)
            player = None
            if 0x80000000 <= base < 0x81800000:
                for i in range(8):
                    c = base + i * 0x1098
                    blk = rd(mem1 + (c & 0x1FFFFFF), 0x1098)
                    if not blk:
                        break
                    f20c = struct.unpack_from(">I", blk, 0x20C)[0]
                    if (f20c & 0x80080000) == 0x80080000 and (f20c & 0x1800000) == 0x1000000:
                        player = (i, blk, f20c)
                        break
            fr2 = u32(0x8040AFC4)
            if fr2 != fr:  # read straddled a frame: take the next one
                continue
            last = fr
            if not player:
                continue
            i, blk, f20c = player
            ai = struct.unpack_from(">I", blk, 0xEEC)[0]
            pad = rd(mem1 + ((ai + 0x61C) & 0x1FFFFFF), 4)
            pad_held = pad_pressed = 0
            if pad:
                pr = struct.unpack(">I", pad)[0]
                pb = rd(mem1 + (pr & 0x1FFFFFF), 12)
                if pb:
                    pad_held, pad_pressed = struct.unpack_from(">II", pb, 4)
            dt = struct.unpack(">f", rd(mem1 + (0x80408E9C & 0x1FFFFFF), 4))[0]
            f.write(f"{fr}\t{dt:.5f}\t{i}\t{blk[0x285]}\t{blk[0x1065]}\t{blk[0x107C]}\t"
                    f"{struct.unpack_from('>f', blk, 0x7C)[0]:.5f}\t{struct.unpack_from('>f', blk, 0x70)[0]:.4f}\t"
                    f"{f20c:08X}\t{pad_held:X}\t{pad_pressed:X}\n")
            lines += 1
    print(f"{lines} frames logged to {out}")


main()
