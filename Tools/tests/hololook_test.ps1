# GAME slot: the hologram look in GameCopy (-OpenStationsDevHoloLook, dev builds): each base's menu recipe in the build
# gun, aimed at an empty pad from 25 m out and 12 m up, per build mode (mixed, loading-only, unloading-only), a HOLOLOOK
# line per look (hologram class, mode taken, meshes shown, disqualifiers) and a shot from the player's view (HoloLook_NN; the last four switch modes on one hologram),
# 1920 x 1080. Everything else (off-screen, no focus, unique session, saves, configs and mods restored) is
# showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File hololook_test.ps1 [-Zip <path>] [-WaitSeconds 900]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 900,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\hololook'
)
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsHoloLook' -ResX 1920 -ResY 1080 `
  -GameFlags @('-OpenStationsDevHoloLook') -DonePattern 'OPENSTATIONS HOLOLOOK DONE'
$code = $LASTEXITCODE
$shots = @(Get-ChildItem "$OutDir\shots" -Filter 'HoloLook*.png' -ErrorAction SilentlyContinue)
"--- hologram look: $($shots.Count) shots in $OutDir\shots"
if ($shots.Count -lt 53 -and $code -eq 0) { $code = 3 }
exit $code
