#!/usr/bin/env python
"""Frida tracer for SteamWorld Heist 2.exe (Steam RVAs, image base 0x140000000).

  python tools/re/trace.py [--spawn] [--secs 60] [--max-hits 50] [--out file] <rva|symbol>[:nargs] ...

Per hit: thread, first args (rcx rdx r8 r9 + stack), return value, backtrace as exe RVAs (with symbol names from
docs/exe/symbols.tsv). Attaches to a running game (default) or spawns it (--spawn; game folder as cwd).
Hard timeout (--secs); detaches and exits cleanly. Output is JSON lines on stdout (or --out).
"""
import argparse, json, os, sys, time, subprocess

try:
    import frida
except ImportError:
    sys.exit("pip install frida")

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SYMBOLS = os.path.join(ROOT, "docs", "exe", "symbols.tsv")
GAME_DIR = r"C:\Program Files (x86)\Steam\steamapps\common\SteamWorld Heist 2"
EXE = "SteamWorld Heist 2.exe"

JS = r"""
const mod = Process.getModuleByName(%(exe)s);
const targets = %(targets)s;
const maxHits = %(maxhits)d;
const names = %(names)s;
function rvaOf(p) {
  const o = p.sub(mod.base);
  return (o.compare(0) >= 0 && o.compare(mod.size) < 0) ? o.toUInt32() : null;
}
for (const t of targets) {
  let hits = 0;
  Interceptor.attach(mod.base.add(t.rva), {
    onEnter(args) {
      if (hits >= maxHits) return;
      hits++;
      this.hit = hits;
      const a = [];
      for (let i = 0; i < t.nargs; i++) a.push(args[i].toString());
      const bt = Thread.backtrace(this.context, Backtracer.FUZZY).map(rvaOf).filter(x => x !== null).slice(0, 8);
      this.rec = {rva: t.rva, name: t.name, hit: hits, tid: this.threadId, args: a, bt: bt, t: Date.now()};
      if (t.strview) { try { const sv = args[1]; this.rec.str = sv.readPointer().readUtf8String(sv.add(8).readU64().toNumber()); } catch (e) { this.rec.str = null; } }
      if (t.deref) this.rec.mem = a.slice(0, 2).map(s => { try { return hexdump(ptr(s), {length: 32, header: false, ansi: false}); } catch (e) { return null; } });
      send(this.rec);
    },
    onLeave(ret) {
      if (this.hit) send({ret_of: t.rva, hit: this.hit, ret: ret.toString()});
    }
  });
}
send({ready: true, base: mod.base.toString()});
"""


def load_symbols():
    syms = {}
    if os.path.exists(SYMBOLS):
        for line in open(SYMBOLS, encoding="utf-8"):
            p = line.rstrip("\n").split("\t")
            if len(p) >= 3 and p[0].startswith("0x"):
                syms[int(p[0], 16)] = p[2]
    return syms


def parse_target(text, syms):
    nargs = 4
    deref = strview = False
    if ":" in text:
        text, n = text.rsplit(":", 1)
        deref = n.endswith("d")
        strview = n.endswith("s")
        nargs = int(n.rstrip("ds"))
    if text.lower().startswith("0x") or text.isdigit():
        rva = int(text, 0)
    else:
        by_name = {v: k for k, v in syms.items()}
        if text not in by_name:
            sys.exit("unknown symbol " + text)
        rva = by_name[text]
    return {"rva": rva, "name": syms.get(rva, ""), "nargs": nargs, "deref": deref, "strview": strview}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("targets", nargs="+", help="<0xrva|symbol>[:nargs[d]] (d = hexdump first two args, s = arg1 is a string_view {ptr,len}: log text)")
    ap.add_argument("--spawn", action="store_true")
    ap.add_argument("--secs", type=float, default=60)
    ap.add_argument("--max-hits", type=int, default=50, help="per target")
    ap.add_argument("--out")
    args = ap.parse_args()

    syms = load_symbols()
    targets = [parse_target(t, syms) for t in args.targets]
    out = open(args.out, "w", encoding="utf-8") if args.out else sys.stdout

    dev = frida.get_local_device()
    proc = None
    if args.spawn:
        pid = dev.spawn([os.path.join(GAME_DIR, EXE)], cwd=GAME_DIR)
    else:
        found = [p for p in dev.enumerate_processes() if p.name.lower() == EXE.lower()]
        if not found:
            sys.exit("game not running (use --spawn)")
        pid = found[0].pid
    session = dev.attach(pid)

    def on_message(msg, _data):
        if msg["type"] == "send":
            p = msg["payload"]
            if "bt" in p:
                p["bt"] = [{"rva": hex(r), "sym": syms.get(r, "")} for r in p["bt"]]
                p["rva"] = hex(p["rva"])
            out.write(json.dumps(p) + "\n")
            out.flush()
        elif msg["type"] == "error":
            print(msg.get("description"), file=sys.stderr)

    script = session.create_script(JS % {
        "exe": json.dumps(EXE), "targets": json.dumps(targets), "maxhits": args.max_hits, "names": "{}"})
    script.on("message", on_message)
    script.load()
    if args.spawn:
        dev.resume(pid)
    deadline = time.time() + args.secs
    try:
        while time.time() < deadline:
            time.sleep(0.2)
    finally:
        try:
            script.unload()
            session.detach()
        except Exception:
            pass
        if args.spawn:
            subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)


if __name__ == "__main__":
    main()
