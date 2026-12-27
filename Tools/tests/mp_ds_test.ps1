# GAME slot: runs mp_ds_test.sh (dedicated server + one GameCopy client) for the chain runner, which starts PowerShell
# scripts. -Target windows|linux, -World showcase|crane|over|under (which saved world the server loads).
# Exit code and output are mp_ds_test.sh's; the server's log is also copied to
# FactoryGame.log, where the chain runner looks for a step's results.
param([ValidateSet('windows', 'linux')][string]$Target = 'windows',
  [ValidateSet('showcase', 'crane', 'over', 'under')][string]$World = 'showcase')
$bash = Join-Path $env:ProgramFiles 'Git\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) { "Git Bash not found: $bash"; exit 1 }
$out = "M:\Satismod\BuildTemp\openstations-tests\mp-ds-$Target"
Remove-Item -LiteralPath "$out\FactoryGame.log" -ErrorAction SilentlyContinue
& $bash ("$PSScriptRoot\mp_ds_test.sh" -replace '\\', '/') $Target "--world=$World"
$code = $LASTEXITCODE
if (Test-Path -LiteralPath "$out\FactoryGame-server.log") { Copy-Item -LiteralPath "$out\FactoryGame-server.log" "$out\FactoryGame.log" }
exit $code
