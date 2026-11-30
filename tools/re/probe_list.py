"""Call probe list for the Coop dll (netplay/15_probe.c, test only): for each Steam RVA the shortest prologue >= 14 bytes
that can be moved into a trampoline (no rip-relative operand, no relative branch). Writes lines "rva len hexbytes name".

  python tools/re/probe_list.py 0x13f410:GiveLoot 0x141d00:GiveMoney ... > swh2_probe.txt
  python tools/re/probe_list.py @names.txt > swh2_probe.txt     (one "rva[:name]" per line, # comments)
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xref

X = xref.X

def prologue(rva):
    n = 0
    for i in X.dis(rva, 10):
        if 'rip' in i.op_str: return None, f"rip-relative at {i.address:#x}: {i.mnemonic} {i.op_str}"
        if i.mnemonic.startswith('j') or i.mnemonic in ('call', 'loop', 'ret'):
            return None, f"branch at {i.address:#x}: {i.mnemonic}"
        n += i.size
        if n >= 14: return n, None
    return None, "too short"

def main(args):
    items = []
    for a in args:
        if a.startswith('@'):
            items += [l.split('#')[0].strip() for l in open(a[1:], encoding='utf-8')]
        else:
            items.append(a)
    for it in filter(None, items):
        rva_s, _, name = it.partition(':')
        rva = int(rva_s, 16)
        f = X.func_start(rva)
        if not f or f[0] != rva:
            print(f"# {rva:#x} {name}: not a function start (pdata: {f and hex(f[0])})", file=sys.stderr)
            continue
        n, why = prologue(rva)
        if not n:
            print(f"# {rva:#x} {name}: {why}", file=sys.stderr)
            continue
        print(f"{rva:#x} {n} {X.img[rva:rva + n].hex()} {name or '-'}")

if __name__ == "__main__":
    main(sys.argv[1:])
