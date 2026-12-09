# Ghidra (headless, via pyghidra) front end for the Steam SteamWorld Heist 2.exe: apply docs/exe/symbols.tsv names,
# export grep-able pseudo-C + call graph + strings + RTTI, live decompile/xrefs. Workflow: docs/exe/README.md.
import argparse
import csv
import os
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
GHIDRA_DIR = Path(os.environ.get("GHIDRA_INSTALL_DIR", r"C:\Program Files\ghidra"))
PROJECT_DIR = Path(os.environ.get("SWH2_GHIDRA_PROJECT", r"C:\Users\user\GhidraProjects"))
PROJECT_NAME = "SWH2"
PROGRAM_PATH = "/swh2_steam.exe"
EXPORT_DIR = PROJECT_DIR / "export"
SYMBOLS_TSV = REPO / "docs" / "exe" / "symbols.tsv"
SYMBOL_FIELDS = ["rva", "kind", "name", "note", "source"]
CHUNK_SHIFT = 16  # one decomp file per 64 KB of RVA space
DECOMPILE_TIMEOUT_S = 60


def start():
    import logging
    import pyghidra
    # pyghidra 3.2 + JPype 1.8 log a harmless traceback for java.lang.Object/Class property customization
    logging.getLogger("pyghidra.properties").setLevel(logging.CRITICAL)
    pyghidra.start(install_dir=GHIDRA_DIR)
    return pyghidra


class Session:
    """Open program in the shared project; call save() to persist changes, close() always."""

    def __init__(self):
        pg = start()
        from ghidra.util.task import TaskMonitor
        self.monitor = TaskMonitor.DUMMY
        self.project = pg.open_project(PROJECT_DIR, PROJECT_NAME)
        self.program, self.consumer = pg.consume_program(self.project, PROGRAM_PATH)
        self.base = self.program.getImageBase()
        self.listing = self.program.getListing()
        self.fm = self.program.getFunctionManager()
        self.refs = self.program.getReferenceManager()
        self.symtab = self.program.getSymbolTable()

    def rva(self, addr):
        return addr.subtract(self.base)

    def addr(self, rva):
        return self.base.add(rva)

    def resolve(self, text):
        """RVA (0x1adae0), VA (0x1401adae0) or symbol name -> Address."""
        if text.lower().startswith("0x"):
            value = int(text, 16)
            return self.base.getNewAddress(value) if value >= self.base.getOffset() else self.addr(value)
        syms = list(self.symtab.getSymbols(text))
        if not syms:
            sys.exit(f"unknown symbol: {text}")
        return syms[0].getAddress()

    def func_label(self, f):
        return f"0x{self.rva(f.getEntryPoint()):x} {f.getName(True)}" if f else "?"

    def save(self, description):
        self.program.save(description, self.monitor)

    def close(self):
        self.program.release(self.consumer)
        self.project.close()


def new_decompiler(session):
    from ghidra.app.decompiler import DecompInterface, DecompileOptions
    ifc = DecompInterface()
    opts = DecompileOptions()
    opts.grabFromProgram(session.program)
    ifc.setOptions(opts)
    ifc.openProgram(session.program)
    return ifc


def decompile(ifc, f, monitor):
    res = ifc.decompileFunction(f, DECOMPILE_TIMEOUT_S, monitor)
    if res is None or not res.decompileCompleted():
        return f"/* decompile failed: {res.getErrorMessage() if res else 'no result'} */\n"
    return str(res.getDecompiledFunction().getC()).replace("\r\n", "\n")


# ---- symbols.tsv ----

def read_symbols(path=SYMBOLS_TSV):
    if not path.exists():
        return []
    with open(path, encoding="utf-8", newline="") as fh:
        return list(csv.DictReader(fh, delimiter="\t"))


