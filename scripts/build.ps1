# Build mda-vibe from Windows. The vendored SDK's build.sh expects python3; on
# Windows that name can be a Microsoft Store alias, so point it at real python.exe.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$shimDir = Join-Path $root 'tools\shim'
$shim = Join-Path $shimDir 'python3.exe'

$python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $python) {
  throw 'python was not found on PATH. Install Python 3 first.'
}
$sh = (Get-Command sh -ErrorAction SilentlyContinue).Source
if (-not $sh) {
  throw 'sh was not found on PATH. Install Git for Windows or MSYS2 first.'
}
$zig = (Get-Command zig -ErrorAction SilentlyContinue).Source
if (-not $zig) {
  throw 'zig was not found on PATH. Install Zig 0.13.0 first.'
}

New-Item -ItemType Directory -Force $shimDir | Out-Null
Copy-Item $python $shim -Force

$env:PATH = "$shimDir;$env:PATH"
$env:ZIG = $zig
Push-Location (Join-Path $root 'sdk')
try {
  sh tools/build.sh ../firmware/mda-vibe
  python3 scripts/package.py
  if ($LASTEXITCODE -ne 0) { throw "licence packaging failed" }
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
  Pop-Location
}
