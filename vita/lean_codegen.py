"""The game's generated code made lean, for a 32-bit CPU with little memory (the PS Vita).

    python vita/lean_codegen.py <generated folder> <output folder> [--report] [--only NAME]

Reads what ps2_recomp writes with register_write_back = true (one C++ function per guest function) and writes the same
functions with the register traffic worked out again. The statements - what each PS2 instruction does - are kept as they
are; only what goes between the C++ locals and the CPU context changes:

  * a register is stored back (WB) only where something can still read it: liveness over the whole function, and over the
    whole game for the registers a called function takes or gives back outside the calling convention (hand-written code);
  * after a call only the registers the code goes on to read are loaded again (LD);
  * HI, LO and the FPU's condition bit are locals too;
  * the return address of a call is stored by the call itself, and the pc only where it is used;
  * the table of the points where a function can be entered again (after a thread switch) is a table, not a tree of compares.

The contract with the runtime is the generated code's: void fn(rdram, ctx, runtime), a call that does not come back to its
fall-through address unwinds, a checkpoint that is due leaves with the pc of its loop. So a build with these functions runs
the game exactly as one with the originals (checked on the PC: vita/README.md).

A function this file does not understand is written as it was (the --report names them).
"""
import argparse
import collections
import multiprocessing as mp
import os
import pathlib
import re
import sys

# ---------------------------------------------------------------------------------------------- the registers
# 0-31 GPRs, 100-131 FPRs, 200-231 VU0's, 232 VU0's ACC, 300.. the others.
LO, HI, LO1, HI1, FCC, VACC = 300, 301, 302, 303, 304, 232
SPECIAL = {LO: "lo", HI: "hi", LO1: "lo1", HI1: "hi1"}
F, V = 100, 200
VREGS = frozenset(range(V, V + 32)) | {VACC}
SAVED = frozenset(range(16, 24)) | {28, 29, 30} | frozenset(range(F + 20, F + 32)) | VREGS # kept by a called function (VU0: assumed nothing)
ARGS = frozenset(range(4, 12)) | {31} | frozenset(range(F + 12, F + 20))
ABI_IN = ARGS | SAVED                               # what a called function may read
RESULTS = frozenset({2, 3, F, F + 1})
ABI_RET = RESULTS | SAVED | {31}                    # what a function's caller may read once it is back
EVERY = frozenset(range(1, 32)) | frozenset(range(F, F + 32)) | VREGS | frozenset(SPECIAL) | {FCC}

R_READ = re.compile(r"\bRC_(?:U32|S32|U64|S64|VEC)\((\d+)\)")
R_PUT = re.compile(r"\bRC_PUT_\w+\((\d+)\b")
R_SETV = re.compile(r"\bRC_SET_VEC\((\d+)\b")
R_F = re.compile(r"\brf_(\d+)\b(\s*=(?!=))?")
R_V = re.compile(r"\brv_(\d+)\b(\s*=(?!=))?")
R_VA = re.compile(r"\brvacc\b(\s*=(?!=))?")
R_HL = re.compile(r"\bctx->(lo1|hi1|lo|hi)\b(\s*=(?!=))?")
R_STACK = re.compile(r"\b((?:READ|WRITE)\d+\(ADD32\(RC_U32\(29\), \d+\))") # (the stack is always main RAM)
R_COND = re.compile(r"\bif \(|\belse\b|\? RC_PUT|&& RC_PUT")
R_CMP = re.compile(r"^ctx->fcr31 = \((.*)\) \? \(ctx->fcr31 \| 0x800000u?\) : \(ctx->fcr31 & ~0x800000u?\);$", re.I)
R_FCC = re.compile(r"\(ctx->fcr31 & 0x800000u?\)", re.I)
R_BAR = re.compile(r"\bruntime->(?!Load\d|Store\d|vu1Busy|clearLLBit)\w+|GPR_\w+\(ctx, [1-9]|\bctx->(?:r\[|f\[|fcr31\b|vu0_vf|vu0_acc)|ps2_stubs::|ps2_syscalls::")
R_TRAFFIC = re.compile(r"^(?:RC_(?:WB|LD|FST|FLD|VST|VLD)\(\d+\);\s*|RC_(?:AST|ALD)\(\);\s*)+$")
R_DECL = re.compile(r"RC_(F|V|A)?DECL\((\d*)\)")
R_CALL = re.compile(r"^!runtime->dispatchGuestCall\(rdram, ctx, (0x[0-9A-Fa-f]+)u, (0x[0-9A-Fa-f]+)u, (0x[0-9A-Fa-f]+)u, PS2_CALL_TARGET_IN\(0x[0-9A-Fa-f]+u\)\)$")
R_BRANCH = re.compile(r"^!runtime->dispatchGuestBranch\(rdram, ctx, jumpTarget, (0x[0-9A-Fa-f]+)u, (0x[0-9A-Fa-f]+)u, PS2Runtime::GuestBranchKind::(\w+), \"(\w+)\"\)$")
R_TAIL = re.compile(r"^(\w+_0x[0-9a-f]+)\(rdram, ctx, runtime\); return;$")
R_PC = re.compile(r"^ctx->pc = (.*);$")


