"""Bucket every RTTI class and every function of the exe as engine|gameplay|shared|unknown, print coverage, make auto-names.
Offline over C:\\Users\\user\\GhidraProjects\\export (functions/vtables/calls/strings.tsv). Writes docs/exe/classes.tsv,
docs/exe/sources.tsv, export/buckets.tsv (rva bucket name size callers source) and export/autonames.tsv (applied by `gh.py apply-auto`).
Usage: python tools/re/classify.py [--area] [--unknown] [--todo N]
  --area per-area class table; --unknown unbucketed classes; --todo N = top N unnamed gameplay functions (by callers).
"Named" = row in docs/exe/symbols.tsv (a real finding); auto-names (vt_*, src_*, in_*, s_*) and Ghidra library-ID names don't count.
"""
import csv, re, sys, collections
from pathlib import Path

EXPORT = Path(r"C:\Users\user\GhidraProjects\export")
OUT = Path(__file__).resolve().parents[2] / "docs" / "exe" / "classes.tsv"

# order matters: first match wins. Engine = rendering/physics/audio/STL/SDK/templates-of-infrastructure.
ENGINE = re.compile(
    r"^(std::|type_info|b2|fmt::|mkvparser|pugi|utf8|CCallback|ISteam|Steam|stbi|png|`|protected:|private:|public:|boost::|tinyxml|Json|lua|"
    r"imf::(System$|SDL|OAL|OpenAL|DX|D3D|Vulkan|GL|Shader|Texture|Vertex|Render|Gfx|Audio|Sound|Music|Mixer|Particle|Blur|"
    r"Bloom|Deferred|Forward|Quad|Geometry|Stream|Skybox|Rescale|Scene[A-Za-z]*Renderer|BaseColor|Zip|Filesystem|Bundle|"
    r"Memory|Allocator|Thread|Job[A-Z]?[a-z]*Queue|File|Path|Input|Gamepad|Keyboard|Mouse|Rumble|IRumble|Window|Display|"
    r"Profiler|Log|Debug|Console|Mod|DesktopMod|Settings|ManualSingleton|Singleton|Pool|Delegate|Event|Signal|Property|"
    r"Entity(ComponentTable|ComponentType)|DefinitionBase_AutoDecl|DefinitionTable|IDefinition|Resource|Asset|Loader|"
    r"Compress|Crypt|Hash|Random|Math|Camera|Light|Fringe|Animation|Skinned|Bone|Skeleton|Mesh|Material|Font|TextStyle|"
    r"Atlas|Sprite|Draw|Pass|Buffer|Target|Cube|Lut|Fade|Fog|Water|Sky))"
)
LEAD_LAMBDA = re.compile(r"::__l\d+::|^`|Renderer|Driver|Compute|Graphics|IFileStream|IMusic|AudioAsset|Exception$|FatalError")
SYMBOLS = OUT.with_name("symbols.tsv")
FUNCLET = re.compile(r"^(Unwind|Catch)@")  # SEH funclets (~65k): not real functions, excluded from all counts
# names we may (re)generate: Ghidra default + our own auto prefixes. Anything else not in symbols.tsv = library-ID name.
AUTO_OK = re.compile(r"^(FUN_|vt_|src_|in_|s_)")
UTILITY_CALLERS = 50  # reached only from gameplay but called this often = helper (string/alloc/container) -> shared
MAX_STRINGS_FOR_S = 4
# assert/log strings hold the studio's source paths: "...heist_2_win_upload\\code\\<area>\\x.cpp" = game,
# "...\\framework\\code\\..." = engine. Strongest per-function signal (bucket + name); map in docs/exe/sources.tsv.
SRC_PATH = re.compile(r"heist_2_win_upload\\\\(.+\.(?:cpp|h|hpp|inl))$", re.I)  # functions referencing more strings get no s_ name (would mislabel big functions)
# gameplay areas by name keyword (for --area)
AREAS = [
    ("Tactics", r"Tactics|Turn|Attack|Cover|Weapon|Ability|Modifier|Spawn|Reinforce|Enemy|Action$|AI"),
    ("WorldMap", r"WorldMap|Region|Outset|Encounter|Ship"),
    ("Bar/Dialog", r"Conversation|Bark|Dialog|Sequence|Actor|Persona|Roaming|Bar"),
    ("Inventory/Crew", r"Inventory|Item|Hat|Job|Perk|Crew|Loot|Utility|Upgrade"),
    ("Mission/Story", r"Mission|Quest|Objective|Counter|Achievement|Faction|Story|Campaign"),
    ("UI", r"Panel|Menu|Button|Widget|Screen|Hud|UI|Tooltip|Notification|Indicator"),
    ("Save/Net", r"Save|Load|Profile|Steam|Net|Lobby"),
]


