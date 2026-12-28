# GAME slot: first in-game test of an Open Stations dev build in GameCopy-1.2.5.1, in a FRESH session (no user save is
# loaded). Installs the Windows zip, launches off-screen with -OpenStationsDevShowcase, waits for
# "OPENSTATIONS SHOWCASE DONE", collects the log and screenshots, then removes the mod and every test save again.
# No real input is used. Everything is on M: except the test session's autosaves in the real save folder, which are
# deleted while the game still runs (so the Steam Cloud exit sync records the deletion).
#   powershell -NoProfile -ExecutionPolicy Bypass -File showcase_test.ps1 [-Zip <path>] [-WaitSeconds 1200]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 1200,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\showcase',
  # Another dev run through the same safety steps (film_test.ps1): what to start, its "done" line, its session name
  # (unique: the saves named after it are deleted) and the window size.
  [string[]]$GameFlags = @('-OpenStationsDevShowcase'),
  [string]$DonePattern = 'OPENSTATIONS SHOWCASE DONE',
  # Only these showcase groups (-OpenStationsShowcaseOnly, e.g. 'pair' or 'vertical+shots'); empty: the full showcase.
  [string]$ShowcaseOnly = '',
  # Reload round trip: -KeepSave <name> copies the game's save <name>.sav to OutDir before the test saves are deleted;
  # -LoadSave <path> loads that .sav (copied into the save folder, its name must start with the session) instead of a
  # fresh session. Both names start with the session, so the usual cleanup removes them from the real save folder.
  [string]$KeepSave = '',
  [string]$LoadSave = '',
  [string]$Session = 'OpenStationsShowcase',   # autosaves go to <session>_autosave_N and never touch a real session
  [int]$ResX = 1280,
  [int]$ResY = 720,
  # TestHelper (Misc Mods, dev/test only) with -TestHelperNoActivate: the test game never takes the user's focus
  # (the test focus guard). Installed for the run only; the hash is pinned.
  [string]$TestHelperZip = 'M:\Satismod\sfmod-fixes\Saved\ArchivedPlugins\TestHelper\TestHelper-0.1.0-dev.7-Windows.zip',
  [string]$TestHelperSha256 = '1F60CE7D7EFB8AE0D26C16ED2D85E605481AE70AB2B50E1A671A2AA91FC0D657'
)
$ErrorActionPreference = 'Stop'
if ($Session -notmatch '^OpenStations\w+$') { "session name '$Session' must start with OpenStations (its saves get deleted)"; exit 1 }
if ($ShowcaseOnly -and $ShowcaseOnly -notmatch '^[a-z+]+$') { "bad -ShowcaseOnly '$ShowcaseOnly' (letters joined with +)"; exit 1 }
if ($KeepSave -and -not $KeepSave.StartsWith($Session)) { "-KeepSave '$KeepSave' must start with the session '$Session'"; exit 1 }
if ($LoadSave -and (-not (Test-Path $LoadSave) -or -not [IO.Path]::GetFileNameWithoutExtension($LoadSave).StartsWith($Session))) { "-LoadSave '$LoadSave' missing or not named after the session '$Session'"; exit 1 }
if (Get-Process -Name 'FactoryGameSteam*', 'FactoryServer*', 'UnrealEditor*' -ErrorAction SilentlyContinue) { 'a game, server or editor is running; not starting'; exit 1 }
if (-not (Test-Path $Zip)) { "zip missing: $Zip"; exit 1 }
if (-not (Test-Path $TestHelperZip)) { "TestHelper zip missing: $TestHelperZip"; exit 1 }
if ((Get-FileHash $TestHelperZip -Algorithm SHA256).Hash -ne $TestHelperSha256) { "TestHelper zip hash differs from the pinned $TestHelperSha256; not starting"; exit 1 }