class Odd(Exception):
    """Something this file does not know how to read."""


class Node:
    __slots__ = ("k", "t", "r", "w", "kill", "clean", "bar", "a", "b", "wb", "ld", "live", "own", "seen", "x")

    def __init__(self, k, t="", a=None, b=None):
        self.k, self.t, self.a, self.b = k, t, a, b
        self.r = self.w = self.kill = self.clean = frozenset()
        self.bar, self.wb, self.ld, self.live, self.own, self.seen, self.x = 0, (), (), frozenset(), frozenset(), False, None


_effects = {}


def effects(text):
    """(text, reads, may write, surely writes, written straight to the context, barrier)"""
    e = _effects.get(text)
    if e:
        return e
    t = text
    m = R_CMP.match(t)
    if m:
        t = f"fcc = ({m[1]});"
    t = R_FCC.sub("fcc", t)
    r, w = set(), set()
    r.update(int(x) for x in R_READ.findall(t))
    w.update(int(x) for x in R_PUT.findall(t))
    clean = {int(x) for x in R_SETV.findall(t)}
    w |= clean
    for rx, base in ((R_F, F), (R_V, V)):
        for n, wr in rx.findall(t):
            (w if wr else r).add(base + int(n))
    for wr in R_VA.findall(t):
        (w if wr else r).add(VACC)
    for name, wr in R_HL.findall(t):
        (w if wr else r).add({"lo": LO, "hi": HI, "lo1": LO1, "hi1": HI1}[name])
    t = re.sub(r"\bctx->(lo1|hi1|lo|hi)\b", r"rc_\1", t)
    if re.search(r"\bfcc\b", t):
        (w if m else r).add(FCC)
    r.update(int(x) for x in re.findall(r"\bGPR_\w+\(ctx, ([1-9]\d*)\)", t))
    if 0 in r or 0 in w:
        raise Odd("register 0: " + text[:80])
    cond = bool(R_COND.search(t))
    kill = set() if cond else set(w)
    if cond and re.match(r"^\{ u?int32_t divisor", t) and "else" in t:
        kill |= w & set(SPECIAL)
    t = R_STACK.sub(r"LC_STACK_\1", t)
    if cond and clean:
        raise Odd("conditional quadword write: " + text[:80])
    bar = 0
    if R_BAR.search(t):
        bar = 1 if "runtime->handleSyscall(" in t else 2
    if "runtime->SignalException" in t and "ADD32_OV" not in t and "SUB32_OV" not in t:
        bar = 2
    e = (t, frozenset(r), frozenset(w), frozenset(kill), frozenset(clean), bar)
    _effects[text] = e
    return e


# ---------------------------------------------------------------------------------------------- reading a function

