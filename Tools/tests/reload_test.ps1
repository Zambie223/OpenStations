# GAME slot: the port hole save/load round trip, two launches of showcase_test.ps1 (dev builds).
# Phase 1: the port hookup (-OpenStationsDevPortHookup) with -OpenStationsReloadPrep: every base's lift count is logged,
#   the FreightBelow base is stripped of its lifts and port holes (like a base built with v0.1.0), and the world is saved
#   as <session>_hookup; that save is kept on M: before the test saves are deleted.
# Phase 2: the kept save is loaded (-OpenStationsDevReloadCheck): every vertical belt port must have exactly one hole
#   (kept, or made on load for the stripped base) and every connected lift must still be snapped to its port's hole.
# Then the lift counts are compared with phase 1's: "RELOAD ROUND TRIP PASS/FAIL".
# -Pieces: phase 1 is the showcase's pair and screen groups (gantries, walkways, footbridges, spans, status screens) instead of
#   the hookup, and every piece's PIECESTATE line must be the same after the load as before the save, and every screen right.
# -ZipBefore <path>: phase 1 runs with that (older, dev) build instead: a save from an older version, loaded by this one.
#   powershell -NoProfile -ExecutionPolicy Bypass -File reload_test.ps1 [-Zip <path>] [-ZipBefore <path>] [-Pieces]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [string]$ZipBefore = '',
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\reload',
  [switch]$Pieces
)
if (-not $ZipBefore) { $ZipBefore = $Zip }
if (-not (Test-Path $ZipBefore)) { "zip missing: $ZipBefore"; exit 1 }
$Session = 'OpenStationsReload'
$SaveName = "${Session}_hookup"
$One = "$OutDir\phase1"
$Two = "$OutDir\phase2"
foreach ($d in $One, $Two) { New-Item -ItemType Directory -Force $d | Out-Null; Remove-Item "$d\*.sav" -Force -ErrorAction SilentlyContinue }

if ($Pieces) {
  "=== phase 1: the showcase's pair group, save ($ZipBefore)"
  & "$PSScriptRoot\showcase_test.ps1" -Zip $ZipBefore -WaitSeconds 1500 -OutDir $One -Session $Session -ResX 1280 -ResY 720 `
    -ShowcaseOnly 'pair+screen+dismantle' -GameFlags @('-OpenStationsDevShowcase', "-OpenStationsShowcaseSave=$SaveName") -KeepSave $SaveName
} else {
"=== phase 1: hookup, strip one base, save ($ZipBefore)"
& "$PSScriptRoot\showcase_test.ps1" -Zip $ZipBefore -WaitSeconds 1500 -OutDir $One -Session $Session -ResX 1280 -ResY 720 `
  -GameFlags @('-OpenStationsDevPortHookup', '-OpenStationsReloadPrep', "-OpenStationsShowcaseSave=$SaveName") `
  -DonePattern 'OPENSTATIONS HOOKUP DONE' -KeepSave $SaveName
}
$code1 = $LASTEXITCODE
if ($code1 -ne 0 -or -not (Test-Path "$One\$SaveName.sav")) { "RELOAD ROUND TRIP FAIL: phase 1 exit $code1, kept save $(Test-Path "$One\$SaveName.sav")"; exit 2 }

"=== phase 2: load the save, check holes and lifts"
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds 600 -OutDir $Two -Session $Session -ResX 1280 -ResY 720 `
  -GameFlags @('-OpenStationsDevReloadCheck') -DonePattern 'OPENSTATIONS RELOAD DONE' -LoadSave "$One\$SaveName.sav"
$code2 = $LASTEXITCODE
if ($code2 -ne 0) { "RELOAD ROUND TRIP FAIL: phase 2 exit $code2"; exit 2 }

"=== lift counts, before the save vs after the load"
$before = @{}
Select-String -Path "$One\FactoryGame.log" -Pattern '\] RELOAD PREP (\S+): (\d+) lift' | ForEach-Object { $before[$_.Matches[0].Groups[1].Value] = [int]$_.Matches[0].Groups[2].Value }
$after = @{}
$checks = 0; $failed = 0
Select-String -Path "$Two\FactoryGame.log" -Pattern '\] RELOAD (\S+) (PASS|FAIL): .*?, (\d+) lift' | ForEach-Object {
  $after[$_.Matches[0].Groups[1].Value] = [int]$_.Matches[0].Groups[3].Value
  $checks++; if ($_.Matches[0].Groups[2].Value -ne 'PASS') { $failed++ }
  $_.Line -replace '^.*\] ', ''
}
foreach ($base in $before.Keys) {
  if (-not $after.ContainsKey($base)) { continue }   # bases without vertical belt ports are not in phase 2's list
  $ok = $before[$base] -eq $after[$base]
  if (-not $ok) { $failed++ }
  "RELOAD LIFTS $base $(if ($ok) { 'PASS' } else { 'FAIL' }): $($before[$base]) before the save, $($after[$base]) after the load"
}
if ($Pieces) {
  "=== pieces, before the save vs after the load"
  $states = @{}
  foreach ($phase in $One, $Two) {
    $states[$phase] = @{}
    Select-String -Path "$phase\FactoryGame.log" -Pattern '\] PIECESTATE (Build_\S+): (.*)$' | ForEach-Object {
      $states[$phase][$_.Matches[0].Groups[1].Value] = $_.Matches[0].Groups[2].Value.Trim() }
  }
  $same = 0
  foreach ($piece in @($states[$One].Keys) + @($states[$Two].Keys) | Sort-Object -Unique) {
    $was = $states[$One][$piece]; $is = $states[$Two][$piece]
    if ($was -and $was -eq $is) { $same++; continue }
    $failed++
    "RELOAD PIECE $piece FAIL: before '$was', after '$is'"
  }
  "RELOAD PIECES $(if ($same -gt 0 -and $same -eq $states[$One].Count) { 'PASS' } else { 'FAIL' }): $same of $($states[$One].Count) piece(s) the same after the load"
  if ($same -eq 0) { $failed++ }
  $screens = @(Select-String -Path "$Two\FactoryGame.log" -Pattern '\] SCREEN (PASS|FAIL): ' | ForEach-Object { $_.Line -replace '^.*\] SCREEN', 'RELOAD SCREEN' } | Sort-Object -Unique)
  $screens
  if ($screens.Count -eq 0 -or ($screens -match 'SCREEN FAIL')) { $failed++; "RELOAD SCREENS FAIL: $($screens.Count) status screen(s) checked" }
}
Select-String -Path "$Two\FactoryGame.log" -Pattern 'RELOAD DONE:|Port holes for' | ForEach-Object { $_.Line -replace '^.*LogOpenStations: ', '' }
if ($checks -eq 0) { "RELOAD ROUND TRIP FAIL: phase 2 checked no base"; exit 2 }
if ($failed -gt 0) { "RELOAD ROUND TRIP FAIL: $failed check(s) failed"; exit 2 }
"RELOAD ROUND TRIP PASS: $checks base(s)"
exit 0