$GameRoot = 'M:\Satismod\GameCopy-1.2.5.1'
$ModsDir = "$GameRoot\FactoryGame\Mods"
$T = "$ModsDir\OpenStations"
$TH = "$ModsDir\TestHelper"
$UserDir = 'M:\Satismod\OpenStationsClientUser'
# The per-account save folder (SaveGames\<platform account id>), found at runtime so no account id is written here:
# the numeric subfolder holding the most recently written .sav files.
$SaveDir = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'FactoryGame\Saved\SaveGames') -Directory -ErrorAction SilentlyContinue |
  Where-Object { $_.Name -match '^\d+$' } |
  Sort-Object { (Get-ChildItem $_.FullName -Filter *.sav -File -ErrorAction SilentlyContinue | Measure-Object LastWriteTime -Maximum).Maximum } -Descending |
  Select-Object -First 1 -ExpandProperty FullName
if (-not $SaveDir) { 'could not find the save folder (SaveGames\<account id>)'; exit 1 }
$GameLog = "$UserDir\Saved\Logs\FactoryGame.log"
$ShotDir = "$OutDir\shots"
New-Item -ItemType Directory -Force $OutDir, $ShotDir, $UserDir | Out-Null
# The previous run's screenshots move to shots-previous, so the list below is only this run's (#13 listed four from
# an older run that had taken more).
$PrevShotDir = "$OutDir\shots-previous"
# Someone may have an old shot open: then the old folder gets a timestamped name instead, and a shot that can't move stays
# (with a warning) rather than stopping the run.
if (Test-Path $PrevShotDir) {
  try { Remove-Item -LiteralPath $PrevShotDir -Recurse -Force -ErrorAction Stop }
  catch {
    $Aside = "$PrevShotDir-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
    try { Rename-Item -LiteralPath $PrevShotDir -NewName (Split-Path $Aside -Leaf) -ErrorAction Stop; "WARNING: shots-previous was in use; kept as $Aside" }
    catch { "WARNING: shots-previous is in use and couldn't be moved aside; old shots stay in it" }
  }
}
New-Item -ItemType Directory -Force $PrevShotDir | Out-Null
Get-ChildItem $ShotDir -Filter *.png | ForEach-Object {
  try { Move-Item -LiteralPath $_.FullName -Destination $PrevShotDir -Force -ErrorAction Stop }
  catch { "WARNING: $($_.Exception.Message) (this old shot stays in shots)" }
}
# The game and GameCopy's own crash reporter (after a crash it keeps the mod's DLL locked).
function Get-Game { Get-Process -Name 'FactoryGameSteam-Win64-Shipping', 'FactoryGameSteam', 'CrashReportClient' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$GameRoot\*" } }
. "$PSScriptRoot\ostest_common.ps1"

$modsBefore = (Get-ChildItem $ModsDir -Directory).Name
$before = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
"[$(Get-Date -Format HH:mm:ss)] mods before: $($modsBefore -join ', ')"

# SML re-saves every mod's config on load: byte-copy GameCopy's Configs now and put it back at the end.
$ConfigsDir = "$GameRoot\FactoryGame\Configs"
$ConfigsBak = "$OutDir\Configs.bak"
if (Test-Path $ConfigsBak) { Remove-Item -LiteralPath $ConfigsBak -Recurse -Force }
if (Test-Path $ConfigsDir) { Copy-Item -LiteralPath $ConfigsDir -Destination $ConfigsBak -Recurse -Force }
"[$(Get-Date -Format HH:mm:ss)] Configs backed up"
$configsHash = if (Test-Path $ConfigsDir) { Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" } } else { @() }
if (Test-Path $T) { 'OpenStations is already installed in GameCopy (left over?); not starting'; exit 1 }
if (Test-Path $TH) { 'TestHelper is already installed in GameCopy (left over, or another run?); not starting'; exit 1 }
$serverList = Save-ServerList  # before the launch; put back in the finally block
$result = 'TIMEOUT'
try {
  # Inside the try: a failed install is cleaned up by the restore below (neither folder existed before).
  Expand-Archive -Path $Zip -DestinationPath $T
  "installed $Zip ($((Get-Item $Zip).Length) B, SHA-256 $((Get-FileHash $Zip -Algorithm SHA256).Hash))"
  Expand-Archive -Path $TestHelperZip -DestinationPath $TH
  "installed TestHelper ($TestHelperSha256)"
  if (Test-Path $GameLog) { Remove-Item -LiteralPath $GameLog -Force }
  "[$(Get-Date -Format HH:mm:ss)] prep done, launching"
  $start = Get-Date
  $openUrl = "open Persistent_Level?sessionName=${Session}?skipOnboarding?listen"
  if ($LoadSave) {
    $loadName = [IO.Path]::GetFileNameWithoutExtension($LoadSave)
    Copy-Item -LiteralPath $LoadSave -Destination "$SaveDir\$loadName.sav" -Force
    "save to load: $loadName.sav ($((Get-Item $LoadSave).Length) B)"
    $openUrl = "open Persistent_Level?loadgame=${loadName}?listen"
  }
  $gameArgs = @("-ExecCmds=`"$openUrl`"", '-windowed', "-ResX=$ResX", "-ResY=$ResY",
    "-userdir=$UserDir", '-nosplash', '-TestHelperNoActivate', "-OpenStationsShotDir=$ShotDir") + $GameFlags
  if ($ShowcaseOnly) { $gameArgs += "-OpenStationsShowcaseOnly=$ShowcaseOnly" }
  $p = Start-Process -FilePath "$GameRoot\FactoryGameSteam.exe" -ArgumentList $gameArgs -PassThru
  "launched pid $($p.Id) at $($start.ToString('HH:mm:ss'))"
  $deadline = $start.AddSeconds($WaitSeconds)
  $lastLogLength = -1; $lastLogChange = Get-Date
  while ((Get-Date) -lt $deadline) {
    Hide-GameWindows $GameRoot
    $dialog = Find-GameDialog $GameRoot
    if ($dialog) { $result = 'DIALOG'; "dialog window: $dialog"; break }
    if (Test-Path $GameLog) {
      $len = (Get-Item $GameLog).Length
      if ($len -ne $lastLogLength) { $lastLogLength = $len; $lastLogChange = Get-Date }
      elseif (((Get-Date) - $lastLogChange).TotalSeconds -gt 180) { $result = 'STALLED'; "game log unchanged for 180 s"; break }
    }
    if (Test-Path $GameLog) {
      if (Select-String -Path $GameLog -Pattern $DonePattern -Quiet) { $result = 'DONE'; Start-Sleep -Seconds 3; break }
      if (Select-String -Path $GameLog -Pattern 'Fatal error|Assertion failed|Unhandled Exception' -Quiet) { $result = 'CRASH'; break }
    }
    if (-not (Get-Game) -and (Get-Date) -gt $start.AddSeconds(60)) { $result = 'EXITED'; break }
    Start-Sleep -Seconds 3
  }
  # A crash logged in the same poll as "SHOWCASE DONE", or after it, must not pass (the loop checks DONE first).
  if ($result -eq 'DONE' -and (Select-String -Path $GameLog -Pattern 'Fatal error|Assertion failed|Unhandled Exception' -Quiet)) { $result = 'CRASH' }
  "result: $result after $([int]((Get-Date) - $start).TotalSeconds) s"
  if ($KeepSave) {
    $kept = Join-Path $SaveDir "$KeepSave.sav"
    if (Test-Path $kept) { Copy-Item -LiteralPath $kept -Destination "$OutDir\$KeepSave.sav" -Force; "kept save: $OutDir\$KeepSave.sav ($((Get-Item $kept).Length) B)" }
    else { "KEEPSAVE MISSING: $KeepSave.sav was not written" }
  }
  # Delete the test session's saves while the game still runs.
  Get-ChildItem $SaveDir -Filter "${Session}*.sav" -ErrorAction SilentlyContinue | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save (game running): $($_.Name)" }
  Start-Sleep -Seconds 2
}
finally {
  $null = Stop-GameAndWait { Get-Game }
  $ErrorActionPreference = 'Continue'  # from here on, one failed step must not skip the rest of the restore
  Restore-ServerList $serverList { Get-Game }
  Get-ChildItem $SaveDir -Filter "${Session}*.sav" -ErrorAction SilentlyContinue | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save: $($_.Name)" }
  if (Get-Game) { 'GameCopy still running; NOT removing the mod' }
  elseif (Test-Path $T) { Remove-Item -LiteralPath $T -Recurse -Force; 'removed OpenStations from GameCopy' }
  if (-not (Get-Game) -and (Test-Path $TH)) { Remove-Item -LiteralPath $TH -Recurse -Force; 'removed TestHelper from GameCopy' }
  Copy-Item $GameLog "$OutDir\FactoryGame.log" -Force -ErrorAction SilentlyContinue
  if (-not (Get-Game) -and (Test-Path $ConfigsBak)) {
    if (Test-Path $ConfigsDir) { Remove-Item -LiteralPath $ConfigsDir -Recurse -Force }
    Copy-Item -LiteralPath $ConfigsBak -Destination $ConfigsDir -Recurse -Force
    $configsNow = Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" }
    "GameCopy Configs restored: $(if (Compare-Object @($configsHash) @($configsNow)) { 'DIFFERS FROM THE START!' } else { "byte-identical ($(@($configsNow).Count) files)" })"
  }
}
$modsAfter = (Get-ChildItem $ModsDir -Directory).Name
"mods after: $($modsAfter -join ', ') $(if (Compare-Object $modsBefore $modsAfter) { '(DIFFERS!)' } else { '(same as before)' })"
# Every build's outcome first (one line each), so a summary can't look cut short; then the noisy detail, capped.
"--- build results:"
Select-String -Path "$OutDir\FactoryGame.log" -Pattern '\[Dev\] Build [A-Za-z_]+: |AIM MISS|OPENSTATIONS \w+ DONE' -ErrorAction SilentlyContinue | ForEach-Object { $_.Line }
"--- train, lights, pair, beam end, container slide and dismantle checks:"
Select-String -Path "$OutDir\FactoryGame.log" -Pattern '\[Dev\] (TRAIN|LIGHTS|PAIR|BEAMEND|B2B|SLIDE|CRANE|CATWALK|LADDER|DISMANTLE|PARTS|FILM|Dismantle hook:) |Dismantle hook: IFGDismantleInterface|GetChildDismantleActors_Implementation\. This adjustment' -ErrorAction SilentlyContinue | ForEach-Object { $_.Line }
"--- TestHelper focus lines:"
Select-String -Path "$OutDir\FactoryGame.log" -Pattern 'TESTHELPER focus' -ErrorAction SilentlyContinue | Select-Object -First 20 | ForEach-Object { $_.Line }
"--- Open Stations log lines (first 250, without per-frame clearance overlap lines):"
Select-String -Path "$OutDir\FactoryGame.log" -Pattern 'LogOpenStations|OpenStations' -ErrorAction SilentlyContinue | Where-Object { $_.Line -notmatch 'clearance overlap with' } | Select-Object -First 250 | ForEach-Object { $_.Line }
"--- errors / warnings worth a look:"
Select-String -Path "$OutDir\FactoryGame.log" -Pattern 'Fatal|Assertion|Ensure|LogScript: Error|Failed to load|Failed to find|Accessed None' -ErrorAction SilentlyContinue | Select-Object -First 40 | ForEach-Object { $_.Line }
"--- screenshots: $((Get-ChildItem $ShotDir -Filter *.png -ErrorAction SilentlyContinue).Name -join ', ')"
$after = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
"--- save folder diff (empty = unchanged):"; Compare-Object $before $after -Property Name, Length, LastWriteTime | Format-Table | Out-String
# Exit code for the job runner: 0 only when the showcase finished (a CRASH, TIMEOUT, STALLED, DIALOG or EXITED run
# exited 0 before and counted as OK; orchestrator request after dev28).
if ($result -ne 'DONE') { "exit 2: result $result"; exit 2 }
exit 0