class Function:
    def __init__(self, name, text):
        self.name, self.text = name, text
        self.entry = int(name.rsplit("_0x", 1)[1], 16)
        at = text.index("PS2Runtime *runtime) {")
        self.head = text[:text.rindex("\nvoid ", 0, at) + 1]
        self.odd = None
        self.calls = []             # the call nodes
        self.exits = False          # leaves by something else than a return
        self.regs = set()
        self.resume = []            # (pc, label)
        self.labels = set()
        self.after = {}             # a resume label right after a call: the call's node
        if "if (ctx->pc == 0x" in text:
            raise Odd("entered at every instruction")
        self.lines = self.clean(text[at:].split("\n")[1:])
        self.i = 0
        self.nodes = self.block()
        if self.i != len(self.lines):
            raise Odd("text after the end")
        self.finish(self.nodes)

    @staticmethod
    def clean(raw):
        out, skip = [], []
        it = iter(raw)
        for l in it:
            s = l.strip()
            if not s or s.startswith("//"):
                continue
            if s.startswith("#"):
                if s.startswith("#ifdef PS2_FUNCTION_LOG_TRACKER"):
                    skip.append(True)
                elif s.startswith("#if defined(PS2X_STRICT_RETURN_DIAGNOSTICS)"):
                    skip.append(True)
                elif s == "#else" and skip:
                    skip[-1] = not skip[-1]
                elif s == "#endif" and skip:
                    skip.pop()
                else:
                    raise Odd("preprocessor: " + s)
                continue
            if any(skip):
                continue
            c = s.find(" //")
            if c >= 0:
                s = s[:c].rstrip()
            if s in ("{", "}", "} else {") or (s.endswith("{") and re.match(r"^(if|switch|else)\b", s)):
                out.append(s)
                continue
            while s.count("{") != s.count("}"):
                n = next(it, None)
                if n is None:
                    raise Odd("unbalanced: " + s[:60])
                s += " " + n.strip()
            out.append(s)
        return out

    def next(self):
        if self.i >= len(self.lines):
            raise Odd("end of text")
        self.i += 1
        return self.lines[self.i - 1]

    def block(self):
        """The statements up to the block's closing brace."""
        nodes, jump = [], None
        while True:
            s = self.next()
            if s == "}":
                return nodes
            if s == "{":
                nodes.append(Node("B", a=self.block()))
            elif s.startswith("label_") and s.endswith(":"):
                nodes.append(Node("L", s[6:-1]))
                self.labels.add(s[6:-1])
            elif s.startswith("goto label_"):
                nodes.append(Node("G", s[11:-1]))
            elif s == "switch (ctx->pc) {":
                while (s := self.next()) != "}":
                    m = re.match(r"^case (0x[0-9a-fA-F]+)u: goto label_(\w+);$", s)
                    if m:
                        self.resume.append((int(m[1], 16), m[2]))
                    elif s != "default: break;":
                        raise Odd("switch: " + s)
            elif s == "switch (jumpTarget) {":
                cases = []
                while (s := self.next()) != "}":
                    m = re.match(r"^case (0x[0-9a-fA-F]+)u: goto label_(\w+);$", s)
                    if m:
                        cases.append((m[1], m[2]))
                    elif s != "default: break;":
                        raise Odd("switch: " + s)
                nodes.append(Node("W", a=cases))
            elif s.startswith("if ("):
                if not s.endswith("{"): # a whole statement (movz, movn)
                    self.statement(nodes, s)
                    continue
                cond = s[4:s.rindex(")")]
                body = self.block_or_else()
                m = R_CALL.match(cond)
                if m:
                    self.leaves(body[0])
                    n = Node("C", "jal", a=int(m[1], 16), b=(m[2], m[3]))
                    self.calls.append(n)
                    nodes.append(n)
                    continue
                m = R_BRANCH.match(cond)
                if m:
                    self.leaves(body[0])
                    if m[3] not in ("IndirectCall", "IndirectJump"):
                        raise Odd("branch: " + m[3])
                    n = Node("C", "jalr" if m[3] == "IndirectCall" else "jr", b=(m[1], m[2]))
                    self.calls.append(n)
                    self.exits |= n.t == "jr"
                    nodes.append(n)
                    continue
                if cond == "runtime->eeCheckpointDue()":
                    self.leaves(body[0])
                    if not nodes or nodes[-1].k != "P":
                        raise Odd("checkpoint without its pc")
                    nodes[-1] = Node("K", nodes[-1].t)
                    continue
                t, r, w, _, _, bar = effects(cond)
                if w or bar:
                    raise Odd("condition: " + cond[:80])
                n = Node("I", t, a=body[0], b=body[1])
                n.r = r
                nodes.append(n)
            elif s == "return;":
                n = Node("X", "return;")
                n.x = jump
                nodes.append(n)
            elif (m := R_TAIL.match(s)):
                n = Node("X", s)
                n.x = "all"
                self.exits = True
                nodes.append(n)
            elif (m := R_PC.match(s)):
                if m[1] == "jumpTarget" or re.match(r"^0x[0-9A-Fa-f]+u$", m[1]):
                    nodes.append(Node("P", m[1]))
                else:
                    self.statement(nodes, s)
            else:
                m = re.match(r"^const uint32_t jumpTarget = RC_U32\((\d+)\);$", s)
                if m:
                    jump = "ret" if m[1] == "31" else "all"
                self.statement(nodes, s)

    def block_or_else(self):
        body = self.nodes_until_else()
        return body

    def nodes_until_else(self):
        # (block() stops at "}"; "} else {" is split here)
        i, depth = self.i, 1
        while depth:
            s = self.lines[i]
            if s == "}":
                depth -= 1
            elif s == "} else {":
                if depth == 1:
                    self.lines[i] = "}"
                    body = self.block()
                    return body, self.block()
            elif s.endswith("{") and (s == "{" or re.match(r"^(if|switch)\b", s)):
                depth += 1
            i += 1
        return self.block(), None

    @staticmethod
    def leaves(body):
        if len([n for n in body if n.k != "T"]) != 1 or body[-1].k != "X" or body[-1].t != "return;":
            raise Odd("a call's way out with more in it")

    def statement(self, nodes, s):
        if R_TRAFFIC.match(s):
            return
        if s.startswith(("RC_DECL(", "RC_FDECL(", "RC_VDECL(", "RC_ADECL(")):
            return
        t, r, w, kill, clean, bar = effects(s)
        n = Node("S", t)
        n.r, n.w, n.kill, n.clean, n.bar = r, w, kill, clean, bar
        self.regs |= r | w
        nodes.append(n)

    def finish(self, nodes):
        """The parts that go together: a call with its return address and pc, a function's own first pc, its end."""
        if nodes and nodes[0].k == "P":
            nodes.pop(0)
        self.pair(nodes)
        end = Node("X", "")
        end.x = "all"
        self.nodes.append(end)
        self.regs = set()
        self.collect(self.nodes)

    def collect(self, nodes):
        for n in nodes:
            self.regs |= n.r | n.w
            if n.k in ("B", "I"):
                self.collect(n.a)
                if n.b:
                    self.collect(n.b)
            elif n.k == "X" and n.x is None:
                n.x = "all"
                self.exits = True

    def pair(self, nodes):
        for i, n in enumerate(nodes):
            if n.k in ("B", "I"):
                self.pair(n.a)
                if n.b:
                    self.pair(n.b)
            if n.k == "C":
                if n.t == "jr":
                    continue
                want = "RC_PUT_U32(31, " + n.b[1].lower() + "u);"
                for j in range(i - 1, -1, -1):
                    p = nodes[j]
                    if p.k == "S" and p.t.lower() == want.lower():
                        nodes[j] = Node("T")
                        n.x = "ra"
                        break
                    if p.k not in ("S", "P", "T") or 31 in p.r or 31 in p.w or p.bar:
                        break
                for j in range(i - 1, -1, -1): # the pc: the call's
                    if nodes[j].k == "P":
                        nodes[j] = Node("T")
                        break
                    if nodes[j].k not in ("S", "T"):
                        break
                if i + 1 < len(nodes) and nodes[i + 1].k == "L":
                    self.after[nodes[i + 1].t] = n
        nodes[:] = [n for n in nodes if n.k != "T"]


