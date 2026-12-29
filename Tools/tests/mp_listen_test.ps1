# GAME slot: multiplayer test on a listen server. GameCopy-1.2.5.1 hosts a FRESH session (?listen) and a second
# instance of the same copy joins it as a client (own user folder), so both have the mod. The host runs the showcase
# (-OpenStationsDevShowcase) once the client is in (-OpenStationsShowcasePlayers=2), moves the client onto the pad
# before the lights test, and saves the world as OSMPTest at the end (-OpenStationsShowcaseSave). The client logs its
# replicated view every 5 s ("[OSClient]", -OpenStationsClientWatch). OSMPTest.sav is copied to -OutDir for the
# dedicated server tests, then every test save is deleted again (while the game still runs, so the Steam Cloud exit
# sync records the deletion). No real input is used; both windows are kept off-screen.
# The client also logs every loader slide it sees and shoots the first one in and out (shots\client\Client_Transfer_*).
# Two game processes: the run starts only with spare memory (-StartRamGB/-StartCommitGB free) and stops itself, games
# included, when free commit or RAM stays under -FloorCommitGB/-FloorRamGB for 3 readings (memguard can't: its TERM
# would skip this script's restore and leave both games running).
# -Mode crane|over|under: the host runs that loader film (-OpenStationsDevFilm) instead of the showcase, with the
# client brought next to the filmed bases, and saves its world as OSMPTest_<mode>. The client logs each transfer (TRANSFER lines) and shoots
# the first of each kind (shots\client\Client_<kind>_00.png); the host's frames go to <OutDir>\film.
#   powershell -NoProfile -ExecutionPolicy Bypass -File mp_listen_test.ps1 [-Zip <path>] [-WaitSeconds 1800] [-Mode showcase|crane|over|under]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [int]$WaitSeconds = 1800,
  [ValidateSet('showcase', 'crane', 'over', 'under')] [string]$Mode = 'showcase',
  [double]$StartRamGB = 10, [double]$StartCommitGB = 14, [double]$FloorRamGB = 1, [double]$FloorCommitGB = 2,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\mp-listen',
  # TestHelper (Misc Mods, dev/test only) with -TestHelperNoActivate: the test game never takes the user's focus
  # (the test focus guard). Installed for the run only; the hash is pinned.
  [string]$TestHelperZip = 'M:\Satismod\sfmod-fixes\Saved\ArchivedPlugins\TestHelper\TestHelper-0.1.0-dev.7-Windows.zip',
  [string]$TestHelperSha256 = '1F60CE7D7EFB8AE0D26C16ED2D85E605481AE70AB2B50E1A671A2AA91FC0D657'
)
$ErrorActionPreference = 'Stop'
if (Get-Process -Name 'FactoryGameSteam*', 'FactoryServer*', 'UnrealEditor*' -ErrorAction SilentlyContinue) { 'a game, server or editor is running; not starting'; exit 1 }
if (-not (Test-Path $Zip)) { "zip missing: $Zip"; exit 1 }
function Get-FreeMemory { $o = Get-CimInstance Win32_OperatingSystem; [pscustomobject]@{ Ram = $o.FreePhysicalMemory / 1MB; Commit = $o.FreeVirtualMemory / 1MB } }
$mem = Get-FreeMemory
"free memory at the start: RAM {0:N1} GB, commit {1:N1} GB (want {2} / {3})" -f $mem.Ram, $mem.Commit, $StartRamGB, $StartCommitGB
if ($mem.Ram -lt $StartRamGB -or $mem.Commit -lt $StartCommitGB) { 'not enough spare memory for two game processes; not starting'; exit 4 }
if (-not (Test-Path $TestHelperZip)) { "TestHelper zip missing: $TestHelperZip"; exit 1 }
if ((Get-FileHash $TestHelperZip -Algorithm SHA256).Hash -ne $TestHelperSha256) { "TestHelper zip hash differs from the pinned $TestHelperSha256; not starting"; exit 1 }

$GameRoot = 'M:\Satismod\GameCopy-1.2.5.1'
$ModsDir = "$GameRoot\FactoryGame\Mods"
$T = "$ModsDir\OpenStations"
$TH = "$ModsDir\TestHelper"   # host and client run from this one install, so both sides have it
$HostUserDir = 'M:\Satismod\OpenStationsClientUser'     # the showcase's user folder (its settings skip first-run prompts)
$ClientUserDir = 'M:\Satismod\OpenStationsMPClientUser'
$SaveDir = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'FactoryGame\Saved\SaveGames') -Directory -ErrorAction SilentlyContinue |
  Where-Object { $_.Name -match '^\d+$' } |
  Sort-Object { (Get-ChildItem $_.FullName -Filter *.sav -File -ErrorAction SilentlyContinue | Measure-Object LastWriteTime -Maximum).Maximum } -Descending |
  Select-Object -First 1 -ExpandProperty FullName
