#!/usr/bin/env python3
"""Coop log triage: merged host+guest timeline, F9 marks with +-N s context, heartbeat gaps, counts of
ERROR/DIFF/refused/faulted. Raw logs never go to the chat: read this.
No files = auto: the host's swh2_coop_history.log (last session, --session 2 = the one before) + the guest's log as it
came to the host (swh2_net_guest.log or its coop_logs/ copy), guest clock shifted to the host's automatically.
--zip GUEST.zip (or 'latest' = newest in coop_logs/from_guest) adds the guest's full history log (cam/anim lines).
Explicit files: coop_triage.py HISTORY... [--shift file=seconds]. Filters: --since/--until 'YYYY-MM-DD HH:MM', --timeline (all lines in range), --all."""
import argparse, io, os, re, sys, zipfile
from datetime import datetime, timedelta

LINE = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+) (\w+)\s+(.*)$")
STREAM = re.compile(r"^\[host (\d\d:\d\d:\d\d)\] (\d\d:\d\d:\d\d(?:\.\d+)?) (.*)$")
SESSION = re.compile(r"# SWH2 netplay record, ")
NOISE = re.compile(r"^# (cam |hb:|conv state|notify |anim |actor |motion |jerk )")
COUNTS = ("ERROR", "DIFF", "refused", "faulted")
GAME = os.path.join(os.environ.get("APPDATA", ""), "Thunderful", "SteamWorld Heist II")


def parse_history(lines, shift=0.0, role=None):
    out = []
    for raw in lines:
        m = LINE.match(raw.rstrip("\n"))
        if m:
            out.append((datetime.strptime(m[1], "%Y-%m-%d %H:%M:%S.%f") + timedelta(seconds=shift), role or m[2], m[3]))
    return out


def host_session(back):
    """Lines of the back-th last host session (record header .. next header) and its start time."""
    lines = open(os.path.join(GAME, "swh2_coop_history.log"), encoding="utf-8", errors="replace").readlines()
    starts = [i for i, l in enumerate(lines) if SESSION.search(l)]
    if len(starts) < back:
        sys.exit(f"only {len(starts)} host sessions in swh2_coop_history.log")
    a = starts[-back]
    b = starts[-back + 1] if back > 1 else len(lines)
    rows = parse_history(lines[a:b])
    return rows, rows[0][0]


def guest_stream_path(start):
    """swh2_net_guest.log whose header says 'host game started <start>' (the live one or its coop_logs/ copy)."""
    tag = f"host game started {start:%Y-%m-%d %H:%M:%S}"
    cands = [os.path.join(GAME, "swh2_net_guest.log")]
    kept = os.path.join(GAME, "coop_logs")
    if os.path.isdir(kept):
        cands += [os.path.join(kept, f) for f in os.listdir(kept) if f.startswith("swh2_net_guest")]
    for p in cands:
        try:
            with open(p, encoding="utf-8", errors="replace") as f:
                if tag in f.readline():
                    return p
        except OSError:
            pass
    return None


def parse_stream(path, start):
    """Guest lines in host time + the guest clock offset (host - guest, seconds; min over lines = least latency)."""
    pairs = []
    for raw in open(path, encoding="utf-8", errors="replace"):
        m = STREAM.match(raw.rstrip("\n"))
        if m:
            pairs.append((m[1], m[2], m[3]))
    if not pairs:
        return [], None
    def tod(s):
        t = datetime.strptime(s.split(".")[0], "%H:%M:%S")
        return t.hour * 3600 + t.minute * 60 + t.second + (float("0." + s.split(".")[1]) if "." in s else 0)
    deltas = [((tod(h) - tod(g) + 43200) % 86400) - 43200 for h, g, _ in pairs]
    offset = min(deltas)  # receipt is never before sending; both stamps whole seconds -> +-1 s
    base = start.replace(hour=0, minute=0, second=0, microsecond=0)
    rows, prev = [], start - timedelta(hours=1)
    for (h, g, text) in pairs:
        t = base + timedelta(seconds=tod(g) + offset)
        while t < prev - timedelta(hours=12):
            t += timedelta(days=1)
        rows.append((t, "guest", text))
        prev = t
    return rows, offset


