"""DOL loader: section table and big-endian reads by virtual address."""
import struct


class Section:
    def __init__(self, name, kind, addr, data):
        self.name, self.kind, self.addr, self.data = name, kind, addr, data
        self.size = len(data)
        self.end = addr + self.size

    def __repr__(self):
        return f"{self.name} {self.addr:08X}-{self.end:08X} ({self.size})"


class Dol:
    def __init__(self, path):
        raw = open(path, "rb").read()
        offs = struct.unpack(">18I", raw[0:72])
        addrs = struct.unpack(">18I", raw[72:144])
        sizes = struct.unpack(">18I", raw[144:216])
        self.bss_addr, self.bss_size, self.entry = struct.unpack(">III", raw[0xD8:0xE4])
        self.sections = []
        for i in range(18):
            if sizes[i]:
                kind = "text" if i < 7 else "data"
                self.sections.append(Section(f"{kind}{i if i < 7 else i - 7}", kind,
                                             addrs[i], raw[offs[i]:offs[i] + sizes[i]]))
        self.sections.sort(key=lambda s: s.addr)
        self.text = [s for s in self.sections if s.kind == "text"]
        self.data = [s for s in self.sections if s.kind == "data"]

    def section_at(self, addr):
        for s in self.sections:
            if s.addr <= addr < s.end:
                return s
        return None

    def is_text(self, addr):
        s = self.section_at(addr)
        return s is not None and s.kind == "text"

    def u32(self, addr):
        s = self.section_at(addr)
        if s is None or addr + 4 > s.end:
            return None
        o = addr - s.addr
        return struct.unpack(">I", s.data[o:o + 4])[0]

    def cstr(self, addr, limit=512):
        s = self.section_at(addr)
        if s is None:
            return None
        o = addr - s.addr
        end = s.data.find(b"\0", o, o + limit)
        if end < 0:
            return None
        try:
            t = s.data[o:end].decode("ascii")
        except UnicodeDecodeError:
            return None
        return t if t and all(32 <= ord(c) < 127 for c in t) else None
