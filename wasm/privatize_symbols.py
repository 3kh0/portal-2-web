#!/usr/bin/env python3
"""privatize_symbols.py IN.o OUT.o old=new ...

give every symbol a relocatable wasm object defines local binding, except the listed ones, which stay global under a new name, and run its static constructors after everyone else's. Emulates a DLL loaded at startup for good measure. Don't rely on this too hard
"""
import sys

BINDING_MASK, BINDING_LOCAL, VISIBILITY_HIDDEN = 0x3, 0x2, 0x4
UNDEFINED, EXPORTED, EXPLICIT_NAME = 0x10, 0x20, 0x40
FUNCTION, DATA, GLOBAL, SECTION, EVENT, TABLE = range(6)
SUBSECTION_INIT_FUNCS, SUBSECTION_COMDAT, SUBSECTION_SYMTAB = 6, 7, 8
DEFAULT_INIT_PRIORITY = 65535


def leb(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


class Reader:
    def __init__(self, buf, pos=0):
        self.buf, self.pos = buf, pos

    def leb(self):
        value = shift = 0
        while True:
            byte = self.buf[self.pos]
            self.pos += 1
            value |= (byte & 0x7F) << shift
            shift += 7
            if not byte & 0x80:
                return value

    def bytes(self, n):
        self.pos += n
        return self.buf[self.pos - n : self.pos]


def rewrite_symtab(payload, exports):
    r = Reader(payload)
    count = r.leb()
    out = bytearray(leb(count))
    found = set()
    for _ in range(count):
        kind = r.bytes(1)[0]
        flags = r.leb()
        body = bytearray()
        defined = not flags & UNDEFINED
        name = None
        if kind in (FUNCTION, GLOBAL, EVENT, TABLE):
            body += leb(r.leb())
            if defined or flags & EXPLICIT_NAME:
                name = bytes(r.bytes(r.leb()))
        elif kind == DATA:
            name = bytes(r.bytes(r.leb()))
        tail = b""
        if kind == DATA and defined:
            start = r.pos
            r.leb(), r.leb(), r.leb()
            tail = payload[start : r.pos]
        elif kind == SECTION:
            tail = leb(r.leb())
        if defined and kind != SECTION:
            new = exports.get(name)
            flags &= ~(BINDING_MASK | EXPORTED)
            if new and new not in found:
                found.add(new)
                name = new
            else:
                flags |= BINDING_LOCAL
        out.append(kind)
        out += leb(flags) + body
        if name is not None:
            out += leb(len(name)) + name
        out += tail
    missing = set(exports.values()) - found
    if missing:
        sys.exit("symbols not found: %s" % b", ".join(missing).decode())
    return bytes(out)


def rewrite_init_funcs(payload):
    r = Reader(payload)
    count = r.leb()
    out = bytearray(leb(count))
    for _ in range(count):
        out += leb(r.leb() + DEFAULT_INIT_PRIORITY + 1) + leb(r.leb())
    return bytes(out)


def rewrite_linking(content, exports):
    r = Reader(content)
    out = bytearray(leb(r.leb()))
    while r.pos < len(content):
        kind = r.bytes(1)[0]
        payload = r.bytes(r.leb())
        if kind == SUBSECTION_COMDAT:
            continue
        if kind == SUBSECTION_SYMTAB:
            payload = rewrite_symtab(payload, exports)
        elif kind == SUBSECTION_INIT_FUNCS:
            payload = rewrite_init_funcs(payload)
        out.append(kind)
        out += leb(len(payload)) + payload
    return bytes(out)


def main():
    src, dst = sys.argv[1:3]
    exports = {a.encode(): b.encode() for a, b in (s.split("=") for s in sys.argv[3:])}
    buf = memoryview(open(src, "rb").read())
    r = Reader(buf, 8)
    with open(dst, "wb") as f:
        f.write(buf[:8])
        while r.pos < len(buf):
            start = r.pos
            kind = r.bytes(1)[0]
            size = r.leb()
            end = r.pos + size
            if kind == 0:
                s = Reader(buf, r.pos)
                name = bytes(s.bytes(s.leb()))
                if name == b"linking":
                    body = leb(len(name)) + name + rewrite_linking(bytes(buf[s.pos : end]), exports)
                    f.write(b"\0" + leb(len(body)) + body)
                    r.pos = end
                    continue
            f.write(buf[start:end])
            r.pos = end


main()
