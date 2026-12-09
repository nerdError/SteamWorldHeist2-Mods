# Exe knowledge base (Steam `SteamWorld Heist 2.exe`)

Goal: never re-derive a fact. Every address we understand gets a name here; Ghidra shows those names in the pseudo-C.

## Files (all RVAs, image base 0x140000000, Steam build; GOG via `SWH2.Core/Maps/gog.map`)
| File | What |
|---|---|
| `symbols.tsv` | source of truth for names: `rva kind name note source`. kind: func, code (inside a func: patch/hook site), global, vtable, string, lua |
| `fields.tsv` | struct field offsets: `struct offset type name note source` |
| `../EXE_NOTES.md` | how subsystems work (prose); refer to symbols by name |

## Ghidra setup (this PC)
- Ghidra 12.1.2 `C:\Program Files\ghidra`, JDK 25, `pip install pyghidra`.
- Project `C:\Users\user\GhidraProjects\SWH2` (not in git), program `/swh2_steam.exe` = copy of the original exe
  (`<game>\SWH2ModLoader\Backup\`). Rebuild from scratch: `C:\Users\user\GhidraProjects\analyze.cmd` (copy exe to
  `GhidraProjects\exe\swh2_steam.exe` first; batch breaks on `(x86)` paths), then `gh.py apply`, `gh.py export`.
- Headless only; the user's Ghidra GUI may open the same project when no script runs (project lock).

## Export (87k functions, 73 MB; grep these, never read whole) — `C:\Users\user\GhidraProjects\export\`
- `decomp/rXXXX.c` — pseudo-C of every function, file = RVA >> 16 (0x1adae0 -> `r001a.c`). Function header line:
  `//// 0x<rva> <name>`. Find: `grep -n "^//// 0x1adae0 " decomp/r001a.c`, then Read that range.
- `functions.tsv` (rva name size callers callees thunk signature), `calls.tsv` (caller callee),
  `strings.tsv` (rva, functions referencing, text), `vtables.tsv` (vtable, RTTI class, slot, func).
- Stale after renames: re-run `gh.py export` (long, run in background) when many names changed; single functions:
  `gh.py decomp`.

## Commands (`python tools/re/gh.py ...`, ~20 s JVM start each)
- `decomp <0xrva|name>...` — live pseudo-C with current names.
- `xrefs <0xrva|name>...` — references to an address, with containing functions.
- `name <0xrva> <Name> [--kind func] [--note ...] [--source file:line]` — record a finding: writes `symbols.tsv`
  and the Ghidra DB.
- `apply` — push all of `symbols.tsv` into the DB (after a fresh analysis or manual tsv edits).
- `export [--no-decomp]` — regenerate the export.

## Dynamic tracing (Frida) — `tools/re/trace.py`
`python tools/re/trace.py [--spawn] --secs 60 --max-hits 50 --out f.jsonl <0xrva|symbol>[:nargs[d]] ...` — per hit: args,
ret, backtrace (RVAs + symbol names). `--spawn` starts the exe from the game dir (works, no Steam needed); else attaches
to the running game. Hard timeout; with --spawn kills the game after. Gotcha: backtrace is shallow (FUZZY, 1-3 frames).
Close the game first for --spawn (mutex/instances); Coop dll hooks unaffected.

## Rules
- Found what a function/global does -> `gh.py name` right away (name + one-line note + source). Unknown-but-used
  addresses get `sub_<rva>` rows with a note so they are not re-dug.
- Struct layout learned -> row in `fields.tsv`.
- Old tools (`pe.py`, `xref.py`, `show.py`) stay for byte-level work (patch bytes, raw scans); use Ghidra for meaning.
