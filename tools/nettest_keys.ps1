# Real Windows input (PostMessage) into a stand game during its opening dialogue: for runs with
# `bash tools/nettest_stand.sh 6 --guest-plays --no-talk-keys` (autopilot leaves dialogue alone, OS mouse let through).
#   powershell -File tools/nettest_keys.ps1 [-Who host|guest] [-Do space|click|hold] [-Count 8]
# Waits for "cutscene on (conversation)" in that game's log, then presses every 3 s (hold: C for 3 s = skip button).
param([string]$Who = "host", [string]$Do = "space", [int]$Count = 8)
$dir = "$env:APPDATA\Thunderful\SteamWorld Heist II"
$log = if ($Who -eq "host") { "$dir\instance8\swh2_net_record.log" } else { "$dir\instance9\swh2_net_replayed.log" }
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class NetKeys {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint c, uint t);
  public static IntPtr Find(uint pid) { IntPtr r = IntPtr.Zero; EnumWindows((h, p) => { uint q; GetWindowThreadProcessId(h, out q); var c = new StringBuilder(64); GetClassName(h, c, 64); if (q == pid && c.ToString() == "SDL_app") { r = h; return false; } return true; }, IntPtr.Zero); return r; }
}
"@
$t0 = Get-Date
# a log of this run: written since the start (an older run's log has the same lines)
while (-not ((Test-Path $log) -and (Get-Item $log).LastWriteTime -gt $t0 -and (Get-Content $log -TotalCount 1) -notlike '*2026-11-27*' -and (Select-String -Path $log -Pattern 'cutscene on \(conversation\)' -Quiet))) {
    if (((Get-Date) - $t0).TotalSeconds -gt 180) { "no dialogue in $log"; exit 1 }
    Start-Sleep 1
}
Start-Sleep 2
$procs = Get-Process | Where-Object { $_.Path -like '*Heist 2 copy\SteamWorld Heist 2.exe' } | Sort-Object StartTime
$p = if ($Who -eq "host") { $procs | Select-Object -First 1 } else { $procs | Select-Object -Last 1 }
$h = [NetKeys]::Find([uint32]$p.Id)
function Key($vk, [int]$ms = 120) {
    $sc = [NetKeys]::MapVirtualKey($vk, 0); $l = 1 -bor ($sc -shl 16)
    [void][NetKeys]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]$l)
    for ($i = 100; $i -lt $ms; $i += 100) { Start-Sleep -Milliseconds 100; [void][NetKeys]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr]($l -bor 0x40000000)) }
    Start-Sleep -Milliseconds 100
    [void][NetKeys]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]($l -bor 0xC0000000))
}
function Click { $l = [IntPtr](300 -bor (300 -shl 16)); [void][NetKeys]::PostMessage($h, 0x200, [IntPtr]0, $l); [void][NetKeys]::PostMessage($h, 0x201, [IntPtr]1, $l); Start-Sleep -Milliseconds 120; [void][NetKeys]::PostMessage($h, 0x202, [IntPtr]0, $l) }
"$Who pid $($p.Id) window ${h}: $Do"
if ($Do -eq "hold") { Key 0x43 3000; exit }
if ($Do -eq "mark") { Key 0x78 }   # F9: evidence mark (docs/plans/coop_stabilize.md S0)
else {
for ($n = 0; $n -lt $Count; $n++) { if ($Do -eq "click") { Click } else { Key 0x20 }; Start-Sleep 3 }
}
