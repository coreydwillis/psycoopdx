# Builds BrainTumbler.exe (C# .NET Framework 4 Fluent UI), psygraphics_d3d9.dll (MSVC x86),
# and the single-file installer platforms/windows/out/Brain_Tumbler_<version>_Windows_Setup.exe + .sha256.
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$repoRoot = (Resolve-Path "..\..").Path
$product = Get-Content "..\shared\product.json" -Raw | ConvertFrom-Json
$version = [string]$product.version
$asmVer = ($version -split '[-+]')[0]
if ($asmVer -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') { $asmVer = "0.9.0.0" }
elseif (($asmVer -split '\.').Count -eq 3) { $asmVer = "$asmVer.0" }

$outDir = Join-Path $PSScriptRoot "out"
$objDir = Join-Path $outDir "obj"
$stageDir = Join-Path $objDir "stage"
if (Test-Path $outDir) { Remove-Item -Recurse -Force $outDir }
New-Item -ItemType Directory -Force -Path $objDir, $stageDir | Out-Null

# Locate Roslyn csc.exe and MSVC x86 tools
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        $vsPath = & $vswhere -latest -products * -property installationPath
    }
}

$csc = $null
if ($vsPath) {
    $cand = Join-Path $vsPath "MSBuild\Current\Bin\Roslyn\csc.exe"
    if (Test-Path $cand) { $csc = $cand }
}
if (-not $csc) {
    $fwCsc = "C:\Windows\Microsoft.NET\Framework\v4.0.30319\csc.exe"
    if (Test-Path $fwCsc) { $csc = $fwCsc }
}
if (-not $csc) { throw "C# compiler (csc.exe) not found." }

$fw = "C:\Windows\Microsoft.NET\Framework\v4.0.30319"
$refs = @(
    "System.dll", "System.Core.dll", "System.Drawing.dll", "System.Windows.Forms.dll",
    "Microsoft.CSharp.dll", "System.IO.Compression.dll", "System.IO.Compression.FileSystem.dll"
) | ForEach-Object { "/reference:$fw\$_" }

$cscBase = @(
    "/nologo", "/target:winexe", "/optimize+", "/warnaserror+", "/platform:anycpu",
    "/win32manifest:$PSScriptRoot\app.manifest", "/win32icon:$PSScriptRoot\AppIcon.ico", "/utf8output"
) + $refs
if ($csc -like "*Roslyn*") { $cscBase += "/langversion:7.3" }

# Generate version constants & assembly metadata from product.json
$verCs = Join-Path $objDir "VersionInfo.generated.cs"
@"
using System.Reflection;

[assembly: AssemblyCompany("Corey Willis")]
[assembly: AssemblyProduct("Brain Tumbler")]
[assembly: AssemblyVersion("$asmVer")]
[assembly: AssemblyFileVersion("$asmVer")]
[assembly: AssemblyInformationalVersion("$version")]

namespace BrainTumbler
{
    static partial class ProductInfo
    {
        public const string Version = "$version";
    }
}
"@ | Set-Content -LiteralPath $verCs -Encoding UTF8

function Invoke-Checked([string]$what, [scriptblock]$cmd) {
    & $cmd
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" }
}

$commonSrc = Get-ChildItem "$PSScriptRoot\common\*.cs" | ForEach-Object { $_.FullName }
$launcherSrc = Get-ChildItem "$PSScriptRoot\launcher\*.cs" | ForEach-Object { $_.FullName }
$setupSrc = Get-ChildItem "$PSScriptRoot\setup\*.cs" | ForEach-Object { $_.FullName }

Write-Host "== Building BrainTumbler.exe ($version)"
$launcherExe = Join-Path $stageDir "BrainTumbler.exe"
Invoke-Checked "BrainTumbler.exe" {
    & $csc @cscBase "/out:$launcherExe" "/resource:$PSScriptRoot\..\..\brain_tumbler\core\hosting-options.json,hosting-options.json" $verCs @commonSrc @launcherSrc
}

# Build 32-bit Windows Direct3D 9 graphics enhancer proxy (psygraphics_d3d9.dll)
# and 32-bit XInput controller proxy (xinput1_3.dll) for 32-bit Psychonauts.exe.
$proxySrc = (Resolve-Path "..\..\native\windows\d3d9_proxy.cpp").Path
$proxyDef = (Resolve-Path "..\..\native\windows\d3d9_proxy.def").Path
$xinputSrc = (Resolve-Path "..\..\native\windows\xinput1_3_proxy.cpp").Path
$xinputDef = (Resolve-Path "..\..\native\windows\xinput1_3_proxy.def").Path
$nativeOutDir = Join-Path $stageDir "native"
New-Item -ItemType Directory -Force -Path $nativeOutDir | Out-Null
$proxyDll = Join-Path $nativeOutDir "psygraphics_d3d9.dll"
$xinputDll = Join-Path $nativeOutDir "xinput1_3.dll"

