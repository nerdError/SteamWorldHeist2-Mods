"""Writes INDEX.md into every source folder: each file's one-line summary and its symbols with line numbers,
so an assistant can jump straight to `file:line` (Read with offset) instead of reading whole files.
Run: python tools/gen_code_index.py   (build.cmd runs it too; output is deterministic, commit it with the code)."""
import html
import os
import re
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTS = {".cs", ".c", ".lua", ".py", ".ps1", ".cmd", ".sh"}
SKIP_DIRS = {"docs", ".github"}
MAX_SUMMARY = 150

CS_TYPE = re.compile(r"^\s*(?:public|internal|private|protected|static|sealed|abstract|partial|readonly|\s)*"
                     r"(record struct|record class|class|struct|enum|interface|record)\s+(\w+)")
CS_MEMBER = re.compile(r"^\s{4,8}(?:\[[^\]]*\]\s*)?(?:(?:public|internal|private|protected|static|override|virtual|"
                       r"async|sealed|abstract|extern|unsafe|new)\s+)+[\w<>\[\],.? ]+?\s+(\w+)\s*(?:<[^>]*>)?\(")
C_FUNC = re.compile(r"^(?:static\s+|__declspec\([^)]*\)\s+|extern\s+)*[A-Za-z_][\w \*]*?\b(\w+)\s*\([^;]*$")
LUA_FUNC = re.compile(r"^\s*(?:local\s+)?function\s+([\w.:]+)\s*\(|^\s*(?:local\s+)?([\w.]+)\s*=\s*function\s*\(")
PY_DEF = re.compile(r"^(class|def)\s+(\w+)")
PS_FUNC = re.compile(r"^\s*function\s+([\w-]+)", re.I)
CMD_LABEL = re.compile(r"^:(\w+)")
SH_FUNC = re.compile(r"^(\w+)\s*\(\)\s*\{")


def clean(text, xml=False):
    if xml:  # C# /// doc comments
        text = re.sub(r"<(?:see|paramref|typeparamref) (?:cref|name)=\"([^\"]+)\"\s*/>", r"\1", text)
        text = html.unescape(re.sub(r"</?(?:summary|c|para|code|remarks|see|b|i)\b[^>]*>", "", text))
    text = re.sub(r"\s+", " ", text).strip()
    return text if len(text) <= MAX_SUMMARY else text[:MAX_SUMMARY - 1].rstrip() + "…"


def file_summary(lines, ext):
    """First sentence of the file's leading comment (or of the first type's /// summary)."""
    buf = []
    block = False
    for i, line in enumerate(lines[:80]):
        s = line.strip()
        if ext == ".cs":
            if s.startswith("///"):
                buf.append(s[3:])
                if "</summary>" in s:
                    break
            elif buf:
                break
        elif ext in (".c",):
            if i == 0 and not s.startswith("/*"):
                return ""
            buf.append(s.lstrip("/* ").rstrip("*/ "))
            if s.endswith("*/") or len(buf) > 3:
                break
        elif ext == ".lua":
            if s.startswith("--"):
                buf.append(s.lstrip("- "))
                if len(buf) > 2:
                    break
            elif buf or s:
                break
        elif ext == ".py":
            if s.startswith(('"""', "'''")) or buf:
                buf.append(s.strip("\"' "))
                if (len(buf) > 1 and s.endswith(('"""', "'''"))) or (len(s) > 6 and s.endswith(('"""', "'''"))) or len(buf) > 3:
                    break
            elif s.startswith("#"):
                buf.append(s.lstrip("# "))
                break
            elif s and not s.startswith(("import", "from")):
                break
        elif ext == ".ps1":
            if s.startswith("<#"):
                block = True
            if block:
                if s.startswith("#>"):
                    break
                t = s.lstrip("<#").strip()
                if t and not t.startswith("."):
                    buf.append(t)
                if len(buf) > 2:
                    break
            elif s.startswith("#"):
                buf.append(s.lstrip("# "))
                break
        elif ext == ".cmd":
            if s.lower().startswith("rem "):
                buf.append(s[4:])
                break
        elif ext == ".sh":
            if s.startswith("#") and not s.startswith("#!"):
                buf.append(s.lstrip("# "))
                break
    text = clean(" ".join(buf), ext == ".cs")
    m = re.match(r"(.+?[.!?])(\s|$)", text)
    return m.group(1) if m and len(m.group(1)) > 25 else text