def zip_history(path, offset):
    if path == "latest":
        d = os.path.join(GAME, "coop_logs", "from_guest")
        zips = sorted((os.path.join(d, f) for f in os.listdir(d) if f.endswith(".zip")), key=os.path.getmtime)
        if not zips:
            sys.exit("no zips in coop_logs/from_guest")
        path = zips[-1]
    with zipfile.ZipFile(path) as z:
        text = z.read("swh2_coop_history.log").decode("utf-8", "replace")
    return parse_history(io.StringIO(text), offset or 0, "guest"), path


def report(rows, window, show_all, timeline):
    rows.sort(key=lambda r: r[0])
    if not rows:
        sys.exit("no lines")
    print(f"{rows[0][0]:%F %T} .. {rows[-1][0]:%F %T}, {len(rows)} lines")
    print("counts:", ", ".join(f"{w}={sum(w in r[2] for r in rows)}" for w in COUNTS))
    for role in sorted({r[1] for r in rows}):
        hb = [r for r in rows if r[1] == role and r[2].startswith("# hb:")]
        if not hb:
            continue
        gaps = [(a[0], b[0]) for a, b in zip(hb, hb[1:]) if (b[0] - a[0]).total_seconds() > 12]
        print(f"{role}: {len(hb)} heartbeats, last {hb[-1][0]:%T} {hb[-1][2][:200]}")
        for a, b in gaps[:10]:
            print(f"  {role} silent {a:%T} .. {b:%T} ({(b - a).total_seconds():.0f} s: freeze or loading)")
    if timeline:
        print("\n== timeline")
        for r in rows:
            if show_all or not NOISE.match(r[2]):
                print(f"  {r[0]:%T.%f}"[:-3], r[1], r[2][:200])
    marks = [r for r in rows if r[2].startswith("# MARK")]
    print(f"marks: {len(marks)}")
    w = timedelta(seconds=window)
    for mk in marks:
        print(f"\n== {mk[0]:%T} {mk[1]} {mk[2][:230]}")
        for r in rows:
            if abs(r[0] - mk[0]) <= w and r is not mk and (show_all or not NOISE.match(r[2])):
                print(f"  {r[0]:%T.%f}"[:-3], r[1], r[2][:200])
    bad = [r for r in rows if any(x in r[2] for x in COUNTS)]
    print(f"\n== first {min(len(bad), 25)} of {len(bad)} ERROR/DIFF/refused/faulted lines")
    for r in bad[:25]:
        print(f"  {r[0]:%T}", r[1], r[2][:200])


def main():
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="*")
    ap.add_argument("--shift", action="append", default=[], help="path=seconds added to that file's clock")
    ap.add_argument("--session", type=int, default=1, help="auto mode: 1 = last host session, 2 = the one before")
    ap.add_argument("--zip", help="guest's Collect-logs zip, or 'latest'")
    ap.add_argument("--window", type=float, default=10)
    ap.add_argument("--since")
    ap.add_argument("--until")
    ap.add_argument("--all", action="store_true", help="keep cam/anim/actor noise in mark context")
    ap.add_argument("--timeline", action="store_true", help="print every line in range (use with --since/--until)")
    a = ap.parse_args()
    if a.files:
        shifts = {k: float(v) for k, v in (s.rsplit("=", 1) for s in a.shift)}
        rows = []
        for f in a.files:
            rows += parse_history(open(f, encoding="utf-8", errors="replace"), shifts.get(f, 0))
    else:
        rows, start = host_session(a.session)
        print(f"host session {start:%F %T}")
        stream = guest_stream_path(start)
        offset = None
        if stream:
            grows, offset = parse_stream(stream, start)
            print(f"guest stream {os.path.basename(stream)}: {len(grows)} lines, guest clock {offset:+.0f} s to host"
                  if grows else f"guest stream {os.path.basename(stream)}: empty")
        else:
            grows = []
            print("no guest stream for this session (guest never joined?)")
        if a.zip:
            zrows, zpath = zip_history(a.zip, offset)
            lo, hi = rows[0][0], rows[-1][0] + timedelta(minutes=5)
            zrows = [r for r in zrows if lo <= r[0] <= hi]
            print(f"guest zip {os.path.basename(zpath)}: {len(zrows)} lines in this session"
                  + ("" if offset is not None else " (no offset: guest stream missing, clocks unshifted)"))
            grows = zrows or grows
        rows += grows
    if a.since:
        t = datetime.fromisoformat(a.since); rows = [r for r in rows if r[0] >= t]
    if a.until:
        t = datetime.fromisoformat(a.until); rows = [r for r in rows if r[0] <= t]
    report(rows, a.window, a.all, a.timeline)


main()
