# Shared by the GameCopy test launchers (dot-source it). Window handling for an off-screen, unattended game:
# - Hide-GameWindows: moves EVERY top-level window of the game's processes off-screen without activating it (on screen
#   instead while the SHOW-GAME flag file exists, see $OSTestShowFlag). A modal
#   dialog (e.g. "plugin failed to load") is its own top-level window; moving only the main window left one on the
#   user's screen, where it could take keyboard focus.
# - Find-GameDialog: returns "<title>: <text>" for a standard dialog box (window class #32770) of those processes, or $null.
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class OSTestWin {
  public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lParam);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr hWnd, StringBuilder s, int max);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hWnd, StringBuilder s, int max);
  [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr hWnd, IntPtr after, int x, int y, int cx, int cy, uint flags);
  const uint NOSIZE_NOZORDER_NOACTIVATE = 0x0001 | 0x0004 | 0x0010;

  static string Text(IntPtr h) { var b = new StringBuilder(512); GetWindowText(h, b, 512); return b.ToString(); }
  static string Cls(IntPtr h) { var b = new StringBuilder(256); GetClassName(h, b, 256); return b.ToString(); }

  public static List<IntPtr> TopWindows(uint[] pids) {
    var set = new HashSet<uint>(pids); var result = new List<IntPtr>();
    EnumWindows((h, l) => { uint pid; GetWindowThreadProcessId(h, out pid); if (set.Contains(pid) && IsWindowVisible(h)) result.Add(h); return true; }, IntPtr.Zero);
    return result;
  }
  public static int HideAll(uint[] pids) {
    int n = 0;
    foreach (var h in TopWindows(pids)) { SetWindowPos(h, IntPtr.Zero, -4000, 0, 0, 0, NOSIZE_NOZORDER_NOACTIVATE); n++; }
    return n;
  }
  // On screen at (60, 60), topmost, still never activated (SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW).
  public static int ShowAll(uint[] pids) {
    int n = 0;
    foreach (var h in TopWindows(pids)) { SetWindowPos(h, new IntPtr(-1), 60, 60, 0, 0, 0x0001 | 0x0010 | 0x0040); n++; }
    return n;
  }
  public static string FindDialog(uint[] pids) {
    foreach (var h in TopWindows(pids)) {
      if (Cls(h) != "#32770") continue;
      var parts = new List<string>();
      EnumChildWindows(h, (c, l) => { var t = Text(c); if (t.Length > 0) parts.Add(t); return true; }, IntPtr.Zero);
      return Text(h) + ": " + string.Join(" | ", parts);
    }
    return null;
  }
}
"@

function Get-GamePids([string]$GameRoot) {
  @(Get-Process -Name 'FactoryGameSteam-Win64-Shipping', 'FactoryGameSteam', 'CrashReportClient' -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -like "$GameRoot\*" } | ForEach-Object { [uint32]$_.Id })
}
# Watching a run already in progress: while this file exists, the loops that keep the game off-screen put it on screen
# instead (on top, never activated); delete it to hide the game again. Read on every pass, so it works mid-run.
$OSTestShowFlag = 'M:\Satismod\orchestrator\SHOW-GAME'   # shared by every session's test scripts (KNOWLEDGEBASE.md)
function Hide-GameWindows([string]$GameRoot) {
  $p = Get-GamePids $GameRoot
  if (-not $p.Count) { return }
  # OSTEST_SHOW_GAME=1: this run only (film_test.ps1 -Listen), without the shared flag another session's run would see.
  if ((Test-Path $OSTestShowFlag) -or $env:OSTEST_SHOW_GAME -eq '1') { [void][OSTestWin]::ShowAll([uint32[]]$p) } else { [void][OSTestWin]::HideAll([uint32[]]$p) }
}
function Find-GameDialog([string]$GameRoot) { $p = Get-GamePids $GameRoot; if ($p.Count) { [OSTestWin]::FindDialog([uint32[]]$p) } else { $null } }

# Stops the game and waits until it has really exited (a 32-mod game took longer than a fixed 5 s in convert t6, so
# the restore that checks Get-Game was skipped). Returns $true once nothing is left; says so loudly if it isn't.
function Stop-GameAndWait([scriptblock]$GetGame, [int]$TimeoutSeconds = 90) {
  & $GetGame | Stop-Process -Force -ErrorAction SilentlyContinue
  $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
  while ((& $GetGame) -and (Get-Date) -lt $deadline) {
    & $GetGame | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
  }
  # Write-Host (not output): the caller discards the return value, and this must reach the run log (*> captures it).
  if (& $GetGame) { Write-Host "!!! the game is STILL running after $TimeoutSeconds s; GameCopy is NOT restored: restore it by hand"; return $false }
  Start-Sleep -Seconds 2  # file handles (mod DLLs, configs) released after the process is gone
  return $true
}

