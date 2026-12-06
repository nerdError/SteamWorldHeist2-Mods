#!/bin/bash
# Coop regression suite on the test stand (docs/plans/coop_stabilize.md S1): named scenarios = nettest_stand.sh args,
# each judged by the run's summary lines (exit code, "N DIFF lines", "N errors", checkpoint compare) plus ERROR/DIFF
# lines in the stand histories. Prints a PASS/FAIL/SKIP table. Usage: bash tools/coop_regress.sh [name...]
# Scenario format: name|args after the slot|needs-file (SKIP while the file is missing).
cd "$(dirname "$0")/.." || exit 2
DATA="$APPDATA/Thunderful/SteamWorld Heist II"
SCENARIOS=(
"battle_win|--guest-plays --win 20|"
"map_follow_quit|--guest-plays --win 20 --map-quit --sail --after 90|"
"map_dive|--guest-plays --win 20 --map-quit --sail --dive --after 90|$DATA/nettest_starts/map_dive_endgame.dat"
"late_join|--guest-plays --win 20 --late|"
"guest_rejoin|--guest-plays --win 40 --rejoin 15|"
"guest_drop|--guest-plays --win 40 --drop 15|"
"menu_join|--guest-plays --win 20 --menu-join|"
)
sel=("$@"); pass=0; fail=0; skip=0; rows=()
for sc in "${SCENARIOS[@]}"; do
  IFS='|' read -r name args need <<<"$sc"
  if [ ${#sel[@]} -gt 0 ] && [[ ! " ${sel[*]} " =~ " $name " ]]; then continue; fi
  if [ -n "$need" ] && [ ! -f "$need" ]; then rows+=("SKIP  $name (missing ${need##*/})"); skip=$((skip+1)); continue; fi
  out=$(eval bash tools/nettest_stand.sh 6 $args 2>&1); rc=$?
  why=""
  [ $rc -ne 0 ] && why="exit $rc; "
  echo "$out" | grep -E "[1-9][0-9]* DIFF lines|[1-9][0-9]* errors" >/dev/null && why+="DIFF/errors in summary; "
  echo "$out" | grep -q "Run over" || why+="no result line; "
  cps=$(echo "$out" | grep -o "[0-9]* checkpoints identical" | head -1)
  mkdir -p /tmp/regress; echo "$out" > "/tmp/regress/$name.out"
  if [ -z "$why" ]; then rows+=("PASS  $name (${cps:-no compare})"); pass=$((pass+1)); else rows+=("FAIL  $name: $why(see /tmp/regress/$name.out)"); fail=$((fail+1)); fi
done
printf '%s\n' "${rows[@]}"; echo "pass=$pass fail=$fail skip=$skip"; [ $fail -eq 0 ]
