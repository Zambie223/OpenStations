# GAME slot: the port look in GameCopy (-OpenStationsDevPortLook, dev builds): every freight and fluid port variant built
# on its own, a PORTLOOK line per port (what a player sees there) and two shots per base from out along its ports' facing,
# plain (PortLook_NN) and with marker posts on the ports (PortLookMarked_NN), 1920 x 1080. Everything else (off-screen,
# no focus, unique session, saves, configs and mods restored) is showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File portlook_test.ps1 [-Zip <path>] [-WaitSeconds 900]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 900,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\portlook'
)
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsPortLook' -ResX 1920 -ResY 1080 `
  -GameFlags @('-OpenStationsDevPortLook') -DonePattern 'OPENSTATIONS PORTLOOK DONE'
$code = $LASTEXITCODE
$shots = @(Get-ChildItem "$OutDir\shots" -Filter 'PortLook*.png' -ErrorAction SilentlyContinue)
"--- port look: $($shots.Count) shots in $OutDir\shots"
if ($shots.Count -lt 28 -and $code -eq 0) { $code = 3 }
exit $code