# The REAL server list: every GameCopy shares the user's save folder, and a game that can't read the list (another game
# version) writes an empty one over it when it exits normally. Copied aside before the launch (Save-ServerList), put back
# byte for byte once the game has exited (Restore-ServerList, in the finally block). Shared rule, KNOWLEDGEBASE.md.
$OSTestServerListAside = 'M:\Satismod\BuildTemp\openstations-tests\serverlist-aside'
function Save-ServerList {
  $root = Join-Path $env:LOCALAPPDATA 'FactoryGame\Saved\SaveGames'
  $file = Join-Path $root 'ServerManager_V2.sav'
  if (-not (Test-Path -LiteralPath $file)) {
    $file = Get-ChildItem $root -Recurse -Filter 'ServerManager_V2.sav' -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
  }
  if (-not $file) { Write-Host 'server list: none found, nothing to guard'; return $null }
  New-Item -ItemType Directory -Force $OSTestServerListAside | Out-Null
  $taken = Get-Date
  $aside = Join-Path $OSTestServerListAside ('ServerManager_V2.sav.' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
  Copy-Item -LiteralPath $file -Destination $aside -Force -ErrorAction Stop
  $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
  if ((Get-FileHash -LiteralPath $aside -Algorithm SHA256).Hash -ne $hash) { throw "server list copy differs from the original: $aside" }
  Write-Host "server list copied aside ($((Get-Item -LiteralPath $file).Length) B)"
  [pscustomobject]@{ File = $file; Aside = $aside; Hash = $hash; Taken = $taken; Length = (Get-Item -LiteralPath $file).Length }
}
# Did the user's own game (the Steam install) run since $Since? Returns why, or 'none'. Then a changed server list can be the
# user's own change and is not ours to put back. Its log tells of a game that has quit again: test games run with their own
# -userdir and never write there. A FactoryGame process whose path can't be read counts as the user's.
function Get-RealGameUse([datetime]$Since) {
  $p = Get-CimInstance Win32_Process -Filter "Name LIKE 'FactoryGame%'" | Where-Object { -not $_.ExecutablePath -or $_.ExecutablePath -like '*steamapps*' } | Select-Object -First 1
  if ($p) { return "the real game is running (pid $($p.ProcessId))" }
  $log = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'FactoryGame\Saved\Logs') -Filter 'FactoryGame*.log' -File -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -ge $Since } | Select-Object -First 1
  if ($log) { return "the real game ran during the test (its log was written at $($log.LastWriteTime.ToString('HH:mm:ss')))" }
  'none'
}
function Restore-ServerList($Saved, [scriptblock]$GetGame) {
  if (-not $Saved) { return }
  if (& $GetGame) { "!!! the game is still running: server list NOT checked; compare $($Saved.File) with $($Saved.Aside)"; return }
  $now = if (Test-Path -LiteralPath $Saved.File) { (Get-FileHash -LiteralPath $Saved.File -Algorithm SHA256).Hash } else { $null }
  if ($now -eq $Saved.Hash) { Remove-Item -LiteralPath $Saved.Aside -Force; 'server list unchanged'; return }
  $real = Get-RealGameUse $Saved.Taken
  if ($real -ne 'none') { "!!! SERVER LIST LEFT ALONE: it changed, but $real, so the change may be the user's own (copy from before the test: $($Saved.Aside))"; return }
  $was = if ($now) { "$((Get-Item -LiteralPath $Saved.File).Length) B" } else { 'missing' }
  Copy-Item -LiteralPath $Saved.Aside -Destination $Saved.File -Force
  if ((Get-FileHash -LiteralPath $Saved.File -Algorithm SHA256).Hash -eq $Saved.Hash) {
    "SERVER LIST RESTORED: the game changed it ($($Saved.Length) B -> $was); put back byte-identical (copy kept: $($Saved.Aside))"
  } else { "!!! SERVER LIST COULD NOT BE RESTORED: copy it back by hand from $($Saved.Aside)" }
}