def bucket(cls):
    if ENGINE.match(cls) or LEAD_LAMBDA.search(cls):
        return "engine"
    if cls.startswith("imf::"):
        return "gameplay"
    return "unknown"


def area(cls):
    for name, rx in AREAS:
        if re.search(rx, cls):
            return name
    return "other"


def sanitize(text, limit):
    return re.sub(r"_+", "_", re.sub(r"[^A-Za-z0-9]", "_", text)).strip("_")[:limit].rstrip("_")


def reach(seeds, edges, stop, funcs):
    """Functions reachable from seeds via calls.tsv, not entering `stop` (methods of the other side's classes)."""
    seen, stack = set(), [x for x in seeds if x in funcs]
    while stack:
        x = stack.pop()
        if x in seen:
            continue
        seen.add(x)
        stack.extend(y for y in edges.get(x, ()) if y not in seen and y not in stop and y in funcs)
    return seen


def neighbour_sources(funcs, source):
    """Source file for functions lying between two functions that name the same file (the linker keeps one .obj's
    code contiguous). Returns rva -> path for non-anchors; shown as '~path' in buckets.tsv."""
    order = sorted(funcs, key=lambda r: int(r, 16))
    out, prev = {}, None
    pending = []
    for rva in order:
        if rva in source:
            if prev is not None and source[prev] == source[rva]:
                out.update((x, source[rva]) for x in pending)
            prev, pending = rva, []
        else:
            pending.append(rva)
    return out