$vcvars = $null
if ($vsPath) {
    $cand = Join-Path $vsPath "VC\Auxiliary\Build\vcvars32.bat"
    if (Test-Path $cand) { $vcvars = $cand }
}
if ($vcvars) {
    Write-Host "== Building psygraphics_d3d9.dll (x86 for Psychonauts.exe)"
    $cmd = "`"$vcvars`" >nul && cl /nologo /O2 /MT /LD /EHsc `"$proxySrc`" /Fo:`"$objDir\d3d9_proxy.obj`" /Fe:`"$proxyDll`" /link /DEF:`"$proxyDef`" user32.lib kernel32.lib"
    cmd.exe /c $cmd
    if ($LASTEXITCODE -ne 0 -or !(Test-Path $proxyDll)) {
        throw "Failed to compile psygraphics_d3d9.dll (exit $LASTEXITCODE)"
    }
    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $nativeOutDir "psygraphics_d3d9.lib"), (Join-Path $nativeOutDir "psygraphics_d3d9.exp")

    Write-Host "== Building xinput1_3.dll (x86 for Psychonauts.exe)"
    $cmdX = "`"$vcvars`" >nul && cl /nologo /O2 /MT /LD /EHsc `"$xinputSrc`" /Fo:`"$objDir\xinput1_3_proxy.obj`" /Fe:`"$xinputDll`" /link /DEF:`"$xinputDef`" user32.lib kernel32.lib"
    cmd.exe /c $cmdX
    if ($LASTEXITCODE -ne 0 -or !(Test-Path $xinputDll)) {
        throw "Failed to compile xinput1_3.dll (exit $LASTEXITCODE)"
    }
    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $nativeOutDir "xinput1_3.lib"), (Join-Path $nativeOutDir "xinput1_3.exp")

    Write-Host "== Building cut-levels.exe"
    $levelsSrc = (Resolve-Path "..\..\native\levels\cut-levels.cpp").Path
    cmd.exe /c "`"$vcvars`" >nul && cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /W4 /WX `"$levelsSrc`" /Fo:`"$objDir\cut-levels.obj`" /Fe:`"$nativeOutDir\cut-levels.exe`""
    if ($LASTEXITCODE -ne 0) { throw "Failed to compile cut-levels.exe (exit $LASTEXITCODE)" }
} else {
    throw "MSVC x86 toolset not found; required to build psygraphics_d3d9.dll and xinput1_3.dll."
}

# Multiplayer goes in its own folder beside the launcher.
$multiplayer = Join-Path (Split-Path $repoRoot -Parent) "platforms\windows"
$multiplayerStage = Join-Path $multiplayer "out\obj\stage"
Write-Host "== Building multiplayer"
& (Join-Path $multiplayer "build.ps1") | Out-Host
Set-Location $PSScriptRoot
Copy-Item -Recurse $multiplayerStage (Join-Path $stageDir "multiplayer")
foreach ($file in "BrainTumblerMultiplayer.exe", "dinput8.dll", "brain_tumbler_relay.exe") {
    if (-not (Test-Path (Join-Path $stageDir "multiplayer\$file"))) { throw "Multiplayer is missing $file" }
}

Copy-Item (Join-Path $repoRoot "LICENSE") $stageDir
Copy-Item (Join-Path $repoRoot "README.md") $stageDir
Copy-Item (Join-Path $repoRoot "THIRD_PARTY_NOTICES.md") $stageDir

Write-Host "== Packing embedded installer payload"
$payloadZip = Join-Path $objDir "payload.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $payloadZip, [System.IO.Compression.CompressionLevel]::Optimal, $false)

$setupName = "Brain_Tumbler_${version}_Windows_Setup.exe"
$setupExe = Join-Path $outDir $setupName
Write-Host "== Building $setupName"
Invoke-Checked $setupName {
    & $csc @cscBase "/out:$setupExe" "/resource:$payloadZip,payload.zip" $verCs @commonSrc @setupSrc
}

$hash = (Get-FileHash $setupExe -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash *$setupName" | Set-Content -LiteralPath "$setupExe.sha256" -Encoding ASCII
Write-Host ("== Done: {0} ({1:N2} MB) SHA256 {2}" -f $setupExe, ((Get-Item $setupExe).Length / 1MB), $hash)
Get-Item "$outDir\*_Setup.exe*"