if (-not $SaveDir) { 'could not find the save folder (SaveGames\<account id>)'; exit 1 }
$HostLog = "$HostUserDir\Saved\Logs\FactoryGame.log"
$ClientLog = "$ClientUserDir\Saved\Logs\FactoryGame.log"
$Session = 'OpenStationsMPHost'   # unique: autosaves go to OpenStationsMPHost_autosave_N and never touch a real session
# The world the host saves at the end (input of the dedicated server tests), one per mode.
$SaveName = if ($Mode -eq 'showcase') { 'OSMPTest' } else { "OSMPTest_$Mode" }
$ShotDir = "$OutDir\shots"
$FilmDir = "$OutDir\film"
if (Test-Path $FilmDir) { Remove-Item -LiteralPath $FilmDir -Recurse -Force }
$DonePattern = if ($Mode -eq 'showcase') { 'OPENSTATIONS SHOWCASE DONE' } else { 'OPENSTATIONS FILM DONE' }
$ClientShotDir = "$ShotDir\client"
New-Item -ItemType Directory -Force $OutDir, $ShotDir, $ClientShotDir, $HostUserDir | Out-Null
Get-ChildItem $ShotDir, $ClientShotDir -Filter *.png | Remove-Item -Force
if (Test-Path (Join-Path $SaveDir "$SaveName.sav")) { "$SaveName.sav already exists in the save folder (left over?); not starting"; exit 1 }
# A fresh client user folder gets the host's settings (no first-run prompts in the way).
if (-not (Test-Path "$ClientUserDir\Saved\Config")) {
  New-Item -ItemType Directory -Force "$ClientUserDir\Saved" | Out-Null
  Copy-Item -Recurse "$HostUserDir\Saved\Config" "$ClientUserDir\Saved\Config"
  "client settings copied from the host's user folder"
}
# Both instances (and GameCopy's crash reporter) run from the same install.
function Get-Game { Get-Process -Name 'FactoryGameSteam-Win64-Shipping', 'FactoryGameSteam', 'CrashReportClient' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$GameRoot\*" } }
. "$PSScriptRoot\ostest_common.ps1"

$modsBefore = (Get-ChildItem $ModsDir -Directory).Name
$before = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
"[$(Get-Date -Format HH:mm:ss)] mods before: $($modsBefore -join ', ')"
$ConfigsDir = "$GameRoot\FactoryGame\Configs"
$ConfigsBak = "$OutDir\Configs.bak"
if (Test-Path $ConfigsBak) { Remove-Item -LiteralPath $ConfigsBak -Recurse -Force }
if (Test-Path $ConfigsDir) { Copy-Item -LiteralPath $ConfigsDir -Destination $ConfigsBak -Recurse -Force }
$configsHash = if (Test-Path $ConfigsDir) { Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" } } else { @() }
if (Test-Path $T) { 'OpenStations is already installed in GameCopy (left over?); not starting'; exit 1 }
if (Test-Path $TH) { 'TestHelper is already installed in GameCopy (left over, or another run?); not starting'; exit 1 }
$serverList = Save-ServerList  # before the launch; put back in the finally block
$result = 'TIMEOUT'
$crash = 'Fatal error|Assertion failed|Unhandled Exception'
try {
  # Inside the try: a failed install is cleaned up by the restore below (neither folder existed before).
  Expand-Archive -Path $Zip -DestinationPath $T
  "installed $Zip ($((Get-Item $Zip).Length) B, SHA-256 $((Get-FileHash $Zip -Algorithm SHA256).Hash))"
  Expand-Archive -Path $TestHelperZip -DestinationPath $TH
  "installed TestHelper ($TestHelperSha256)"
  foreach ($log in $HostLog, $ClientLog) { if (Test-Path $log) { Remove-Item -LiteralPath $log -Force } }
  $start = Get-Date
  $hostArgs = @("-ExecCmds=`"open Persistent_Level?sessionName=${Session}?skipOnboarding?listen`"", '-windowed', '-ResX=1280', '-ResY=720',
    "-userdir=$HostUserDir", '-nosplash', '-TestHelperNoActivate', "-OpenStationsShotDir=$ShotDir", '-OpenStationsShowcasePlayers=2')
  $hostArgs += "-OpenStationsShowcaseSave=$SaveName"
  $hostArgs += if ($Mode -eq 'showcase') { @('-OpenStationsDevShowcase') }
    else { @('-OpenStationsDevFilm', "-OpenStationsFilm$((Get-Culture).TextInfo.ToTitleCase($Mode))", "-OpenStationsFilmDir=$FilmDir") }
  "host mode: $Mode"
  $p = Start-Process -FilePath "$GameRoot\FactoryGameSteam.exe" -ArgumentList $hostArgs -PassThru
  "host launched pid $($p.Id) at $($start.ToString('HH:mm:ss'))"
  $client = $null
  $deadline = $start.AddSeconds($WaitSeconds)
  $lastLogLength = -1; $lastLogChange = Get-Date
  $lowReadings = 0; $lowest = Get-FreeMemory
  while ((Get-Date) -lt $deadline) {
    Hide-GameWindows $GameRoot
    $mem = Get-FreeMemory
    $lowest = [pscustomobject]@{ Ram = [math]::Min($lowest.Ram, $mem.Ram); Commit = [math]::Min($lowest.Commit, $mem.Commit) }
    if ($mem.Ram -lt $FloorRamGB -or $mem.Commit -lt $FloorCommitGB) { $lowReadings++ } else { $lowReadings = 0 }
    if ($lowReadings -ge 3) { $result = 'MEMORY LOW'; "free RAM {0:N1} GB, commit {1:N1} GB: stopping the games" -f $mem.Ram, $mem.Commit; break }
    $dialog = Find-GameDialog $GameRoot
    if ($dialog) { $result = 'DIALOG'; "dialog window: $dialog"; break }
    if (Test-Path $HostLog) {
      $len = (Get-Item $HostLog).Length
      if ($len -ne $lastLogLength) { $lastLogLength = $len; $lastLogChange = Get-Date }
      elseif (((Get-Date) - $lastLogChange).TotalSeconds -gt 240) { $result = 'STALLED'; "host log unchanged for 240 s"; break }
      # The host's world is up and the showcase waits for players: start the client.
      if (-not $client -and (Select-String -Path $HostLog -Pattern '(Showcase|Film): waiting for 2 players' -Quiet)) {
        $client = Start-Process -FilePath "$GameRoot\FactoryGameSteam.exe" -PassThru -ArgumentList @("-userdir=$ClientUserDir", '-windowed', '-ResX=1280',
          '-ResY=720', '-nosplash', '-TestHelperNoActivate', '-OpenStationsClientWatch', "-OpenStationsShotDir=$ClientShotDir", '-ExecCmds="open 127.0.0.1:7777"')
        "[$(Get-Date -Format HH:mm:ss)] host waits for players; client launched pid $($client.Id)"
      }
      if (Select-String -Path $HostLog -Pattern $DonePattern -Quiet) { $result = 'DONE'; Start-Sleep -Seconds 8; break }
      if (Select-String -Path $HostLog -Pattern $crash -Quiet) { $result = 'HOST CRASH'; break }
    }
    if ((Test-Path $ClientLog) -and (Select-String -Path $ClientLog -Pattern $crash -Quiet)) { $result = 'CLIENT CRASH'; break }
    if (-not (Get-Game) -and (Get-Date) -gt $start.AddSeconds(60)) { $result = 'EXITED'; break }
    Start-Sleep -Seconds 3
  }
  if ($result -eq 'DONE' -and (Select-String -Path $HostLog -Pattern $crash -Quiet)) { $result = 'HOST CRASH' }
  if ($result -eq 'DONE' -and (Test-Path $ClientLog) -and (Select-String -Path $ClientLog -Pattern $crash -Quiet)) { $result = 'CLIENT CRASH' }
  "result: $result after $([int]((Get-Date) - $start).TotalSeconds) s"
  "lowest free memory during the run: RAM {0:N1} GB, commit {1:N1} GB" -f $lowest.Ram, $lowest.Commit
  # Keep the saved world for the dedicated server tests, then delete every test save while the game still runs.
  $saved = Join-Path $SaveDir "$SaveName.sav"
  if (Test-Path $saved) { Copy-Item -LiteralPath $saved -Destination "$OutDir\$SaveName.sav" -Force; "kept $SaveName.sav in $OutDir ($((Get-Item $saved).Length) B)" }
  Get-ChildItem $SaveDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "${Session}*.sav" -or $_.Name -eq "$SaveName.sav" } |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save (game running): $($_.Name)" }
  Start-Sleep -Seconds 2
}
finally {
  $null = Stop-GameAndWait { Get-Game }
  $ErrorActionPreference = 'Continue'
  Restore-ServerList $serverList { Get-Game }
  Get-ChildItem $SaveDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "${Session}*.sav" -or $_.Name -eq "$SaveName.sav" } |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save: $($_.Name)" }
  if (Get-Game) { 'GameCopy still running; NOT removing the mod' }
  elseif (Test-Path $T) { Remove-Item -LiteralPath $T -Recurse -Force; 'removed OpenStations from GameCopy' }
  if (-not (Get-Game) -and (Test-Path $TH)) { Remove-Item -LiteralPath $TH -Recurse -Force; 'removed TestHelper from GameCopy' }
  Copy-Item $HostLog "$OutDir\FactoryGame-host.log" -Force -ErrorAction SilentlyContinue
  Copy-Item $ClientLog "$OutDir\FactoryGame-client.log" -Force -ErrorAction SilentlyContinue
  Copy-Item $HostLog "$OutDir\FactoryGame.log" -Force -ErrorAction SilentlyContinue   # the runner's game log (crash lines, results)
  if (-not (Get-Game) -and (Test-Path $ConfigsBak)) {
    if (Test-Path $ConfigsDir) { Remove-Item -LiteralPath $ConfigsDir -Recurse -Force }
    Copy-Item -LiteralPath $ConfigsBak -Destination $ConfigsDir -Recurse -Force
    $configsNow = Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" }
    "GameCopy Configs restored: $(if (Compare-Object @($configsHash) @($configsNow)) { 'DIFFERS FROM THE START!' } else { "byte-identical ($(@($configsNow).Count) files)" })"
  }
}
$modsAfter = (Get-ChildItem $ModsDir -Directory).Name
"mods after: $($modsAfter -join ', ') $(if (Compare-Object $modsBefore $modsAfter) { '(DIFFERS!)' } else { '(same as before)' })"
"--- host: players, builds, LIGHTS, save:"
Select-String -Path "$OutDir\FactoryGame-host.log" -Pattern 'Showcase: (starting|moved)|LIGHTS |SHOWCASE SAVED|OPENSTATIONS SHOWCASE DONE|AIM MISS|WRONG CLASS|LAYOUT (PASS|FAIL)' -ErrorAction SilentlyContinue |
  Where-Object { $_.Line -notmatch 'LogOpenStations: \[Dev\]' } | ForEach-Object { $_.Line }
"--- client: join, deck cuts and every [OSClient] view change:"
Select-String -Path "$OutDir\FactoryGame-client.log" -Pattern '\[OSClient\]|Welcomed by server|NMT_Failure|PendingConnectionFailure|Runtime slice: |meshes rebuilt' -ErrorAction SilentlyContinue |
  ForEach-Object { $_.Line }
"--- loaders: host TRAIN/SLIDE results, then every slide the client saw:"
Select-String -Path "$OutDir\FactoryGame-host.log" -Pattern '\[Dev\] (TRAIN \S+ (PASS|FAIL)|SLIDE \S+ (PASS|FAIL)|CRANE \S+ (PASS|FAIL)|SLIDE DONE|CRANE DONE|TRAIN (SKIPPED|BUILD FAIL)|(Showcase|Film): (starting|moved))' -ErrorAction SilentlyContinue |
  Where-Object { $_.Line -match 'LogOpenStations' } | ForEach-Object { $_.Line }
Select-String -Path "$OutDir\FactoryGame-client.log" -Pattern '\[OSClient\] (SLIDE|TRANSFER)|Client_' -ErrorAction SilentlyContinue | ForEach-Object { $_.Line }
"client shots: $(@(Get-ChildItem $ClientShotDir -Filter *.png -ErrorAction SilentlyContinue).Count) in $ClientShotDir"
"--- TestHelper focus lines (host, then client):"
foreach ($log in "$OutDir\FactoryGame-host.log", "$OutDir\FactoryGame-client.log") {
  Select-String -Path $log -Pattern 'TESTHELPER focus' -ErrorAction SilentlyContinue | Select-Object -First 20 | ForEach-Object { $_.Line }
}
"--- errors worth a look (host, then client):"
foreach ($log in "$OutDir\FactoryGame-host.log", "$OutDir\FactoryGame-client.log") {
  Select-String -Path $log -Pattern 'Fatal|Assertion|Ensure|LogOpenStations: (Error|Warning)|Accessed None' -ErrorAction SilentlyContinue | Select-Object -First 20 | ForEach-Object { $_.Line }
}
$after = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
"--- save folder diff (empty = unchanged):"; Compare-Object $before $after -Property Name, Length, LastWriteTime | Format-Table | Out-String
if ($result -ne 'DONE') { "exit 2: result $result"; exit 2 }
if (-not (Select-String -Path "$OutDir\FactoryGame-client.log" -Pattern '\[OSClient\] players 2' -Quiet -ErrorAction SilentlyContinue)) { 'exit 3: the client never saw 2 players'; exit 3 }
"--- the pieces as the host and the client show them:"
if ($Mode -eq 'showcase') {
  python "$PSScriptRoot\compare_pieceviews.py" "$OutDir\FactoryGame-host.log" "$OutDir\FactoryGame-client.log"
  if ($LASTEXITCODE -ne 0) { 'exit 4: the client shows some pieces differently'; exit 4 }
}
exit 0