def load():
    funcs = {}  # rva -> (name, size, callers)
    with open(EXPORT / "functions.tsv", encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            if not FUNCLET.match(r["name"]) and r["thunk"] != "1":
                funcs[r["rva"]] = (r["name"], int(r["size"] or 0), int(r["callers"] or 0))
    methods, vts, slots = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(list)
    with open(EXPORT / "vtables.tsv", encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            vts[r["class"]].add(r["vtable_rva"])
            methods[r["class"]].add(r["func_rva"])
            slots[r["func_rva"]].append((r["class"], int(r["slot"]), r["vtable_rva"]))
    edges = collections.defaultdict(list)
    with open(EXPORT / "calls.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            a, b = line.rstrip("\n").split("\t")[:2]
            if b.startswith("0x"):
                edges[a].append(b)
    strings, source = collections.defaultdict(list), {}
    with open(EXPORT / "strings.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            _, refs, text = line.rstrip("\n").split("\t", 2)
            text = text.strip('"')
            m = SRC_PATH.search(text)
            for fn in refs.split(","):
                if m:
                    source[fn] = m.group(1).replace("\\\\", "/").lower()
                else:
                    strings[fn].append(text)
    with open(SYMBOLS, encoding="utf-8") as f:
        known = {r["rva"] for r in csv.DictReader(f, delimiter="\t")}
    return funcs, methods, vts, slots, edges, strings, source, known


def autonames(funcs, slots, strings, source, guess, known):
    """vt_<Class>_<slot> for vtable methods (class with the smallest vtable = most-base owner), else src_<file stem>
    for functions naming their source file, else in_<file stem> for neighbour_sources guesses, else s_<longest string>."""
    vt_size = collections.Counter(vt for ss in slots.values() for _, _, vt in ss)
    out = {}
    for rva, (name, _, _) in funcs.items():
        if rva in known or not AUTO_OK.match(name):
            continue
        if rva in slots:
            cls, slot, _ = min(slots[rva], key=lambda s: (vt_size[s[2]], s[0]))
            out[rva] = f"vt_{sanitize(cls, 60)}_{slot}"
        elif rva in source:
            out[rva] = f"src_{sanitize(source[rva].rsplit('/', 1)[-1].split('.')[0], 40)}_{rva[2:]}"
        elif rva in guess:
            out[rva] = f"in_{sanitize(guess[rva].rsplit('/', 1)[-1].split('.')[0], 40)}_{rva[2:]}"
        elif 0 < len(strings.get(rva, ())) <= MAX_STRINGS_FOR_S:
            text = sanitize(max(strings[rva], key=len), 40)
            if len(text) >= 3:
                out[rva] = f"s_{text}_{rva[2:]}"
    return out


def main():
    funcs, methods, vts, slots, edges, strings, source, known = load()
    rows = []
    for cls in sorted(methods):
        ms = [m for m in methods[cls] if m in funcs]
        size = sum(funcs[m][1] for m in ms)
        b = bucket(cls)
        rows.append((cls, b, area(cls) if b == "gameplay" else "-", len(vts[cls]), len(ms), sum(m in known for m in ms), size))
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(["class", "bucket", "area", "vtables", "methods", "named", "bytes"])
        w.writerows(rows)
    tot = collections.defaultdict(lambda: [0, 0, 0, 0])
    for cls, b, a, nv, nm, nn, sz in rows:
        key = b if "--area" not in sys.argv or b != "gameplay" else f"gameplay/{a}"
        t = tot[key]; t[0] += 1; t[1] += nm; t[2] += nn; t[3] += sz
    print(f"{'class bucket':24}{'classes':>8}{'methods':>9}{'named':>7}{'KB':>7}")
    for k, t in sorted(tot.items()):
        print(f"{k:24}{t[0]:>8}{t[1]:>9}{t[2]:>7}{t[3] // 1024:>7}")
    if "--unknown" in sys.argv:
        print("\n".join(r[0] for r in rows if r[1] == "unknown"))

    # per-function bucket: own class first, else which side (gameplay classes + Lua bindings / engine classes) reaches it
    cls_bucket = {r[0]: r[1] for r in rows}
    side = {b: {m for c, ms in methods.items() if cls_bucket[c] == b for m in ms} for b in ("gameplay", "engine")}
    lua = set()
    with open(Path(__file__).with_name("lua_bindings.tsv"), encoding="utf-8") as f:
        for line in f:
            lua.update(c for c in line.rstrip("\n").split("\t")[1:3] if c.startswith("0x"))
    g = reach(side["gameplay"] | lua, edges, side["engine"], funcs)
    e = reach(side["engine"], edges, side["gameplay"] | lua, funcs)
    fb = {}
    for rva in funcs:
        own = {cls_bucket[c] for c, _, _ in slots.get(rva, ())}
        if rva in source:
            fb[rva] = "engine" if source[rva].startswith("framework/") else "gameplay"
        elif own:
            fb[rva] = "gameplay" if "gameplay" in own else min(own)
        elif rva in lua:
            fb[rva] = "gameplay"
        else:
            fb[rva] = {(True, False): "gameplay", (False, True): "engine", (True, True): "shared"}.get((rva in g, rva in e), "unknown")
            if fb[rva] == "gameplay" and funcs[rva][2] >= UTILITY_CALLERS:
                fb[rva] = "shared"
    guess = neighbour_sources(funcs, source)
    for rva, path in guess.items():
        if fb[rva] == "unknown":
            fb[rva] = "engine" if path.startswith("framework/") else "gameplay"
    auto = autonames(funcs, slots, strings, source, guess, known)
    files = collections.defaultdict(list)
    for rva, path in source.items():
        if rva in funcs:
            files[path].append(rva)
    with open(OUT.with_name("sources.tsv"), "w", encoding="utf-8", newline="") as f:
        f.write("source\tbucket\tfunctions\n")
        f.writelines(f"{p}\t{fb[rs[0]]}\t{','.join(sorted(rs, key=lambda r: int(r, 16)))}\n" for p, rs in sorted(files.items()))
    with open(EXPORT / "buckets.tsv", "w", encoding="utf-8", newline="") as f:
        f.write("rva\tbucket\tname\tsize\tcallers\tsource\n")
        f.writelines(f"{r}\t{fb[r]}\t{funcs[r][0]}\t{funcs[r][1]}\t{funcs[r][2]}\t{source.get(r) or ('~' + guess[r] if r in guess else '')}\n" for r in funcs)
    with open(EXPORT / "autonames.tsv", "w", encoding="utf-8", newline="") as f:
        f.write("rva\tname\n")
        f.writelines(f"{r}\t{n}\n" for r, n in sorted(auto.items(), key=lambda kv: int(kv[0], 16)))

    print(f"\n{'function bucket':16}{'funcs':>7}{'named':>7}{'%':>6}{'libID':>7}{'auto':>7}{'bare':>7}{'KB':>7}")
    for b in ("gameplay", "shared", "engine", "unknown"):
        rs = [r for r in funcs if fb[r] == b]
        named = sum(r in known for r in rs)
        lib = sum(r not in known and not AUTO_OK.match(funcs[r][0]) for r in rs)
        au = sum(r in auto for r in rs)
        print(f"{b:16}{len(rs):>7}{named:>7}{100 * named / max(len(rs), 1):>6.1f}{lib:>7}{au:>7}{len(rs) - named - lib - au:>7}"
              f"{sum(funcs[r][1] for r in rs) // 1024:>7}")
    print(f"real functions {len(funcs)} (funclets/thunks excluded); auto-names written {len(auto)}")
    if "--todo" in sys.argv:
        n = int(sys.argv[sys.argv.index("--todo") + 1])
        todo = sorted((r for r in funcs if fb[r] == "gameplay" and r not in known and AUTO_OK.match(funcs[r][0])), key=lambda r: -funcs[r][2])
        for r in todo[:n]:
            print(f"{r}\t{auto.get(r, funcs[r][0])}\tcallers {funcs[r][2]}\tsize {funcs[r][1]}")


if __name__ == "__main__":
    main()
