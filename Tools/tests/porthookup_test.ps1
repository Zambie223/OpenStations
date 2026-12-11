# GAME slot: the port hookup test in GameCopy (-OpenStationsDevPortHookup, dev builds): every freight and fluid port
# variant, a belt, conveyor lift or pipe built onto each port with the build gun to a storage container or fluid buffer,
# then flow both ways (HOOKUP lines, "HOOKUP DONE"). Everything else (off-screen, no focus, unique session, saves,
# configs and mods restored) is showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File porthookup_test.ps1 [-Zip <path>] [-WaitSeconds 1500]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 1500,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\porthookup'
)
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsPortHookup' -ResX 1280 -ResY 720 `
  -GameFlags @('-OpenStationsDevPortHookup') -DonePattern 'OPENSTATIONS HOOKUP DONE'
exit $LASTEXITCODE
