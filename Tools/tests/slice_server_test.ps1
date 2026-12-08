# GAME slot: runtime slicing (deck collision) on the local Windows dedicated server (PatchCheck\DS-new, game 1.2.5.1).
# Installs the WindowsServer zip next to whatever other mods are there (it leaves them alone), starts the server
# hidden with no save (the capture runs at engine start, no world needed), waits for the deck rebuild line
# ("Runtime slice: [0-9]+ of [0-9]+ meshes rebuilt"), then stops the server, removes the mod and restores the
# server's Configs folder (SML rewrites it on load). The server log is copied to -OutDir with a filtered summary.
#   powershell -NoProfile -ExecutionPolicy Bypass -File slice_server_test.ps1 [-Zip <path>] [-WaitSeconds 420]
param(
  [string]$Zip = 'M:\Satismod\sfmod-openstations\Saved\ArchivedPlugins\OpenStations\OpenStations-WindowsServer.zip',
  [int]$WaitSeconds = 420,
  [string]$OutDir = 'M:\Satismod\BuildTemp\openstations-tests\slice-server'
)
$ErrorActionPreference = 'Stop'
$ServerRoot = 'M:\Satismod\PatchCheck\DS-new'
$UserDir = 'M:\Satismod\DedicatedServerUser'
$ModsDir = "$ServerRoot\FactoryGame\Mods"
$T = "$ModsDir\OpenStations"
$ServerLog = "$UserDir\Saved\Logs\FactoryGame.log"
# Get-Server: the server itself (is it still up?). Get-ServerAll: also a crash reporter under DS-new, which can outlive a
# crashed server and hold files, so stopping and the restore wait for it too.
function Get-Server { Get-Process -Name 'FactoryServer*' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$ServerRoot\*" } }
function Get-ServerAll { Get-Process -Name 'FactoryServer*', 'CrashReportClient*', 'crashpad_handler*' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$ServerRoot\*" } }

if (Get-Process -Name 'FactoryGameSteam*', 'FactoryServer*', 'UnrealEditor*' -ErrorAction SilentlyContinue) { 'a game, server or editor is running; not starting'; exit 1 }
if (-not (Test-Path $Zip)) { "zip missing: $Zip"; exit 1 }
if (Test-Path $T) { 'OpenStations is already installed on the server (left over?); not starting'; exit 1 }
New-Item -ItemType Directory -Force $OutDir | Out-Null
"[$(Get-Date -Format HH:mm:ss)] server mods before: $((Get-ChildItem $ModsDir -Directory).Name -join ', ')"

$ConfigsDir = "$ServerRoot\FactoryGame\Configs"
$ConfigsBak = "$OutDir\Configs.bak"
if (Test-Path $ConfigsBak) { Remove-Item -LiteralPath $ConfigsBak -Recurse -Force }
if (Test-Path $ConfigsDir) { Copy-Item -LiteralPath $ConfigsDir -Destination $ConfigsBak -Recurse -Force }
$result = 'TIMEOUT'
try {
  # Inside the try: a partial unzip (disk, locked file) is removed and the Configs restored by the finally block.
  Expand-Archive -Path $Zip -DestinationPath $T
  if (-not (Test-Path "$T\OpenStations.uplugin")) { throw "unexpected zip layout: $T\OpenStations.uplugin missing" }
  "installed $Zip ($((Get-Item $Zip).Length) B, SHA-256 $((Get-FileHash $Zip -Algorithm SHA256).Hash))"
  $start = Get-Date
  Start-Process -FilePath "$ServerRoot\FactoryServer.exe" -WorkingDirectory $ServerRoot -WindowStyle Hidden `
    -ArgumentList '-log', '-unattended', "-userdir=$UserDir", '-multihome=127.0.0.1'
  "[$(Get-Date -Format HH:mm:ss)] server started"
  $deadline = $start.AddSeconds($WaitSeconds)
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Seconds 5
    # The log of THIS run: the engine rotates the previous one away at start, so only trust it once it's newer than $start.
    $fresh = (Test-Path $ServerLog) -and ((Get-Item $ServerLog).LastWriteTime -gt $start)
    if ($fresh) {
      $text = Get-Content -LiteralPath $ServerLog -Raw -ErrorAction SilentlyContinue
      if ($text -match 'Runtime slice: [0-9]+ of [0-9]+ meshes rebuilt') { $result = 'DONE'; break }
      if ($text -match 'Fatal error|Critical error|Unhandled Exception') { $result = 'CRASH'; break }
    }
    if (-not (Get-Server)) { $result = 'SERVER EXITED'; break }
  }
  "[$(Get-Date -Format HH:mm:ss)] result: $result after $([int]((Get-Date) - $start).TotalSeconds) s"
}
catch {
  $result = "SETUP FAILED ($($_.Exception.Message))"
  "[$(Get-Date -Format HH:mm:ss)] $result"
}
finally {
  Get-ServerAll | Stop-Process -Force -ErrorAction SilentlyContinue
  $stopDeadline = (Get-Date).AddSeconds(60)
  while ((Get-ServerAll) -and (Get-Date) -lt $stopDeadline) { Start-Sleep -Seconds 2; Get-ServerAll | Stop-Process -Force -ErrorAction SilentlyContinue }
  if (Get-ServerAll) { "!!! the server (or its crash reporter) is STILL running; OpenStations and the Configs are NOT restored: do it by hand" }
  else {
    Start-Sleep -Seconds 2
    Remove-Item -Recurse -Force $T -ErrorAction SilentlyContinue
    if (Test-Path $ConfigsBak) {
      if (Test-Path $ConfigsDir) { Remove-Item -LiteralPath $ConfigsDir -Recurse -Force }
      Copy-Item -LiteralPath $ConfigsBak -Destination $ConfigsDir -Recurse -Force
    }
    "[$(Get-Date -Format HH:mm:ss)] removed OpenStations, Configs restored; server mods now: $((Get-ChildItem $ModsDir -Directory).Name -join ', ')"
  }
  if (Test-Path $ServerLog) {
    Copy-Item -LiteralPath $ServerLog -Destination "$OutDir\FactoryServer.log" -Force
    Select-String -LiteralPath $ServerLog -Pattern 'LogOpenStations|Fatal|Critical error|Unhandled' |
      ForEach-Object { $_.Line } | Set-Content -LiteralPath "$OutDir\summary.txt" -Encoding utf8
    "summary: $OutDir\summary.txt ($((Get-Content "$OutDir\summary.txt").Count) lines)"
  }
}
"SLICE SERVER TEST $result"
