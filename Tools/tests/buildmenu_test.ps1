# GAME slot: the build menu with the mod's icons in GameCopy (-OpenStationsDevBuildMenu, dev builds). The train schematics
# are given (ours unlock with them), the menu opens on the Open Stations tab, and five screenshots are taken with the UI:
# shots\BuildMenu_00.png and _01.png, then _02.png after the list is scrolled down to the rest of our entries.
# Then a freight base goes into the build gun and the quick switch key is held (_03.png) and tapped (_04.png).
# TestHelper dumps the shown widgets and the focus while the menu is open. Everything else (off-screen, no focus, unique
# session, saves, configs and mods restored, the server list guarded) is showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File buildmenu_test.ps1 [-Zip <path>] [-WaitSeconds 600]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 600,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\buildmenu',
  # dev.8, not showcase_test.ps1's dev.7: the quick switch test needs TestHelper.Key, which dev.7 doesn't have
  [string]$TestHelperZip = 'M:\Satismod\sfmod-fixes\Saved\ArchivedPlugins\TestHelper\TestHelper-0.1.0-dev.8-Windows.zip',
  [string]$TestHelperSha256 = 'CCA6CCF4053BA3EECE4E604C8BBCF0DD0A60A21C2A0A6B0332F9FFE0BDB830CA'
)
New-Item -ItemType Directory -Force $OutDir | Out-Null
# Runner seconds count from the world being ready: the dev mode starts at 15 s, opens the menu at 19 s, shoots at
# 23/27/32 s, tests quick switch from 34 s and logs DONE at 49 s. The wheel turns over the recipe list (1920 x 1080 layout) between the 2nd and 3rd shot.
$steps = Join-Path $OutDir 'buildmenu_steps.txt'
@(
  '25 TestHelper.Widgets',
  '26 TestHelper.Focus',
  '29 TestHelper.Wheel 840x700 -15',
  '30 TestHelper.Widgets Build'
) | Set-Content -LiteralPath $steps -Encoding ascii
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsBuildMenu' -ResX 1920 -ResY 1080 `
  -TestHelperZip $TestHelperZip -TestHelperSha256 $TestHelperSha256 `
  -GameFlags @('-OpenStationsDevBuildMenu', "-TestHelperRunFile=$steps") -DonePattern 'OPENSTATIONS BUILDMENU DONE'
$code = $LASTEXITCODE
$shots = @(Get-ChildItem "$OutDir\shots" -Filter 'BuildMenu_*.png' -ErrorAction SilentlyContinue)
"--- build menu: $($shots.Count) screenshots in $OutDir\shots"
if ($shots.Count -lt 5 -and $code -eq 0) { $code = 3 }
exit $code