def write_symbols(rows, path=SYMBOLS_TSV):
    rows = sorted(rows, key=lambda r: int(r["rva"], 16))
    with open(path, "w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=SYMBOL_FIELDS, delimiter="\t", lineterminator="\n", extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)


def apply_row(s, row):
    """Name one address in the Ghidra DB. Returns a problem string or None."""
    from ghidra.program.model.symbol import SourceType
    from ghidra.program.model.listing import CodeUnit
    addr = s.addr(int(row["rva"], 16))
    name, kind, note = row["name"].strip(), row["kind"].strip(), (row.get("note") or "").strip()
    if kind == "func":
        f = s.fm.getFunctionAt(addr)
        if f is None:
            from ghidra.app.cmd.function import CreateFunctionCmd
            if not CreateFunctionCmd(addr).applyTo(s.program, s.monitor):
                return f"cannot create function at {row["rva"]}"
            f = s.fm.getFunctionAt(addr)
        if not name.startswith("sub_"):
            f.setName(name, SourceType.USER_DEFINED)
        if note:
            f.setComment(note)
        return None
    if not name.startswith("sub_"):
        sym = s.symtab.createLabel(addr, name, SourceType.USER_DEFINED)
        sym.setPrimary()
    if note:
        cu = s.listing.getCodeUnitContaining(addr)
        if cu is not None:
            cu.setComment(CodeUnit.EOL_COMMENT, note)
    return None


def cmd_apply(args):
    rows = read_symbols()
    s = Session()
    problems = []
    try:
        tx = s.program.startTransaction("apply symbols.tsv")
        try:
            for row in rows:
                try:
                    p = apply_row(s, row)
                except Exception as e:  # bad name / overlapping code: report, keep going
                    p = f"{row['rva']} {row['name']}: {e}"
                if p:
                    problems.append(p)
        finally:
            s.program.endTransaction(tx, True)
        s.save("apply symbols.tsv")
    finally:
        s.close()
    print(f"applied {len(rows) - len(problems)}/{len(rows)}")
    for p in problems:
        print("  !", p)


def cmd_apply_auto(args):
    """Apply export/autonames.tsv (tools/re/classify.py) with SourceType.ANALYSIS; never touches user-defined names."""
    with open(EXPORT_DIR / "autonames.tsv", encoding="utf-8") as fh:
        rows = list(csv.DictReader(fh, delimiter="\t"))
    s = Session()
    from ghidra.program.model.symbol import SourceType  # needs the JVM started by Session
    done = 0
    try:
        tx = s.program.startTransaction("apply autonames")
        try:
            for row in rows:
                f = s.fm.getFunctionAt(s.addr(int(row["rva"], 16)))
                if f is None or f.getSymbol().getSource() == SourceType.USER_DEFINED:
                    continue
                if f.getName() != row["name"]:
                    f.setName(row["name"], SourceType.ANALYSIS)
                    done += 1
        finally:
            s.program.endTransaction(tx, True)
        s.save("apply autonames")
    finally:
        s.close()
    print(f"auto-named {done}/{len(rows)}")


def cmd_name(args):
    rows = [r for r in read_symbols() if int(r["rva"], 16) != int(args.rva, 16)]
    row = {"rva": f"0x{int(args.rva, 16):x}", "kind": args.kind, "name": args.name, "note": args.note or "", "source": args.source or ""}
    rows.append(row)
    write_symbols(rows)
    s = Session()
    try:
        tx = s.program.startTransaction("name")
        try:
            p = apply_row(s, row)
        finally:
            s.program.endTransaction(tx, True)
        s.save("name")
    finally:
        s.close()
    print(p or f"named {row['rva']} {row['name']}")


# ---- live queries ----

def cmd_decomp(args):
    s = Session()
    try:
        ifc = new_decompiler(s)
        for target in args.targets:
            a = s.resolve(target)
            f = s.fm.getFunctionContaining(a)
            if f is None:
                print(f"// no function at {target}")
                continue
            print(f"//// {s.func_label(f)}")
            print(decompile(ifc, f, s.monitor))
        ifc.dispose()
    finally:
        s.close()


def cmd_xrefs(args):
    s = Session()
    try:
        for target in args.targets:
            a = s.resolve(target)
            print(f"== refs to 0x{s.rva(a):x} ({s.symtab.getPrimarySymbol(a) or ''})")
            for r in s.refs.getReferencesTo(a):
                frm = r.getFromAddress()
                print(f"  0x{s.rva(frm):x} {r.getReferenceType()}  in {s.func_label(s.fm.getFunctionContaining(frm))}")
    finally:
        s.close()


# ---- bulk export ----

def export_strings(s, out):
    with open(out / "strings.tsv", "w", encoding="utf-8", newline="") as fh:
        fh.write("rva\tfunctions_referencing\tstring\n")
        for d in s.listing.getDefinedData(True):
            if not d.hasStringValue():
                continue
            users = sorted({f"0x{s.rva(f.getEntryPoint()):x}" for r in s.refs.getReferencesTo(d.getAddress())
                            if (f := s.fm.getFunctionContaining(r.getFromAddress())) is not None})
            text = str(d.getDefaultValueRepresentation()).replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")
            fh.write(f"0x{s.rva(d.getAddress()):x}\t{','.join(users)}\t{text}\n")


def export_vtables(s, out):
    """RTTI analyzer labels vtables 'vftable' inside the class namespace; list slots until a non-function pointer."""
    mem = s.program.getMemory()
    ptr = s.program.getDefaultPointerSize()
    with open(out / "vtables.tsv", "w", encoding="utf-8", newline="") as fh:
        fh.write("vtable_rva\tclass\tslot\tfunc_rva\tfunc_name\n")
        for sym in s.symtab.getAllSymbols(True):
            if sym.getName() != "vftable":
                continue
            cls = sym.getParentNamespace().getName(True)
            a = sym.getAddress()
            for slot in range(512):
                try:
                    target = s.base.getNewAddress(mem.getLong(a.add(slot * ptr)))
                except Exception:
                    break
                f = s.fm.getFunctionAt(target)
                if f is None:
                    break
                fh.write(f"0x{s.rva(a):x}\t{cls}\t{slot}\t0x{s.rva(target):x}\t{f.getName(True)}\n")


def cmd_export(args):
    out = Path(args.out)
    (out / "decomp").mkdir(parents=True, exist_ok=True)
    s = Session()
    try:
        funcs = [f for f in s.fm.getFunctions(True) if not f.isExternal()]
        print(f"{len(funcs)} functions", flush=True)
        with open(out / "functions.tsv", "w", encoding="utf-8", newline="") as ft, \
                open(out / "calls.tsv", "w", encoding="utf-8", newline="") as fc:
            ft.write("rva\tname\tsize\tcallers\tcallees\tthunk\tsignature\n")
            fc.write("caller_rva\tcallee (rva, or ext:<import name>)\n")
            for f in funcs:
                callers = f.getCallingFunctions(s.monitor)
                callees = f.getCalledFunctions(s.monitor)
                rva = s.rva(f.getEntryPoint())
                ft.write(f"0x{rva:x}\t{f.getName(True)}\t{f.getBody().getNumAddresses()}\t{callers.size()}\t"
                         f"{callees.size()}\t{int(f.isThunk())}\t{f.getPrototypeString(False, False)}\n")
                for c in callees:
                    callee = f"ext:{c.getName(True)}" if c.isExternal() else f"0x{s.rva(c.getEntryPoint()):x}"
                    fc.write(f"0x{rva:x}\t{callee}\n")
        export_strings(s, out)
        export_vtables(s, out)
        print("tables written", flush=True)
        if args.no_decomp:
            return
        local = threading.local()
        decompilers = []
        lock = threading.Lock()

        def work(f):
            if not hasattr(local, "ifc"):
                local.ifc = new_decompiler(s)
                with lock:
                    decompilers.append(local.ifc)
            return f, decompile(local.ifc, f, s.monitor)

        chunks = {}
        targets = [f for f in funcs if not f.isThunk()]
        done = 0
        with ThreadPoolExecutor(args.threads) as pool:
            for f, code in pool.map(work, targets):
                rva = s.rva(f.getEntryPoint())
                chunks.setdefault(rva >> CHUNK_SHIFT, []).append(f"//// 0x{rva:x} {f.getName(True)}\n{code}\n")
                done += 1
                if done % 5000 == 0:
                    print(f"decompiled {done}/{len(targets)}", flush=True)
        for key, parts in chunks.items():
            (out / "decomp" / f"r{key:04x}.c").write_text("".join(parts), encoding="utf-8", newline="\n")
        for ifc in decompilers:
            ifc.dispose()
        print(f"decompiled {done} functions into {len(chunks)} files", flush=True)
    finally:
        s.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("apply", help="apply docs/exe/symbols.tsv to the Ghidra DB").set_defaults(fn=cmd_apply)
    sub.add_parser("apply-auto", help="apply export/autonames.tsv from classify.py").set_defaults(fn=cmd_apply_auto)
    p = sub.add_parser("name", help="add/replace one symbols.tsv row and apply it")
    p.add_argument("rva"); p.add_argument("name"); p.add_argument("--kind", default="func")
    p.add_argument("--note"); p.add_argument("--source")
    p.set_defaults(fn=cmd_name)
    p = sub.add_parser("decomp", help="live pseudo-C of the functions containing these addresses/names")
    p.add_argument("targets", nargs="+"); p.set_defaults(fn=cmd_decomp)
    p = sub.add_parser("xrefs", help="references to these addresses/names")
    p.add_argument("targets", nargs="+"); p.set_defaults(fn=cmd_xrefs)
    p = sub.add_parser("export", help="bulk export (functions/calls/strings/vtables .tsv + decomp/*.c)")
    p.add_argument("--out", default=str(EXPORT_DIR)); p.add_argument("--threads", type=int, default=10)
    p.add_argument("--no-decomp", action="store_true")
    p.set_defaults(fn=cmd_export)
    args = ap.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
