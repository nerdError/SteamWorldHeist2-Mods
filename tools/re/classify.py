"""Bucket every RTTI class of the exe as engine|gameplay|unknown and print coverage (named methods per bucket).
Offline: reads C:\\Users\\user\\GhidraProjects\\export (vtables.tsv, functions.tsv). Writes docs/exe/classes.tsv.
Usage: python tools/re/classify.py [--unknown] [--area]   (--unknown lists unbucketed classes, --area per-area table)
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
DEFAULT_NAME = re.compile(r"^(FUN_|sub_|thunk_|LAB_|DAT_)")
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


def reach(funcs, methods, bucket_of):
    """Functions reachable via calls.tsv from gameplay-class methods + Lua_* bindings, stopping at engine-class methods."""
    engine_fn = {m for c, ms in methods.items() if bucket_of[c] == "engine" for m in ms}
    seeds = {m for c, ms in methods.items() if bucket_of[c] == "gameplay" for m in ms}
    with open(Path(__file__).with_name("lua_bindings.tsv"), encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            for cell in parts[1:3]:
                if cell.startswith("0x"):
                    seeds.add(cell)
    edges = collections.defaultdict(list)
    with open(EXPORT / "calls.tsv", encoding="utf-8") as f:
        next(f)
        for line in f:
            a, b = line.rstrip("\n").split("\t")[:2]
            if b.startswith("0x"):
                edges[a].append(b)
    seen, stack = set(), [x for x in seeds if x in funcs]
    while stack:
        x = stack.pop()
        if x in seen:
            continue
        seen.add(x)
        stack.extend(y for y in edges.get(x, ()) if y not in seen and y not in engine_fn and y in funcs)
    named = sum(1 for x in seen if not DEFAULT_NAME.match(funcs[x][0]))
    kb = sum(funcs[x][1] for x in seen) // 1024
    print(f"reachable gameplay functions: {len(seen)} of {len(funcs)}, named {named}, {kb} KB")


def main():
    funcs = {}
    with open(EXPORT / "functions.tsv", encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            funcs[r["rva"]] = (r["name"], int(r["size"] or 0))
    methods = collections.defaultdict(set)
    vts = collections.defaultdict(set)
    with open(EXPORT / "vtables.tsv", encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            vts[r["class"]].add(r["vtable_rva"])
            methods[r["class"]].add(r["func_rva"])
    rows = []
    for cls in sorted(methods):
        ms = [m for m in methods[cls] if m in funcs]
        named = sum(1 for m in ms if not DEFAULT_NAME.match(funcs[m][0]))
        size = sum(funcs[m][1] for m in ms)
        rows.append((cls, bucket(cls), area(cls) if bucket(cls) == "gameplay" else "-", len(vts[cls]), len(ms), named, size))
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(["class", "bucket", "area", "vtables", "methods", "named", "bytes"])
        w.writerows(rows)
    tot = collections.defaultdict(lambda: [0, 0, 0, 0])
    for cls, b, a, nv, nm, nn, sz in rows:
        key = b if "--area" not in sys.argv or b != "gameplay" else f"gameplay/{a}"
        t = tot[key]; t[0] += 1; t[1] += nm; t[2] += nn; t[3] += sz
    print(f"{'bucket':24}{'classes':>8}{'methods':>9}{'named':>7}{'KB':>7}")
    for k, t in sorted(tot.items()):
        print(f"{k:24}{t[0]:>8}{t[1]:>9}{t[2]:>7}{t[3] // 1024:>7}")
    if "--unknown" in sys.argv:
        for r in rows:
            if r[1] == "unknown":
                print(r[0])
    if "--reach" in sys.argv:
        reach(funcs, methods, {r[0]: r[1] for r in rows})
    print(f"functions total {len(funcs)}; in vtables {len(set().union(*methods.values()))}")


if __name__ == "__main__":
    main()
