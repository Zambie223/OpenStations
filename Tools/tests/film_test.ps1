# GAME slot: films the cargo loader in GameCopy (-OpenStationsDevFilm, dev builds): four clips as JPG frames, 30 per
# second of game time, 1920 x 1080, without UI: freight-unload, freight-load, fluid-unload, fluid-load. Everything else
# (off-screen, no focus, unique session, saves, configs and mods restored) is showcase_test.ps1's.
#   powershell -NoProfile -ExecutionPolicy Bypass -File film_test.ps1 [-Zip <path>] [-WaitSeconds 900] [-HeadOn] [-Crane | -Over | -Under]
# -HeadOn: the camera faces the base straight on from across the track (frames into loader-film-headon by default).
# -Crane: crane gantries on the filmed bases; one 31 s clip per chain with both bases' cranes, from across the track
#   (freight-crane, fluid-crane; frames into loader-film-crane by default).
# -Over: over-track bases (hoist through the hatch); one 31 s clip per chain with both bases, from beside the track
#   (freight-over, fluid-over; frames into loader-film-over by default).
# -Under: under-track bases (the car lowered into the pit); one 31 s clip per chain with both bases, from above beside
#   the track (freight-under, fluid-under; frames into loader-film-under by default).
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 900,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\film',
  [string]$FilmDir = 'M:\Satismod\BuildTemp\openstations-tests\loader-film',
  [switch]$HeadOn,
  [switch]$Crane,
  [switch]$Over,
  [switch]$Under
)
$ErrorActionPreference = 'Stop'
$flags = @('-OpenStationsDevFilm')
if ($HeadOn) {
  $flags += '-OpenStationsFilmHeadOn'
  if (-not $PSBoundParameters.ContainsKey('FilmDir')) { $FilmDir += '-headon' }
}
$clips = 'freight-unload', 'freight-load', 'fluid-unload', 'fluid-load'
if ($Crane) {
  $flags += '-OpenStationsFilmCrane'
  if (-not $PSBoundParameters.ContainsKey('FilmDir')) { $FilmDir += '-crane' }
  $clips = 'freight-crane', 'fluid-crane'
}
if (([int][bool]$Crane + [int][bool]$Over + [int][bool]$Under) -gt 1) { throw '-Crane, -Over and -Under are separate films' }
if ($Under) {
  $flags += '-OpenStationsFilmUnder'
  if (-not $PSBoundParameters.ContainsKey('FilmDir')) { $FilmDir += '-under' }
  $clips = 'freight-under', 'fluid-under'
}
if ($Over) {
  $flags += '-OpenStationsFilmOver'
  if (-not $PSBoundParameters.ContainsKey('FilmDir')) { $FilmDir += '-over' }
  $clips = 'freight-over', 'fluid-over'
}
# Frames of an earlier film would mix with this one's.
foreach ($c in $clips) { Get-ChildItem "$FilmDir\$c" -Filter 'frame_*.jpg' -ErrorAction SilentlyContinue | Remove-Item -Force }
New-Item -ItemType Directory -Force $FilmDir | Out-Null
& "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsFilm' -ResX 1920 -ResY 1080 `
  -GameFlags ($flags + "-OpenStationsFilmDir=$FilmDir") -DonePattern 'OPENSTATIONS FILM DONE'
$code = $LASTEXITCODE
"--- film clips:"
foreach ($c in $clips) {
  $frames = @(Get-ChildItem "$FilmDir\$c" -Filter 'frame_*.jpg' -ErrorAction SilentlyContinue)
  "$c`: $($frames.Count) frames, $([math]::Round(($frames | Measure-Object Length -Sum).Sum / 1MB, 1)) MB in $FilmDir\$c"
  if ($frames.Count -lt 300 -and $code -eq 0) { $code = 3 }
}
exit $code
