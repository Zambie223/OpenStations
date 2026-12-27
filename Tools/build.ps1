# Builds Open Stations in its own project copy (adapted from sfmod-tickopt\build_tickopt.ps1).
#   -Step editor   : compiles the editor target (needed by the asset step and by the cook)
#   -Step assets   : runs Tools\create_assets.py, then Tools\verify_assets.py, headlessly in the editor
#   -Step package  : Alpakit PackagePlugin (Win64 client + Win64/Linux server) into Saved\ArchivedPlugins\OpenStations
#   -Step all      : editor, assets, package
#   -NoLinux       : skip the Linux server build (faster dev iterations)
#   -Release       : refuse to run unless the module's bDevCommands is false
# Output goes to the log given by -Log (one per run), so the build-progress window can follow it.
# Success: last line "=== Open Stations build finished OK"; failure: "=== FAILED ..." and a non-zero exit code.
param(
    [ValidateSet('editor', 'assets', 'package', 'all')][string]$Step = 'all',
    [switch]$NoLinux,
    [switch]$Release,
    [string]$Root = 'M:\Satismod\sfmod-openstations',
    [string]$Log = 'M:\Satismod\BuildTemp\openstations_build.log'
)
$ErrorActionPreference = 'Stop'
$Project = "$Root\FactoryGame.uproject"
$Engine = 'M:\Program Files\Unreal Engine - CSS'
$ModRoot = "$Root\Mods\OpenStations"
$EditorCmd = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

# Linker temp files are recorded in PDBs; keep them off C:\Users\<name>.
$env:TEMP = 'M:\Satismod\BuildTemp'
$env:TMP = $env:TEMP
# Machine variable; shells started before it was set do not inherit it.
$env:LINUX_MULTIARCH_ROOT = [Environment]::GetEnvironmentVariable('LINUX_MULTIARCH_ROOT', 'Machine')

function Write-Log([string]$Line) { $Line | Out-File -FilePath $Log -Append -Encoding utf8 }
function Fail([string]$Reason) { Write-Log "=== FAILED: $Reason"; exit 1 }

function Invoke-Logged([string]$Exe, [string[]]$Arguments, [switch]$NoFail) {
    Write-Log "=== $(Get-Date -Format s) $Exe $($Arguments -join ' ')"
    # Continue: in Windows PowerShell 5.1 a native program's stderr lines become error records, which Stop would turn into a throw.
    $ErrorActionPreference = 'Continue'
    & $Exe @Arguments 2>&1 | ForEach-Object { "$_" } | Out-File -FilePath $Log -Append -Encoding utf8
    $code = $LASTEXITCODE
    if ($code -ne 0 -and -not $NoFail) { Fail "exit code $code from $(Split-Path $Exe -Leaf)" }
    return $code
}

function Read-SharedPchs([string]$Pattern) {
    # On a cold file cache cl.exe page-faults the multi-GB shared PCHs in 4 KB random reads off the M: hard disk and
    # stalls for 20+ minutes. Reading each one sequentially first avoids that. (A fresh project has none yet.)
    Get-ChildItem $Pattern -ErrorAction SilentlyContinue | ForEach-Object {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $stream = [IO.File]::OpenRead($_.FullName)
        try { $buffer = New-Object byte[] (8MB); while ($stream.Read($buffer, 0, $buffer.Length) -gt 0) { } } finally { $stream.Dispose() }
        Write-Log "=== pre-read $($_.Name) ($([math]::Round($_.Length / 1GB, 2)) GB) in $([int]$sw.Elapsed.TotalSeconds) s"
    }
}

# Runs one editor Python script headlessly. Its output only reaches Saved\Logs\FactoryGame.log (not stdout), and the
# commandlet can exit 0 even when the script raised, so success is decided by a marker line the script logs.
# The editor auto-launches a Zen DDC server and leaves it shutting down when it exits. An editor started in that window
# finds it read-only and asserts (dev74: "Assertion failed: !m_IsReadOnly", ZenServerState.cpp, exit 3, when
# verify_assets started 1 s after create_assets). Wait for the zenserver our editor started to exit; one still up after
# 60 s (shared with something else) is noted and left alone.
function Wait-ZenServerExit([datetime]$Since) {
    $deadline = (Get-Date).AddSeconds(60)
    while ((Get-Date) -lt $deadline) {
        $mine = @(Get-Process zenserver -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -ge $Since })
        if ($mine.Count -eq 0) { return }
        Start-Sleep -Milliseconds 500
    }
    Write-Log "=== note: zenserver still running 60 s after the editor exited; going on"
}