# ---------------------------------------------------------------------------------------------- the analysis

class Analysis:
    """Three passes. `need`: which registers somebody may still read, wherever their value is - three sets: read for certain,
    perhaps read (the argument registers at a call through a pointer, everything where the code leaves for another function's
    middle), and read by this function's own statements before its next call (what a hand-written routine takes or gives back
    outside the convention: a matter between a call and its callee, never handed on through a third function). `dirt`: which locals are newer than the context, which gives what each exit stores back. `use`: which locals this
    function goes on to read, which gives what each entry loads."""

    def __init__(self, f, live_in, extra, any_out):
        """live_in: address -> what that function reads beyond the convention; extra / any_out: what this function's
        callers read of it beyond the convention."""
        self.f, self.live_in = f, live_in
        self.given = extra | any_out
        self.ret = ABI_RET | self.given
        self.need_at, self.use_at, self.dirt = {}, collections.defaultdict(frozenset), {}

    NONE = (frozenset(), frozenset(), frozenset())

    def needs(self):
        ret = (SAVED | {31} | self.given, RESULTS, frozenset())
        gone = (SAVED | {31}, EVERY, frozenset())
        none = self.NONE

        def back(nodes, d, m, e):
            for n in reversed(nodes):
                k = n.k
                if k == "S":
                    if n.bar:
                        n.live, e = d, n.r
                        d = (d - n.kill - (RESULTS if n.bar == 1 else frozenset())) | n.r | SAVED | ({3} if n.bar == 1 else frozenset())
                        m = EVERY
                    else:
                        if n.kill:
                            d, m, e = d - n.kill, m - n.kill, e - n.kill
                        if n.r:
                            d, e = d | n.r, e | n.r
                elif k == "L":
                    od, om, oe = self.need_at.get(n.t, none)
                    if d - od or m - om or e - oe:
                        self.need_at[n.t] = (od | d, om | m, oe | e)
                        self.changed = True
                    d, m, e = self.need_at.get(n.t, none)
                elif k == "G":
                    d, m, e = self.need_at.get(n.t, none)
                elif k == "X":
                    d, m, e = ret if n.x == "ret" else gone
                elif k == "I":
                    ad, am, ae = back(n.a, d, m, e)
                    if n.b:
                        d, m, e = back(n.b, d, m, e)
                    d, m, e = d | ad | n.r, m | am, e | ae | n.r
                elif k == "B":
                    d, m, e = back(n.a, d, m, e)
                elif k == "W":
                    for _, l in n.a:
                        ld, lm, le = self.need_at.get(l, none)
                        d, m, e = d | ld, m | lm, e | le
                elif k == "C":
                    n.live, n.own, e = d, e, frozenset()
                    if n.t == "jr":
                        d, m = d | SAVED, EVERY
                    else:
                        d = (d - RESULTS) | SAVED
                        if n.t == "jal":
                            d = d | self.live_in.get(n.a, frozenset())
                        m = ARGS
                        if n.x == "ra":
                            d, m = d - {31}, m - {31}
                elif k == "K":
                    n.live = d | m
            return d, m, e

        while True:
            self.changed = False
            top = back(self.f.nodes, *none)
            if not self.changed:
                return top

    # what is written in a local and not yet in the context, forwards
    def dirtiness(self):
        for pc, l in self.f.resume:
            self.dirt[l] = frozenset()
        while True:
            self.changed = False
            self.fwd(self.f.nodes, frozenset())
            if not self.changed:
                return

    def join(self, label, d):
        if d is None:
            return
        o = self.dirt.get(label)
        if o is None or d - o:
            self.dirt[label] = d if o is None else o | d
            self.changed = True

    def fwd(self, nodes, d):
        """d: the dirty registers, None where the code is never reached"""
        for n in nodes:
            k = n.k
            if k == "L":
                self.join(n.t, d)
                d = self.dirt.get(n.t)
                n.seen = d is not None
                continue
            n.seen = d is not None
            if d is None:
                if k in ("B", "I"):
                    d = self.fwd(n.a, None)
                    if n.b:
                        e = self.fwd(n.b, None)
                        d = e if d is None else d if e is None else d | e
                continue
            if k == "S":
                n.x = d
                if n.bar:
                    n.wb = d
                    d = frozenset()
                d = (d | n.w) - n.clean
            elif k == "G":
                self.join(n.t, d)
                d = None
            elif k == "X":
                n.wb = d & self.ret if n.x == "ret" else d
                d = None
            elif k == "I":
                a = self.fwd(n.a, d)
                b = self.fwd(n.b, d) if n.b else d
                d = b if a is None else a if b is None else a | b
            elif k == "B":
                d = self.fwd(n.a, d)
            elif k == "W":
                for _, l in n.a:
                    self.join(l, d)
            elif k == "C":
                if n.t == "jr":
                    want = d
                else:
                    want = d & (ABI_IN | (n.live - RESULTS) | (self.live_in.get(n.a, frozenset()) if n.t == "jal" else frozenset()))
                    if n.x == "ra":
                        want = want - {31}
                n.wb = want
                d = frozenset()
            elif k == "K":
                n.wb = d & n.live
        return d

    def uses(self):
        none = frozenset()

        def back(nodes, u):
            for n in reversed(nodes):
                k = n.k
                if k == "L":
                    if u - self.use_at[n.t]:
                        self.use_at[n.t] = self.use_at[n.t] | u
                        self.changed = True
                    u = self.use_at[n.t]
                    continue
                if not n.seen and k not in ("B", "I"):
                    continue
                if k == "S":
                    if n.bar:
                        n.ld = u - n.w
                        u = n.wb | n.r
                    else:
                        if n.kill:
                            u = u - n.kill
                        if n.r:
                            u = u | n.r
                elif k == "G":
                    u = self.use_at[n.t]
                elif k == "X":
                    u = n.wb
                elif k == "I":
                    a = back(n.a, u)
                    u = a | (back(n.b, u) if n.b else u) | n.r
                elif k == "B":
                    u = back(n.a, u)
                elif k == "W":
                    for _, l in n.a:
                        u = u | self.use_at[l]
                elif k == "C":
                    n.ld = u
                    u = n.wb
                elif k == "K":
                    u = u | n.wb
            return u

        while True:
            self.changed = False
            top = back(self.f.nodes, none)
            if not self.changed:
                return top


