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
# -OffCentre: the train docked as far off the bases' middles as the game allows (~1.5 m; DOCK lines say how far), so the
#   loaders grip a car that stands wrong. Works with every film.
# -SelfDrive: the train is built 7 m back and drives itself in by a timetable, then docks by itself (TRAIN self driving,
#   DOCK lines), instead of the test docking a standing train.
# -Paint: the film's bases are painted first (swatch slot 5); PAINT lines check that every loader part took it.
# -Cancel <s>: that long after docking the docking is cancelled, as from the train menu. The game plays a
#   running transfer to its end but moves no cargo: TRAIN passes when the counts stay, SLIDE and LANE as usual.
# -Cut <s>: that long after docking the filmed cars are taken away mid-transfer (no player can: the game refuses to
#   dismantle a docked car); CUT and LANE lines check that the loaders put themselves away (no TRAIN/SLIDE results then).
# -Listen: the same film for a person to watch and listen to (the loader sounds), not recorded: full speed, no frames,
#   the window on screen (topmost, never activated; this run only, not the shared SHOW-GAME flag) and Wwise kept
#   playing while the game has no focus: Wwise's own focus-loss suspend off, and the game's "mute when minimized"
#   option (FG.MuteWhenMinimized; despite the name UFGGameUserSettings::OnApplicationActivationChanged mutes on any
#   focus loss) set to 0 in the test userdir's GameUserSettings.ini for this run only, the file put back afterwards.
#   The music is off for the run too (RTPC.Music_Bus_Volume 0, the game's music volume option), so the loaders can be heard.
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 900,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\film',
  [string]$FilmDir = 'M:\Satismod\BuildTemp\openstations-tests\loader-film',
  [switch]$HeadOn,
  [switch]$Crane,
  [switch]$Over,
  [switch]$Under,
  [switch]$Listen,
  [switch]$OffCentre,
  [switch]$SelfDrive,
  [switch]$Paint,
  [double]$Cut = 0,
  [double]$Cancel = 0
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
if ($OffCentre -and $SelfDrive) { throw '-OffCentre and -SelfDrive both place the train' }
# The game's aim lands the train ~9 cm short of what is asked for (100 -> 91 off the middle).
if ($OffCentre) { $flags += '-OpenStationsCarShift=157' }
if ($SelfDrive) { $flags += '-OpenStationsSelfDrive' }
if ($Paint) { $flags += '-OpenStationsFilmPaint' }
if ($Cut -gt 0 -and $Cancel -gt 0) { throw '-Cut and -Cancel are separate tests' }
if ($Cancel -gt 0) { $flags += '-OpenStationsFilmCancel=' + $Cancel.ToString([Globalization.CultureInfo]::InvariantCulture) }
if ($Cut -gt 0) { $flags += '-OpenStationsFilmCut=' + $Cut.ToString([Globalization.CultureInfo]::InvariantCulture) }
if ($Listen) {
  $flags += '-OpenStationsFilmListen', '-ini:Game:[/Script/AkAudio.AkSettings]:SuspendAudioDuringFocusLoss=False'
  $env:OSTEST_SHOW_GAME = '1'
}
# Frames of an earlier film would mix with this one's (a listen run saves none and leaves the last film's alone).
if (-not $Listen) { foreach ($c in $clips) { Get-ChildItem "$FilmDir\$c" -Filter 'frame_*.jpg' -ErrorAction SilentlyContinue | Remove-Item -Force } }
New-Item -ItemType Directory -Force $FilmDir | Out-Null
# A listen window fits on the screen with room to spare; film frames are the window's size.
$resX, $resY = if ($Listen) { 1280, 720 } else { 1920, 1080 }
$userSettings = 'M:\Satismod\OpenStationsClientUser\Saved\Config\Windows\GameUserSettings.ini'
$userSettingsBefore = $null
if ($Listen) {
  if (-not (Test-Path -LiteralPath $userSettings)) { throw "no $userSettings to unmute in (start one normal test run first)" }
  $userSettingsBefore = [IO.File]::ReadAllBytes($userSettings)
  # One ("key", value) entry of an option map line (mIntValues=(...), mFloatValues=(...)): replaced, or added first.
  function Set-OptionEntry([string]$Text, [string]$Map, [string]$Key, [string]$Value) {
    $entry = "(`"$Key`", $Value)"
    $k = [regex]::Escape($Key)
    if ($Text -match "`"$k`", *[-0-9.]+") { return $Text -replace "\(`"$k`", *[-0-9.]+\)", $entry }
    if ($Text -match "(?m)^$Map=\(\)\r?$") { return $Text -replace "(?m)^$Map=\(\)(\r?)$", "$Map=($entry)`$1" }
    if ($Text -match "(?m)^$Map=\(\(") { return $Text -replace "(?m)^$Map=\(\(", "$Map=($entry,(" }
    throw "no $Map line in $userSettings"
  }
  $text = [IO.File]::ReadAllText($userSettings)
  $text = Set-OptionEntry $text 'mIntValues' 'FG.MuteWhenMinimized' '0'
  $text = Set-OptionEntry $text 'mFloatValues' 'RTPC.Music_Bus_Volume' '0.000000'
  [IO.File]::WriteAllText($userSettings, $text)
  "listen: FG.MuteWhenMinimized 0 and RTPC.Music_Bus_Volume 0 in $userSettings for this run"
}
try {
  & "$PSScriptRoot\showcase_test.ps1" -Zip $Zip -WaitSeconds $WaitSeconds -OutDir $OutDir -Session 'OpenStationsFilm' -ResX $resX -ResY $resY `
    -GameFlags ($flags + "-OpenStationsFilmDir=$FilmDir") -DonePattern 'OPENSTATIONS FILM DONE'
  $code = $LASTEXITCODE
}
finally {
  # showcase_test.ps1 has stopped the game by now, so it can't write the file again.
  if ($userSettingsBefore) { [IO.File]::WriteAllBytes($userSettings, $userSettingsBefore); "listen: $userSettings put back" }
}
if ($Listen) { exit $code }
"--- film clips:"
foreach ($c in $clips) {
  $frames = @(Get-ChildItem "$FilmDir\$c" -Filter 'frame_*.jpg' -ErrorAction SilentlyContinue)
  "$c`: $($frames.Count) frames, $([math]::Round(($frames | Measure-Object Length -Sum).Sum / 1MB, 1)) MB in $FilmDir\$c"
  if ($frames.Count -lt 300 -and $code -eq 0) { $code = 3 }
}
exit $code
