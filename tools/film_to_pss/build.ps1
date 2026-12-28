# Builds film_to_pss.exe (into out\film_to_pss by default) with Visual Studio's own command line; nothing is downloaded.
param([string]$Out = '')
$ErrorActionPreference = 'Stop'
if (-not $Out) { $Out = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'out\film_to_pss' }
$vars = Get-ChildItem 'C:\Program Files*\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat' -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $vars) { throw 'Visual Studio with its C++ tools was not found.' }
New-Item -ItemType Directory -Force $Out | Out-Null
$bat = Join-Path $Out 'build.bat'
Set-Content $bat -Encoding ascii -Value @(
    '@echo off'
    'call "' + $vars.FullName + '" >nul 2>nul'
    'cd /d "' + $Out + '"'
    'cl /nologo /O2 /EHsc /std:c++20 /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS "' + $PSScriptRoot + '\film_to_pss.cpp" /Fe:film_to_pss.exe /link mfplat.lib mfreadwrite.lib mfuuid.lib ole32.lib'
)
cmd /c $bat
if ($LASTEXITCODE -ne 0) { throw 'film_to_pss did not compile.' }
Write-Host (Join-Path $Out 'film_to_pss.exe')
