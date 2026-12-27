# GAME slot: Modular Stations -> Open Stations conversion test on a COPY of a real modded save, in GameCopy-1.2.5.1.
# - The copy gets a unique same-length session name (rename_session.py), so its autosaves never touch a real session.
# - GameCopy's own mods (except SML) are parked; the save's mod set (-ModsDir, downloaded Windows targets) and our
#   build are installed for the test; afterwards the original mod set is put back and checked.
# - Launches off-screen with -OpenStationsDevStatusAfterLoad, waits for "OPENSTATIONS STATUS DONE" plus the first
#   autosave (the converted save, kept for a second-load check), then deletes every test save while the game runs.
# No real input is used. Usage (all paths on M:):
#   convert_test.ps1 -Source <save copy> -OldSession "<session in save>" -NewSession <same length> -ModsDir <dir>
#                    [-Without Ref1,Ref2] [-Zip <our Windows zip>] [-Tag t1] [-WaitSeconds 1500]
#                    [-Extra <zip>,<zip>] [-ShotAt x/y/z;x/y/z]
# Conversion is a Mod Option (default off): this writes Configs\OpenStations.cfg with it ON, or OFF with -ConversionOff
# (the players-who-use-both case: nothing may convert). Configs are restored afterwards either way.
# -Extra installs more mod zips (e.g. the original mod, to survey its layouts without converting: our converter stays
# off while it is enabled). -ShotAt surveys those points after load (buildables within 40 m + two screenshots each).
param(
  [Parameter(Mandatory)][string]$Source,
  [Parameter(Mandatory)][string]$OldSession,
  [Parameter(Mandatory)][string]$NewSession,
  [Parameter(Mandatory)][string]$ModsDir,
  [string[]]$Without = @(),
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-Windows.zip',
  [string]$Tag = 't1',
  [int]$WaitSeconds = 1500,
  [string]$OutRoot = 'M:\Satismod\BuildTemp\openstations-tests\convert',
  [string[]]$Extra = @(),
  [string]$ShotAt = '',
  [switch]$ConversionOff,
  # TestHelper (Misc Mods, dev/test only) with -TestHelperNoActivate: the test game never takes the user's focus
  # (the test focus guard). Installed for the run only; the hash is pinned.
  [string]$TestHelperZip = 'M:\Satismod\sfmod-fixes\Saved\ArchivedPlugins\TestHelper\TestHelper-0.1.0-dev.7-Windows.zip',
  [string]$TestHelperSha256 = '1F60CE7D7EFB8AE0D26C16ED2D85E605481AE70AB2B50E1A671A2AA91FC0D657'
)
$ErrorActionPreference = 'Stop'
# Under `powershell -File`, -Without A,B arrives as ONE string "A,B" (t2 installed both mods anyway): split it.
$Without = @($Without | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Extra = @($Extra | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if ($OldSession.Length -ne $NewSession.Length) { 'session names must have the same length'; exit 1 }
if (Get-Process -Name 'FactoryGameSteam*', 'FactoryServer*', 'UnrealEditor*' -ErrorAction SilentlyContinue) { 'a game, server or editor is running; not starting'; exit 1 }
foreach ($p in @($Source, $Zip, $ModsDir) + $Extra) { if (-not (Test-Path $p)) { "missing: $p"; exit 1 } }
if (-not (Test-Path $TestHelperZip)) { "TestHelper zip missing: $TestHelperZip"; exit 1 }
if ((Get-FileHash $TestHelperZip -Algorithm SHA256).Hash -ne $TestHelperSha256) { "TestHelper zip hash differs from the pinned $TestHelperSha256; not starting"; exit 1 }

$GameRoot = 'M:\Satismod\GameCopy-1.2.5.1'
$Mods = "$GameRoot\FactoryGame\Mods"
$Parked = 'M:\Satismod\BuildTemp\openstations-parked-mods'
$UserDir = 'M:\Satismod\OpenStationsClientUser'
$Cfg = "$UserDir\Saved\Config\Windows"
$GameLog = "$UserDir\Saved\Logs\FactoryGame.log"
$Rename = 'M:\Satismod\sfmod-reloadfromdd\Mods\ReloadFromDD\Tools\tests\rename_session.py'
$Out = "$OutRoot\$Tag"
$ShotDir = "$Out\shots"
$LoadName = "${NewSession}_convtest"
# Save folder found at runtime (no account id in this file).
$SaveDir = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'FactoryGame\Saved\SaveGames') -Directory -ErrorAction SilentlyContinue |
  Where-Object { $_.Name -match '^\d+$' } |
  Sort-Object { (Get-ChildItem $_.FullName -Filter *.sav -File -ErrorAction SilentlyContinue | Measure-Object LastWriteTime -Maximum).Maximum } -Descending |
  Select-Object -First 1 -ExpandProperty FullName
if (-not $SaveDir) { 'could not find the save folder'; exit 1 }
if (Test-Path $Parked) { "parked-mods folder already exists ($Parked): a previous run didn't restore; fix that first"; exit 1 }
if (Test-Path "$Mods\TestHelper") { 'TestHelper is already installed in GameCopy (left over, or another run?); not starting'; exit 1 }
New-Item -ItemType Directory -Force $Out, $ShotDir, $UserDir | Out-Null
# The game and GameCopy's own crash reporter (after a crash it keeps the mod's DLL locked).
function Get-Game { Get-Process -Name 'FactoryGameSteam-Win64-Shipping', 'FactoryGameSteam', 'CrashReportClient' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$GameRoot\*" } }
. "$PSScriptRoot\ostest_common.ps1"

$before = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
if ($before | Where-Object { $_.Name -like "$NewSession*" }) { "the save folder already has $NewSession* files; pick another session name"; exit 1 }
$modsBefore = (Get-ChildItem $Mods -Directory).Name
"[$(Get-Date -Format HH:mm:ss)] mods before: $($modsBefore -join ', ')"

# SML re-saves every mod's config on load: byte-copy GameCopy's Configs now and put it back at the end.
$ConfigsDir = "$GameRoot\FactoryGame\Configs"
$ConfigsBak = "$Out\Configs.bak"
if (Test-Path $ConfigsBak) { Remove-Item -LiteralPath $ConfigsBak -Recurse -Force }
if (Test-Path $ConfigsDir) { Copy-Item -LiteralPath $ConfigsDir -Destination $ConfigsBak -Recurse -Force }
"[$(Get-Date -Format HH:mm:ss)] Configs backed up"
$configsHash = if (Test-Path $ConfigsDir) { Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" } } else { @() }
# After the hash: the restore puts back exactly what was there, so this test file goes away again.
New-Item -ItemType Directory -Force $ConfigsDir | Out-Null
$convertValue = if ($ConversionOff) { 'false' } else { 'true' }
[IO.File]::WriteAllText("$ConfigsDir\OpenStations.cfg", "{`n`t`"ConvertModularStations`": $convertValue`n}`n")
"conversion option: $convertValue (Configs\OpenStations.cfg)"

# 1. Renamed copy of the save into the save folder.
& python -I $Rename $Source "$SaveDir\$LoadName.sav" $OldSession $NewSession
if ($LASTEXITCODE -ne 0) { 'rename_session.py failed'; exit 1 }

$serverList = Save-ServerList  # before the launch; put back in the finally block
$result = 'TIMEOUT'
$gusBackup = $null
try {
  # 2. Park GameCopy's mods (all but SML), install the test set and our build.
  New-Item -ItemType Directory -Force $Parked | Out-Null
  foreach ($m in $modsBefore | Where-Object { $_ -ne 'SML' }) { Move-Item -LiteralPath "$Mods\$m" -Destination "$Parked\$m" }
  Expand-Archive -Path $Zip -DestinationPath "$Mods\OpenStations"
  Expand-Archive -Path $TestHelperZip -DestinationPath "$Mods\TestHelper"
  $installed = @('OpenStations', 'TestHelper')
  foreach ($z in @(Get-ChildItem $ModsDir -Filter *-Windows.zip) + @($Extra | ForEach-Object { Get-Item $_ })) {
    $ref = $z.Name -replace '-[^-]+-Windows\.zip$', ''
    if ($Without -contains $ref) { "skipping $ref (-Without)"; continue }
    Expand-Archive -Path $z.FullName -DestinationPath "$Mods\$ref"
    $installed += $ref
  }
  "installed $($installed.Count) mods (skipped: $($Without -join ', ')): $($installed -join ', ')"

  # 3. Autosave a minute after loading (test userdir only), so the converted save can be kept.
  New-Item -ItemType Directory -Force $Cfg | Out-Null
  if (Test-Path "$Cfg\GameUserSettings.ini") {
    $gusBackup = [IO.File]::ReadAllText("$Cfg\GameUserSettings.ini")
    [IO.File]::WriteAllText("$Cfg\GameUserSettings.ini", ($gusBackup -replace 'mFloatValues=\(\)', 'mFloatValues=(("FG.AutosaveInterval", 60.000000))'))
  }

  if (Test-Path $GameLog) { Remove-Item -LiteralPath $GameLog -Force }
  "[$(Get-Date -Format HH:mm:ss)] prep done, launching"
  $start = Get-Date
  $gameArgs = @("-ExecCmds=`"open Persistent_Level?loadgame=${LoadName}?listen`"", '-windowed', '-ResX=1280', '-ResY=720',
    "-userdir=$UserDir", '-nosplash', '-TestHelperNoActivate', '-OpenStationsDevStatusAfterLoad', "-OpenStationsShotDir=$ShotDir")
  if ($ShotAt) { $gameArgs += "-OpenStationsShotAt=$ShotAt" }
  $p = Start-Process -FilePath "$GameRoot\FactoryGameSteam.exe" -ArgumentList $gameArgs -PassThru
  "launched pid $($p.Id) at $($start.ToString('HH:mm:ss')), loading $LoadName"
  $statusDone = $false; $auto = $null
  $deadline = $start.AddSeconds($WaitSeconds)
  $lastLogLength = -1; $lastLogChange = Get-Date
  while ((Get-Date) -lt $deadline) {
    Hide-GameWindows $GameRoot
    $dialog = Find-GameDialog $GameRoot
    if ($dialog) { $result = 'DIALOG'; "dialog window: $dialog"; break }
    if (Test-Path $GameLog) {
      $len = (Get-Item $GameLog).Length
      if ($len -ne $lastLogLength) { $lastLogLength = $len; $lastLogChange = Get-Date }
      elseif (-not $statusDone -and ((Get-Date) - $lastLogChange).TotalSeconds -gt 180) { $result = 'STALLED'; "game log unchanged for 180 s"; break }
    }
    if (Test-Path $GameLog) {
      if (-not $statusDone -and (Select-String -Path $GameLog -Pattern 'OPENSTATIONS STATUS DONE' -Quiet)) { $statusDone = $true; "status done after $([int]((Get-Date) - $start).TotalSeconds) s" }
      if (Select-String -Path $GameLog -Pattern 'Fatal error|Assertion failed|Unhandled Exception' -Quiet) { $result = 'CRASH'; break }
    }
    $auto = Get-ChildItem $SaveDir -Filter "${NewSession}_autosave_*.sav" -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt $start } | Sort-Object LastWriteTime | Select-Object -Last 1
    if ($statusDone -and $auto) { $result = 'DONE'; Start-Sleep -Seconds 5; break }
    if (-not (Get-Game) -and (Get-Date) -gt $start.AddSeconds(90)) { $result = 'EXITED'; break }
    Start-Sleep -Seconds 3
  }
  "result: $result after $([int]((Get-Date) - $start).TotalSeconds) s"
  if ($auto) { Copy-Item $auto.FullName "$Out\converted_autosave.sav" -Force; "kept the converted autosave ($($auto.Length) B)" }
  $bak = Get-ChildItem $SaveDir -Filter "${LoadName}_before_OpenStations*.sav" -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($bak) { "pre-conversion backup written: $($bak.Name) ($($bak.Length) B, source $((Get-Item "$SaveDir\$LoadName.sav").Length) B)" } else { 'no pre-conversion backup file' }
  Get-ChildItem $SaveDir -Filter "${NewSession}*.sav" -ErrorAction SilentlyContinue | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save (game running): $($_.Name)" }
  Start-Sleep -Seconds 2
}
finally {
  $null = Stop-GameAndWait { Get-Game }
  $ErrorActionPreference = 'Continue'  # from here on, one failed step must not skip the rest of the restore
  Restore-ServerList $serverList { Get-Game }
  Get-ChildItem $SaveDir -Filter "${NewSession}*.sav" -ErrorAction SilentlyContinue | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "removed test save: $($_.Name)" }
  if ($null -ne $gusBackup) { [IO.File]::WriteAllText("$Cfg\GameUserSettings.ini", $gusBackup) }
  Copy-Item $GameLog "$Out\FactoryGame.log" -Force -ErrorAction SilentlyContinue
  if (-not (Get-Game) -and (Test-Path $ConfigsBak)) {
    if (Test-Path $ConfigsDir) { Remove-Item -LiteralPath $ConfigsDir -Recurse -Force }
    Copy-Item -LiteralPath $ConfigsBak -Destination $ConfigsDir -Recurse -Force
    $configsNow = Get-ChildItem $ConfigsDir -Recurse -File | Get-FileHash -Algorithm SHA256 | ForEach-Object { "$($_.Path.Substring($ConfigsDir.Length)) $($_.Hash)" }
    "GameCopy Configs restored: $(if (Compare-Object @($configsHash) @($configsNow)) { 'DIFFERS FROM THE START!' } else { "byte-identical ($(@($configsNow).Count) files)" })"
  }
  if (Get-Game) { 'GameCopy still running; NOT touching its mods' }
  else {
    foreach ($d in Get-ChildItem $Mods -Directory | Where-Object { $_.Name -ne 'SML' -and $modsBefore -notcontains $_.Name }) { Remove-Item -LiteralPath $d.FullName -Recurse -Force }
    if (Test-Path $Parked) {
      foreach ($d in Get-ChildItem $Parked -Directory) { Move-Item -LiteralPath $d.FullName -Destination "$Mods\$($d.Name)" }
      Remove-Item -LiteralPath $Parked -Force
    }
    $modsAfter = (Get-ChildItem $Mods -Directory).Name
    "mods after: $($modsAfter -join ', ') $(if (Compare-Object $modsBefore $modsAfter) { '(DIFFERS!)' } else { '(restored)' })"
  }
}
"--- Open Stations log lines (first 120):"
Select-String -Path "$Out\FactoryGame.log" -Pattern 'LogOpenStations' -ErrorAction SilentlyContinue | Where-Object { $_.Line -notmatch '\] Survey \d+: ' } | Select-Object -First 120 | ForEach-Object { $_.Line }
"--- TestHelper focus lines:"
Select-String -Path "$Out\FactoryGame.log" -Pattern 'TESTHELPER focus' -ErrorAction SilentlyContinue | Select-Object -First 20 | ForEach-Object { $_.Line }
"--- load problems (first 60):"
Select-String -Path "$Out\FactoryGame.log" -Pattern 'Fatal|Assertion|Ensure|Failed to find|Failed to load|missing class|LogSave.*(Warning|Error)|CoreRedirect' -ErrorAction SilentlyContinue | Select-Object -First 60 | ForEach-Object { $_.Line }
"--- screenshots: $((Get-ChildItem $ShotDir -Filter *.png -ErrorAction SilentlyContinue).Name -join ', ')"
$after = Get-ChildItem $SaveDir -File | Select-Object Name, Length, LastWriteTime
"--- save folder diff (empty = unchanged):"; Compare-Object $before $after -Property Name, Length, LastWriteTime | Format-Table | Out-String
