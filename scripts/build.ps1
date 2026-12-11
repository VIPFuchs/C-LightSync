param(
  [ValidateSet('config','compile','upload','logs')][string]$Action='compile',
  [string]$Python,
  [string]$Port
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $Python) { $Python = Join-Path $root '.venv/Scripts/python.exe' }
if (-not (Test-Path $Python)) { throw 'Create the Python environment or pass -Python.' }
if (-not (Test-Path L:\)) { subst L: $root }
$marker = Join-Path $root 'config/c-lightsync.yaml'
if (-not (Test-Path 'L:/config/c-lightsync.yaml') -or
    (Get-FileHash $marker).Hash -ne (Get-FileHash 'L:/config/c-lightsync.yaml').Hash) {
    throw 'L: maps to another project.'
}
$env:ESPHOME_DATA_DIR = 'L:/.esphome'
$env:PYTHONUTF8 = '1'
$env:PYTHONPATH = 'L:/scripts/path-shim'
$env:CROWN_PROJECT_ALIAS = 'L:'
$arguments = @($Action, 'L:/config/c-lightsync.yaml')
if ($Port) { $arguments += @('--device', $Port) }
Push-Location L:\
try { & $Python 'L:/scripts/run_esphome.py' @arguments; exit $LASTEXITCODE }
finally { Pop-Location }
