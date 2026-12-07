# Build + run the standalone AcTerrainMath.h test with MSVC (no UE required). Locates the newest
# installed VC toolchain via vswhere, imports its environment, compiles, and runs against the golden
# vectors. Exit 0 = pass. Used by the terrain-conformance workflow's C++ parity step on Windows.
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Resolve-Path (Join-Path $here "..\..\..")
$include = Join-Path $repo "ue\Plugins\AcBridge\Source\AcBridge\Private"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere not found; install VS with the C++ workload" }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw "no VS install with the C++ toolchain found" }
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"

$src = Join-Path $here "test_ac_terrain_math.cpp"
$golden = Join-Path $here "ac_split_golden.txt"
$exe = Join-Path $env:TEMP "ac_terrain_math_test.exe"

# Compile + run inside the VC environment.
$cmd = "call `"$vcvars`" >nul && cl /nologo /std:c++17 /EHsc /I `"$include`" `"$src`" /Fe:`"$exe`" >nul && `"$exe`" `"$golden`""
& cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) { throw "AcTerrainMath C++ test failed (exit $LASTEXITCODE)" }
Write-Output "AcTerrainMath C++ test: PASS"
