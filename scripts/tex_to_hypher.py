#!/usr/bin/env python3
"""Encode TeX Liang patterns into the hypher binary trie that CrossPoint embeds.

A line-by-line Python port of the trie builder in typst/hypher
(tests/generate.rs: parse, TrieBuilder::insert/compress/encode), so the output
is byte-identical to the .bin files hypher ships for the other languages.
Verify with:  tex_to_hypher.py patterns/hyph-pl.tex out.bin --compare tries/pl.bin

Usage: tex_to_hypher.py IN.tex OUT.bin [--alias FROM=TO ...] [--compare REF.bin]
--alias duplicates every pattern containing FROM with FROM replaced by TO
(e.g. ș=ş ț=ţ so cedilla-encoded texts hit the comma-below rules).
"""
import argparse
import sys


def parse(tex):
    """Yield patterns from every \\patterns{...} block, like hypher's parse()."""
    i, n = 0, len(tex)
    while i < n:
        c = tex[i]
        i += 1
        if c == "%":
            while i < n and tex[i] != "\n":
                i += 1
        elif c == "\\" and tex.startswith("patterns{", i):
            i += len("patterns{")
            while True:
                j = i
                while j < n and tex[j] != "}" and tex[j] != "%" and not tex[j].isspace():
                    j += 1
                if j > i:
                    yield tex[i:j]
                i = j
                if i >= n:
                    return
                c = tex[i]
                i += 1
                if c == "}":
                    break
                if c == "%":
                    while i < n and tex[i] != "\n":
                        i += 1
                else:
                    while i < n and tex[i].isspace():
                        i += 1


class Node:
    __slots__ = ("trans", "targets", "levels")

    def __init__(self):
        self.trans = []
        self.targets = []
        self.levels = None  # (offset, len)

    def key(self):
        return (tuple(self.trans), tuple(self.targets), self.levels)


class TrieBuilder:
    def __init__(self):
        self.root = 0
        self.nodes = [Node()]
        self.levels = []  # list of (dist, level)

    def insert(self, pattern):
        state, dist, levels = 0, 0, []
        for b in pattern.encode("utf-8"):
            if 0x30 <= b <= 0x39:
                levels.append((dist, b - 0x30))
                dist = 0
            else:
                node = self.nodes[state]
                if b in node.trans:
                    state = node.targets[node.trans.index(b)]
                else:
                    new = len(self.nodes)
                    node.trans.append(b)
                    node.targets.append(new)
                    self.nodes.append(Node())
                    state = new
                dist += 1
        offset = 0
        L = len(levels)
        while offset < len(self.levels) and self.levels[offset:offset + L] != levels:
            offset += 1
        if offset == len(self.levels):
            self.levels.extend(levels)
        self.nodes[state].levels = (offset, L)

    def compress(self):
        mapping, new = {}, []

        def walk(idx):
            src = self.nodes[idx]
            x = Node()
            x.trans = list(src.trans)
            x.targets = [walk(t) for t in src.targets]
            x.levels = src.levels
            k = x.key()
            if k not in mapping:
                mapping[k] = len(new)
                new.append(x)
            return mapping[k]

        sys.setrecursionlimit(10000)
        self.root = walk(0)
        self.nodes = new

    def encode(self):
        start = 4 + len(self.levels)
        addr, estimates = start, []
        for node in self.nodes:
            estimates.append(addr)
            addr += 1 + (len(node.trans) >= 31) + 2 * (node.levels is not None) + 4 * len(node.trans)
        addr, addrs, strides = start, [], []
        for i, node in enumerate(self.nodes):
            stride = max((how_many_bytes(estimates[t] - estimates[i]) for t in node.targets), default=1)
            addrs.append(addr)
            strides.append(stride)
            addr += 1 + (len(node.trans) >= 31) + 2 * (node.levels is not None) + (1 + stride) * len(node.trans)
        data = bytearray(addrs[self.root].to_bytes(4, "big"))
        for dist, level in self.levels:
            assert dist <= 24 and level < 10
            data.append(dist * 10 + level)
        for node, a, stride in zip(self.nodes, addrs, strides):
            assert len(data) == a
            data.append((node.levels is not None) << 7 | stride << 5 | min(len(node.trans), 31))
            if len(node.trans) >= 31:
                assert len(node.trans) < 256
                data.append(len(node.trans))
            if node.levels is not None:
                off, ln = 4 + node.levels[0], node.levels[1]
                assert off < 4096 and ln < 16
                data.append(off >> 4)
                data.append(((off & 15) << 4) | ln)
            data.extend(node.trans)
            for t in node.targets:
                to_be_bytes(data, addrs[t] - a, stride)
        return bytes(data)


def how_many_bytes(num):
    if -128 <= num <= 127:
        return 1
    if -32768 <= num <= 32767:
        return 2
    if -(1 << 23) <= num < (1 << 23):
        return 3
    raise ValueError("too large number")


def to_be_bytes(buf, num, stride):
    if stride == 1:
        buf.extend(num.to_bytes(1, "big", signed=True))
    elif stride == 2:
        buf.extend(num.to_bytes(2, "big", signed=True))
    elif stride == 3:
        u = num + (1 << 23)
        buf.extend(bytes([(u >> 16) & 0xFF, (u >> 8) & 0xFF, u & 0xFF]))
    else:
        raise ValueError("invalid stride")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tex")
    ap.add_argument("out")
    ap.add_argument("--alias", action="append", default=[])
    ap.add_argument("--compare")
    a = ap.parse_args()
    pats = list(parse(open(a.tex, encoding="utf-8").read()))
    seen = set(pats)
    for spec in a.alias:
        src, dst = spec.split("=")
        for p in list(pats):
            if src in p:
                q = p.replace(src, dst)
                if q not in seen:
                    seen.add(q)
                    pats.append(q)
    tb = TrieBuilder()
    for p in pats:
        tb.insert(p)
    tb.compress()
    blob = tb.encode()
    open(a.out, "wb").write(blob)
    print(f"{len(pats)} patterns -> {len(blob)} bytes", file=sys.stderr)
    if a.compare:
        ref = open(a.compare, "rb").read()
        print("identical" if ref == blob else f"DIFFERENT (ref {len(ref)} bytes)", file=sys.stderr)
        sys.exit(0 if ref == blob else 1)


if __name__ == "__main__":
    main()