# ---------------------------------------------------------------------------------------------- writing it

def back_to_context(regs):
    out = []
    for r in sorted(regs):
        out.append("LC_FCC_WB();" if r == FCC else "RC_AST();" if r == VACC else f"ctx->{SPECIAL[r]} = rc_{SPECIAL[r]};" if r in SPECIAL
                   else f"RC_VST({r - V});" if r >= V else f"RC_FST({r - F});" if r >= F else f"RC_WB({r});")
    return " ".join(out)


def from_context(regs):
    out = []
    for r in sorted(regs):
        out.append("LC_FCC_LD();" if r == FCC else "RC_ALD();" if r == VACC else f"rc_{SPECIAL[r]} = ctx->{SPECIAL[r]};" if r in SPECIAL
                   else f"RC_VLD({r - V});" if r >= V else f"RC_FLD({r - F});" if r >= F else f"RC_LD({r});")
    return " ".join(out)


class Writer:
    def __init__(self, f, an, top):
        self.f, self.an, self.out = f, an, []
        used = f.regs
        o = self.out
        o.append(f.head.replace('#include "ps2_register_cache.h"', '#include "ps2_register_cache.h"\n#include "ps2_lean.h"').rstrip("\n"))
        o.append(f"void {f.name}(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {{")
        g = [r for r in sorted(used) if r < F]
        if g:
            o.append("    uint64_t " + ", ".join(f"rc_{r} = 0" for r in g) + ";")
        g = [r for r in sorted(used) if F <= r < V]
        if g:
            o.append("    float " + ", ".join(f"rf_{r - F} = 0.0f" for r in g) + ";")
        g = [("rvacc" if r == VACC else f"rv_{r - V}") for r in sorted(used) if V <= r <= VACC]
        if g:
            o.append("    __m128 " + ", ".join(f"{r} = _mm_setzero_ps()" for r in g) + ";")
        g = [f"rc_{SPECIAL[r]} = 0" for r in sorted(used) if r in SPECIAL]
        if g:
            o.append("    uint64_t " + ", ".join(g) + ";")
        if FCC in used:
            o.append("    bool fcc = false;")
        res = [(pc, l) for pc, l in f.resume if pc != f.entry]
        far = any(pc < f.entry or (pc - f.entry) >> 2 > 0xFFFF for pc, _ in res)
        if far:
            raise Odd("a resume point outside the function")
        self.used_after = set()
        if res:
            res.sort()
            o.append(f"    static const uint16_t kResume[] = {{{', '.join(str((pc - f.entry) >> 2) for pc, _ in res)}}};")
            o.append(f"    if (ctx->pc != 0x{f.entry:x}u) [[unlikely]] {{")
            o.append(f"        switch (LC_RESUME(ctx->pc - 0x{f.entry:x}u, kResume, {len(res)}u)) {{")
            for i, (pc, l) in enumerate(res):
                if l in f.after and f.after[l].seen:
                    self.used_after.add(l)
                    o.append(f"            case {i}: goto resume_{l};")
                else:
                    o.append(f"            case {i}: {from_context(an.use_at[l])} goto label_{l};")
            o.append("            default: break;")
            o.append("        }")
            o.append("    }")
        self.line(1, from_context(top))
        self.after_of = {id(n): l for l, n in f.after.items()}
        self.targets = set(l for _, l in f.resume)
        self.find_targets(f.nodes)
        self.nodes(f.nodes, 1)
        o.append("}")

    def find_targets(self, nodes):
        for n in nodes:
            if n.k == "G" and n.seen:
                self.targets.add(n.t)
            elif n.k == "W" and n.seen:
                self.targets.update(l for _, l in n.a)
            elif n.k in ("B", "I"):
                self.find_targets(n.a)
                if n.b:
                    self.find_targets(n.b)

    def line(self, d, s):
        if s:
            self.out.append("    " * d + s)

    def nodes(self, nodes, d):
        for i, n in enumerate(nodes):
            k = n.k
            if not n.seen and k not in ("B", "I"):
                continue
            if k == "L":
                if n.t in self.targets:
                    self.line(0, f"label_{n.t}:;")
            elif k == "G":
                self.line(d, f"goto label_{n.t};")
            elif k == "P":
                self.line(d, f"ctx->pc = {n.t};")
            elif k == "S":
                t = n.t
                if "RC_VEC(" in t: # the whole register from the context when the local has nothing newer
                    t = re.sub(r"\bRC_VEC\((\d+)\)", lambda m: m[0] if int(m[1]) in n.x else f"RC_CTXV({m[1]})", t)
                self.line(d, back_to_context(n.wb) if n.bar else "")
                self.line(d, t)
                self.line(d, from_context(n.ld) if n.bar else "")
            elif k == "X":
                self.line(d, back_to_context(n.wb))
                if n.t:
                    self.line(d, n.t)
            elif k == "B":
                if any(x.seen for x in n.a) or not n.seen and self.has_labels(n.a):
                    self.line(d, "{")
                    self.nodes(n.a, d + 1)
                    self.line(d, "}")
            elif k == "I":
                if n.seen:
                    self.line(d, f"if ({n.t}) {{")
                    self.nodes(n.a, d + 1)
                    if n.b:
                        self.line(d, "} else {")
                        self.nodes(n.b, d + 1)
                    self.line(d, "}")
                elif self.has_labels(n.a) or n.b and self.has_labels(n.b):
                    raise Odd("a label inside a branch never reached")
            elif k == "W":
                self.line(d, "switch (jumpTarget) {")
                for c, l in n.a:
                    self.line(d + 1, f"case {c}u: goto label_{l};")
                self.line(d + 1, "default: break;")
                self.line(d, "}")
            elif k == "K":
                self.line(d, f"if (LC_DUE()) {{ {back_to_context(n.wb)} ctx->pc = {n.t}; return; }}")
            elif k == "C":
                self.line(d, back_to_context(n.wb))
                ra = "" if n.x == "ra" else "_KEEP_RA"
                if n.t == "jal":
                    self.line(d, f"LC_CALL{ra}(0x{n.a:X}u, {n.b[0]}u, {n.b[1]}u);")
                elif n.t == "jalr":
                    self.line(d, f"LC_CALL_REG{ra}(jumpTarget, {n.b[0]}u, {n.b[1]}u);")
                else:
                    self.line(d, f"LC_JUMP_REG(jumpTarget, {n.b[0]}u, {n.b[1]}u);")
                l = self.after_of.get(id(n))
                if l in self.used_after:
                    self.line(0, f"resume_{l}:;")
                self.line(d, from_context(n.ld))

    def has_labels(self, nodes):
        return any(n.k == "L" and n.t in self.targets or n.k in ("B", "I") and (self.has_labels(n.a) or n.b and self.has_labels(n.b)) for n in nodes)


