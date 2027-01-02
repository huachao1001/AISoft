param(
    [string]$Mingw = "D:\Software\msys64\mingw64\bin",
    [string]$Python = "D:\Software\miniconda3\python.exe",
    [string]$Build,
    [string]$Output
)
$ErrorActionPreference = "Stop"
if (!$Build) { $Build = Join-Path $PSScriptRoot "build\remote" }
if (!$Output) { $Output = Join-Path $PSScriptRoot "dist\remote" }
$Service = Join-Path $PSScriptRoot "server\dist"
$OriginalPath = $env:PATH
function Invoke-CodevBuild {
    param([string]$Tool, [string[]]$Arguments)
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed ($LASTEXITCODE)" }
}
try {
    New-Item -ItemType Directory -Path $Output, $Service -Force | Out-Null
    Invoke-CodevBuild $Python @((Join-Path $PSScriptRoot 'client\build_dist.py'), '--output', (Join-Path $Output 'Codev.exe'))
    $env:PATH = "$Mingw;$OriginalPath"
    Invoke-CodevBuild cmake @('-G','Ninja','-S',$PSScriptRoot,'-B',$Build,'-DCMAKE_BUILD_TYPE=Release',"-DCMAKE_PREFIX_PATH=$(Split-Path -Parent $Mingw)")
    Invoke-CodevBuild cmake @('--build',$Build,'-j','3')
    Copy-Item -LiteralPath (Join-Path $Build 'gateway\codev-gateway.exe') -Destination $Output
    Copy-Item -LiteralPath (Join-Path $Build 'server\codev-server.exe') -Destination $Service
    foreach ($dest in @($Output,$Service)) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'protocol\frp\LICENSE-frp.txt') -Destination $dest -Force
        foreach ($dll in @('libssl-3-x64.dll','libcrypto-3-x64.dll','libgcc_s_seh-1.dll','libstdc++-6.dll','libwinpthread-1.dll')) {
            Copy-Item -LiteralPath (Join-Path $Mingw $dll) -Destination $dest
        }
    }
    Copy-Item -LiteralPath (Join-Path $Mingw 'libsqlite3-0.dll') -Destination $Service
    Write-Output "Desktop: $Output"
    Write-Output "Server: $Service"
} finally {
    $env:PATH = $OriginalPath
}
