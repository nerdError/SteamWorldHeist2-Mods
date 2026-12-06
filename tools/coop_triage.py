#!/usr/bin/env python3
"""Coop log triage: merged timeline of swh2_coop_history.log files (host + optional guest copies), marks (F9) with
+-10 s context, counts of ERROR/DIFF/refused/faulted. Usage: coop_triage.py HISTORY... [--shift file=seconds]
[--window 10] [--noise REGEX] [--since 'YYYY-MM-DD HH:MM'] [--until ...]. Raw logs never go to the chat: read this."""
import argparse, re, sys
from datetime import datetime, timedelta

LINE = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+) (\w+)\s+(.*)$")
NOISE = re.compile(r"^# (cam |hb:|conv state|notify )")
COUNTS = ("ERROR", "DIFF", "refused", "faulted")

def load(path, shift):
    out = []
    for raw in open(path, encoding="utf-8", errors="replace"):
        m = LINE.match(raw.rstrip("\n"))
        if m:
            out.append((datetime.strptime(m[1], "%Y-%m-%d %H:%M:%S.%f") + timedelta(seconds=shift), m[2], m[3]))
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--shift", action="append", default=[], help="path=seconds added to that file's clock")
    ap.add_argument("--window", type=float, default=10)
    ap.add_argument("--since")
    ap.add_argument("--until")
    a = ap.parse_args()
    shifts = {k: float(v) for k, v in (s.rsplit("=", 1) for s in a.shift)}
    rows = []
    for f in a.files:
        rows += load(f, shifts.get(f, 0))
    rows.sort(key=lambda r: r[0])
    if a.since:
        t = datetime.fromisoformat(a.since); rows = [r for r in rows if r[0] >= t]
    if a.until:
        t = datetime.fromisoformat(a.until); rows = [r for r in rows if r[0] <= t]
    if not rows:
        sys.exit("no lines")
    print(f"{rows[0][0]:%F %T} .. {rows[-1][0]:%F %T}, {len(rows)} lines")
    print("counts:", ", ".join(f"{w}={sum(w in r[2] for r in rows)}" for w in COUNTS))
    last = {}
    for r in rows:
        if r[2].startswith("# hb:"):
            last[r[1]] = r
    for role, r in last.items():
        print(f"last heartbeat {role}: {r[0]:%T} {r[2][:230]}")
    marks = [r for r in rows if r[2].startswith("# MARK")]
    print(f"marks: {len(marks)}")
    w = timedelta(seconds=a.window)
    for mk in marks:
        print(f"\n== {mk[0]:%T} {mk[1]} {mk[2][:230]}")
        for r in rows:
            if abs(r[0] - mk[0]) <= w and r is not mk and not NOISE.match(r[2]):
                print(f"  {r[0]:%T.%f}"[:-3], r[1], r[2][:200])
    bad = [r for r in rows if any(w in r[2] for w in COUNTS)]
    print(f"\n== first {min(len(bad), 25)} of {len(bad)} ERROR/DIFF/refused/faulted lines")
    for r in bad[:25]:
        print(f"  {r[0]:%T}", r[1], r[2][:200])

main()