# ---------------------------------------------------------------------------------------------- all the game

WEIRD_IN = EVERY - ABI_IN
WEIRD_OUT = EVERY - ABI_RET


def worker(pipe, src, names):
    fs, odd, reads = {}, {}, {}
    for name in names:
        text = (src / (name + ".cpp")).read_text(encoding="utf-8")
        try:
            fs[name] = Function(name, text)
        except (Odd, ValueError) as e:
            odd[name] = str(e)
            named = {int(n) + {"F": F, "V": V}.get(k, 0) for k, n in R_DECL.findall(text) if n}
            reads[name] = frozenset(named) & WEIRD_IN
    pipe.send(({n: (f.entry, f.exits, sorted({c.a for c in f.calls if c.t == "jal"})) for n, f in fs.items()}, odd, reads))
    while True:
        job = pipe.recv()
        if job is None:
            return
        kind, live_in, extra, any_out, which = job
        res = {}
        for name in which:
            f = fs.get(name)
            if f is None:
                continue
            an = Analysis(f, live_in, extra.get(f.entry, frozenset()), any_out)
            if kind == "ipa":
                top = an.needs()[2]
                outs = collections.defaultdict(frozenset)
                for c in f.calls:
                    w = c.own & WEIRD_OUT
                    if w:
                        outs[c.a if c.t == "jal" else c.t] = outs[c.a if c.t == "jal" else c.t] | w
                res[name] = (top & WEIRD_IN, dict(outs))
            else:
                try:
                    an.needs()
                    an.dirtiness()
                    top = an.uses()
                    res[name] = "\n".join(Writer(f, an, top).out) + "\n"
                except Odd as e:
                    odd[name] = str(e)
                    res[name] = None
        if kind == "ipa":
            pipe.send(res)
        else:
            out = live_in_out
            n = 0
            for name, t in res.items():
                if t is None:
                    continue
                p = out / (name + ".cpp")
                if not p.exists() or p.read_text(encoding="utf-8") != t:
                    p.write_text(t, encoding="utf-8", newline="\n")
                n += 1
            pipe.send((n, odd))


