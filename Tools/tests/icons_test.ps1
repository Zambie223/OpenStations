# GAME slot: the build menu icon pictures in GameCopy (-OpenStationsDevIcons, dev builds): every menu base built on its own
# (the port variants' pad, plus a column of station and empty bases), then every gantry piece, each pictured alone by a
# scene capture (transparent background, 256 px from 1024) from a few views: Icon_<Name>_y<yaw>p<pitch>[t|n].png in
# shots\Icons, an ICON line per subject (PASS when every picture was written, the main view is neither empty nor full,
# and no other actor's instance is in it). Everything else (off-screen, no focus, unique session, saves, configs and
# mods restored) is showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File icons_test.ps1 [-Zip <path>] [-WaitSeconds 1200] [-Bias <EV>]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 1200,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\icons',
  [string]$Bias = ''
)
# showcase_test.ps1 keeps only the top-level shots of the last run: last run's pictures would count as this run's.
if (Test-Path "$OutDir\shots\Icons") { Remove-Item -LiteralPath "$OutDir\shots\Icons" -Recurse -Force }
$flags = @('-OpenStationsDevIcons')
if ($Bias -ne '') { $flags += "-OpenStationsIconBias=$Bias" }
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsIcons' -ResX 1920 -ResY 1080 `
  -GameFlags $flags -DonePattern 'OPENSTATIONS ICONS DONE'
$code = $LASTEXITCODE
$icons = @(Get-ChildItem "$OutDir\shots\Icons" -Filter 'Icon_*.png' -ErrorAction SilentlyContinue)
"--- icons: $($icons.Count) pictures in $OutDir\shots\Icons"
# 21 bases x 8 views + 7 pieces x 4 views + the mod icon's pair and its mask x 4 views.
if ($icons.Count -lt 204 -and $code -eq 0) { $code = 3 }
exit $code