function Invoke-EditorScript([string]$Script, [string]$SuccessMarker) {
    $editorLog = "$Root\Saved\Logs\FactoryGame.log"
    $started = Get-Date
    # r.AOAsyncBuildQueue=0: mesh distance fields build inline instead of on a worker. A worker still building one while
    # the next build of the same mesh cancelled it crashed the editor in MeshUtilities (dev41, dev44, dev144, rel014).
    # The CVar is read-only, so it can only come from an ini; create_assets.py checks that it took.
    $code = Invoke-Logged $EditorCmd @($Project, '-run=pythonscript', "-script=$Script", '-unattended', '-nullrhi', '-nosplash', '-nop4',
        '-ini:Engine:[ConsoleVariables]:r.AOAsyncBuildQueue=0') -NoFail
    Wait-ZenServerExit $started
    # The editor log is kept even when the editor crashed (dev41 and dev44's create_assets crashes left none), but only
    # this run's: an older one would mislead.
    $copy = [IO.Path]::ChangeExtension($Log, ".$([IO.Path]::GetFileNameWithoutExtension($Script)).editor.log")
    if ((Test-Path $editorLog) -and (Get-Item $editorLog).LastWriteTime -ge $started) { Copy-Item $editorLog $copy -Force }
    elseif ($code -ne 0) { Fail "exit code $code from $(Split-Path $EditorCmd -Leaf), and it wrote no editor log" }
    else { Fail "$(Split-Path $Script -Leaf): the editor log was not written this run (exit code $code)" }
    if ($code -ne 0) {
        Select-String -Path $copy -Pattern 'Error:|Traceback|RuntimeError|\[OpenStations\]' | Select-Object -Last 30 | ForEach-Object { Write-Log "    $($_.Line)" }
        Fail "exit code $code from $(Split-Path $EditorCmd -Leaf) (editor log: $copy)"
    }
    $ours = @(Select-String -Path $copy -Pattern '\[OpenStations\]' | ForEach-Object { $_.Line })
    $ours | Select-Object -Last 60 | ForEach-Object { Write-Log "    $_" }
    if (-not ($ours | Where-Object { $_ -match [regex]::Escape($SuccessMarker) })) {
        Select-String -Path $copy -Pattern 'Error:|Traceback|RuntimeError' | Select-Object -First 20 | ForEach-Object { Write-Log "    $($_.Line)" }
        Fail "$(Split-Path $Script -Leaf) did not log '$SuccessMarker' (editor log: $copy)"
    }
    Write-Log "=== $(Split-Path $Script -Leaf): $SuccessMarker"
}

"=== Open Stations build started $(Get-Date -Format s) (step $Step, root $Root)" | Out-File -FilePath $Log -Encoding utf8

$buildCs = Get-Content "$ModRoot\Source\OpenStations\OpenStations.Build.cs" -Raw
if ($Release -and $buildCs -notmatch 'const bool bDevCommands = false;') { Fail 'release build requested but bDevCommands is not false' }
Write-Log "=== dev commands: $(if ($buildCs -match 'const bool bDevCommands = true;') { 'ON' } else { 'off' })"

if ($Step -in 'editor', 'all') {
    Read-SharedPchs "$Root\Intermediate\Build\Win64\x64\FactoryEditor\Development\*\SharedPCH.*.pch"
    $null = Invoke-Logged "$Engine\Engine\Build\BatchFiles\Build.bat" @('FactoryEditor', 'Win64', 'Development', "-Project=$Project", '-WaitMutex', '-NoHotReloadFromIDE')
}

if ($Step -in 'assets', 'all') {
    # Content is build output (git-ignored): regenerate it from scratch so nothing stale (e.g. a renamed component)
    # survives from an earlier run.
    if (Test-Path "$ModRoot\Content") { Remove-Item -LiteralPath "$ModRoot\Content" -Recurse -Force; Write-Log "=== removed the old generated Content" }

    Invoke-EditorScript "$ModRoot\Tools\create_assets.py" 'CREATE ASSETS DONE'
    Invoke-EditorScript "$ModRoot\Tools\verify_assets.py" 'VERIFY PASS'
}

if ($Step -in 'package', 'all') {
    # GPL-3.0: the license text ships with the binaries. Alpakit stages Resources\ into every zip (Config\Alpakit.ini),
    # so the root LICENSE is copied there (a build product, gitignored; the root file is the only source).
    Copy-Item -LiteralPath "$ModRoot\LICENSE" -Destination "$ModRoot\Resources\LICENSE.txt" -Force
    Write-Log "=== LICENSE copied to Resources\LICENSE.txt for the zips"
    Read-SharedPchs "$Root\Intermediate\Build\Win64\x64\*\Shipping\*\SharedPCH.*.pch"
    $ServerPlatforms = if ($NoLinux) { 'Win64' } else { 'Win64+Linux' }
    $Arguments = @("-ScriptsForProject=$Project", 'PackagePlugin', "-Project=$Project", '-DLCName=OpenStations', '-build',
        '-platform=Win64', '-server', "-serverplatform=$ServerPlatforms", '-nocompileeditor', '-installed', '-utf8output', '-WaitForUATMutex')
    # This engine distribution can only build game targets in Shipping (Development fails at makefile creation).
    $Arguments += @('-clientconfig=Shipping', '-serverconfig=Shipping')
    $null = Invoke-Logged "$Engine\Engine\Build\BatchFiles\RunUAT.bat" $Arguments
    $archive = "$Root\Saved\ArchivedPlugins\OpenStations"
    Get-ChildItem "$archive\*.zip" -ErrorAction SilentlyContinue | ForEach-Object {
        Write-Log ("=== output {0}: {1:N0} bytes, {2:s}, SHA-256 {3}" -f $_.Name, $_.Length, $_.LastWriteTime, (Get-FileHash $_.FullName -Algorithm SHA256).Hash)
    }
}

Write-Log "=== Open Stations build finished OK $(Get-Date -Format s)"