live_in_out = None


def start(pipe, src, names, out):
    global live_in_out
    live_in_out = out
    worker(pipe, src, names)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source", type=pathlib.Path)
    ap.add_argument("out", type=pathlib.Path)
    ap.add_argument("--report", action="store_true")
    ap.add_argument("--only")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    names = sorted(p[:-4] for p in os.listdir(a.source) if re.match(r"^\w+_0x[0-9a-f]+\.cpp$", p))
    if a.only:
        names = [n for n in names if a.only in n]
    parts = [names[i::a.jobs] for i in range(a.jobs)]
    pipes, ps = [], []
    for part in parts:
        x, y = mp.Pipe()
        p = mp.Process(target=start, args=(y, a.source, part, a.out), daemon=True)
        p.start()
        pipes.append(x)
        ps.append(p)
    info, odd, reads = {}, {}, {}
    for x in pipes:
        i, o, r = x.recv()
        info.update(i)
        odd.update(o)
        reads.update(r)
    by_addr = {e: n for n, (e, _, _) in info.items()}
    callers = collections.defaultdict(set)
    for n, (_, _, cs) in info.items():
        for c in cs:
            callers[c].add(n)
    # What the functions read and give back beyond the calling convention, until nothing changes. (A function written as it
    # was reads whatever it names: its callers keep everything for it.)
    live_in = {int(n.rsplit("_0x", 1)[1], 16): r for n, r in reads.items()}
    extra, any_out, todo, rounds = {}, frozenset(), set(info), 0
    while todo:
        rounds += 1
        for x, part in zip(pipes, parts):
            x.send(("ipa", live_in, extra, any_out, [n for n in part if n in todo]))
        todo = set()
        grown = any_out
        for x in pipes:
            for n, (li, outs) in x.recv().items():
                e = info[n][0]
                if li - live_in.get(e, frozenset()):
                    live_in[e] = live_in.get(e, frozenset()) | li
                    todo |= callers[e]
                for t, w in outs.items():
                    if t in ("jalr", "jr"): # (nothing can count on what a pointer's function leaves in them: a path never taken)
                        continue
                    if w - extra.get(t, frozenset()):
                        extra[t] = extra.get(t, frozenset()) | w
                        if t in by_addr:
                            todo.add(by_addr[t])
                            if info[by_addr[t]][1]: # (it can go on in another function: anything it jumps to gives them back)
                                grown = grown | w
        if grown != any_out:
            any_out = grown
            todo = set(info)
    done = 0
    for x, part in zip(pipes, parts):
        x.send(("write", live_in, extra, any_out, part))
    for x in pipes:
        n, o = x.recv()
        done += n
        odd.update(o)
        x.send(None)
    # the rest of the folder, and the functions written as they were
    for p in a.source.iterdir():
        if p.is_file() and (p.stem in odd or p.stem not in info) and (not a.only or p.stem in names):
            t = p.read_bytes().replace(b'#include "ps2_register_cache.h"', b'#include "ps2_register_cache.h"\n#include "ps2_lean.h"')
            q = a.out / p.name
            if not q.exists() or q.read_bytes() != t:
                q.write_bytes(t)
    why = collections.Counter(re.sub(r"0x[0-9a-fA-F]+|\d+", "N", w)[:60] for w in odd.values())
    print(f"{done} functions made lean, {len(odd)} written as they were; {rounds} rounds")
    if a.report:
        for w, n in why.most_common(20):
            print(f"  {n}  {w}   e.g. {next(k for k, v in odd.items() if re.sub(r'0x[0-9a-fA-F]+|[0-9]+', 'N', v)[:60] == w)}")
        print("read beyond the convention by functions called directly:")
        c = collections.Counter()
        for e, s in live_in.items():
            if e in callers and by_addr.get(e) in info:
                c[tuple(sorted(s))] += 1
        for s, n in c.most_common(12):
            print("  ", n, s, "" if n > 400 else " ".join(by_addr[e] for e, x in live_in.items() if e in callers and tuple(sorted(x)) == s and by_addr.get(e) in info)[:300])
        print("given back beyond the convention:", "any:", sorted(any_out))
        for e, s in sorted(extra.items())[:40]:
            print(f"   {e:06x} {by_addr.get(e, '?')} {sorted(s)}")


if __name__ == "__main__":
    main()