def symbols(lines, ext):
    out = []
    if ext == ".cs":
        for n, line in enumerate(lines, 1):
            m = CS_TYPE.match(line)
            if m and not line.strip().startswith("//"):
                out.append((n, f"{m.group(1)} {m.group(2)}"))
                continue
            m = CS_MEMBER.match(line)
            if m and "=" not in line.split("(")[0] and m.group(1) not in ("if", "while", "for", "switch", "return"):
                out.append((n, m.group(1) + "()"))
    elif ext == ".c":
        for n, line in enumerate(lines, 1):
            if not line or line[0] in " \t#/*}{" or line.startswith(("typedef", "return", "else")):
                continue
            m = C_FUNC.match(line)
            if not m or m.group(1) in ("if", "while", "for", "switch", "sizeof"):
                continue
            nxt = lines[n] if n < len(lines) else ""
            if line.rstrip().endswith("{") or nxt.startswith("{") or (line.rstrip().endswith(",") and "(" in line):
                out.append((n, m.group(1) + "()"))
    elif ext == ".lua":
        for n, line in enumerate(lines, 1):
            m = LUA_FUNC.match(line)
            if m:
                out.append((n, (m.group(1) or m.group(2)) + "()"))
    elif ext == ".py":
        for n, line in enumerate(lines, 1):
            m = PY_DEF.match(line)
            if m:
                out.append((n, m.group(2) + ("" if m.group(1) == "class" else "()")))
    elif ext == ".ps1":
        for n, line in enumerate(lines, 1):
            m = PS_FUNC.match(line)
            if m:
                out.append((n, m.group(1)))
    elif ext == ".cmd":
        for n, line in enumerate(lines, 1):
            m = CMD_LABEL.match(line)
            if m and m.group(1).lower() != "eof":
                out.append((n, ":" + m.group(1)))
    elif ext == ".sh":
        for n, line in enumerate(lines, 1):
            m = SH_FUNC.match(line)
            if m:
                out.append((n, m.group(1) + "()"))
    return out


def tracked_files():
    res = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True, check=True)
    return sorted(res.stdout.split("\n"))


def main():
    folders = {}
    for rel in tracked_files():
        if not rel or rel.split("/")[0] in SKIP_DIRS:
            continue
        ext = os.path.splitext(rel)[1].lower()
        folder, name = os.path.split(rel)
        if ext in EXTS or name == "mod.json" or name.endswith(".csproj"):
            folders.setdefault(folder, []).append(rel)

    written = []
    for folder in sorted(folders):
        if not folder:
            continue  # root files are covered by CLAUDE.md
        out = [f"# {folder}/ — code index (generated by tools/gen_code_index.py, do not edit)", "",
               "Format: `file` (lines) — summary; then `line symbol` pairs. Read a symbol with Read offset=line.", ""]
        for rel in folders[folder]:
            path = os.path.join(ROOT, rel)
            with open(path, encoding="utf-8", errors="replace") as f:
                lines = f.read().split("\n")
            ext = os.path.splitext(rel)[1].lower()
            name = os.path.basename(rel)
            summary = file_summary(lines, ext) if ext in EXTS else ""
            out.append(f"- `{name}` ({len(lines)})" + (f" — {summary}" if summary else ""))
            syms = symbols(lines, ext) if ext in EXTS else []
            if syms:
                out.append("  " + " · ".join(f"{n} {s}" for n, s in syms))
        out.append("")
        target = os.path.join(ROOT, folder, "INDEX.md")
        with open(target, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(out))
        written.append(folder)
    print(f"INDEX.md written in {len(written)} folders")


if __name__ == "__main__":
    main()
