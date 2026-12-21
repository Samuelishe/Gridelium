[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$downloads = Join-Path $root '.local/downloads'
$tools = Join-Path $root '.local/tools'
$godotVersion = '4.8'
$godotRelease = "https://github.com/godotengine/godot-builds/releases/download/${godotVersion}-stable"
$godotSource = "https://raw.githubusercontent.com/godotengine/godot/${godotVersion}-stable"
$cppVersion = '10.0.1-stable'
$pythonVersion = '3.13.17'
$doctestVersion = '2.4.12'

New-Item -ItemType Directory -Force -Path $downloads, $tools | Out-Null

function Get-VerifiedPackage([string] $Name, [string] $Url, [string] $Sha512) {
    $file = Join-Path $downloads $Name
    if ((Test-Path -LiteralPath $file) -and (Get-FileHash -LiteralPath $file -Algorithm SHA512).Hash -eq $Sha512) {
        return $file
    }
    $partial = "$file.partial"
    Write-Host "Downloading $Name"
    & curl.exe --fail --location --retry 2 --output $partial $Url
    if ($LASTEXITCODE -ne 0) {
        throw "Download failed: $Url"
    }
    if ((Get-FileHash -LiteralPath $partial -Algorithm SHA512).Hash -ne $Sha512) {
        throw "SHA-512 mismatch for $Name"
    }
    Move-Item -LiteralPath $partial -Destination $file -Force
    return $file
}

$godot = Join-Path $tools 'godot'
$editor = Join-Path $godot "Godot_v${godotVersion}-stable_win64_console.exe"
if (-not (Test-Path -LiteralPath $editor)) {
    $checksum = '77434f7784af1cdec189904028a8ba1fe491c101d95eed480f9fe09d960eb33c06bd1115b03f5ad70a644315973b869296eb1cc9b8be45940b0acce4a0dd9b7a'
    $zip = Get-VerifiedPackage "godot-${godotVersion}.zip" "${godotRelease}/Godot_v${godotVersion}-stable_win64.exe.zip" $checksum
    Expand-Archive -LiteralPath $zip -DestinationPath $godot -Force
}
New-Item -ItemType File -Path (Join-Path $godot '._sc_') -Force | Out-Null

$templateDir = Join-Path $godot "editor_data/export_templates/${godotVersion}.stable"
if (-not (Test-Path -LiteralPath (Join-Path $templateDir 'windows_release_x86_64.exe')) -or
    -not (Test-Path -LiteralPath (Join-Path $templateDir 'windows_debug_x86_64.exe'))) {
    $checksum = '1a9f118018565249d83751c9278940b08c1c00bf5c02951a55741a122cefed497fe7178832ec3818b3887f7adab03b0e4f07b0526080325292d2a08679f7e307'
    $archive = Get-VerifiedPackage "godot-${godotVersion}-templates.tpz" "${godotRelease}/Godot_v${godotVersion}-stable_export_templates.tpz" $checksum
    New-Item -ItemType Directory -Force -Path $templateDir | Out-Null
    & tar.exe -xf $archive -C $templateDir --strip-components 1 templates/version.txt templates/windows_debug_x86_64.exe templates/windows_release_x86_64.exe
    if ($LASTEXITCODE -ne 0) {
        throw 'Unable to extract the Windows x64 export templates.'
    }
}

$cpp = Join-Path $tools "godot-cpp-${cppVersion}"
if (-not (Test-Path -LiteralPath (Join-Path $cpp 'gdextension/extension_api-4-8.json'))) {
    $checksum = '251d7dbc3d1a6c6e6b30c55a15cc7302de48b5bf4c2052c173c27b5d2ac86b70e03bb7d89e12aac64884d13945354cd9a0b0e367f22c9d035c12654dd0779feb'
    $zip = Get-VerifiedPackage 'godot-cpp-10.0.1.zip' "https://github.com/godotengine/godot-cpp/archive/refs/tags/${cppVersion}.zip" $checksum
    Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
}

$python = Join-Path $tools 'python'
if (-not (Test-Path -LiteralPath (Join-Path $python 'python.exe'))) {
    $checksum = 'e485000754741cf84c0e0018b59269bff05133cff9dc0cdb250dfc5e6fd714bfa64b1479fd8ab38ee3c1f26c18bb0758cdeea7d3f76b1c4424b0603e8a20e489'
    $zip = Get-VerifiedPackage "python-${pythonVersion}.zip" "https://www.python.org/ftp/python/${pythonVersion}/python-${pythonVersion}-embed-amd64.zip" $checksum
    Expand-Archive -LiteralPath $zip -DestinationPath $python -Force
}
# Встроенный Python изолирован. Генератор CMake импортирует модуль через python -c.
$pythonPath = Join-Path $python 'python313._pth'
$cppModule = "..\godot-cpp-${cppVersion}"
if ((Get-Content -LiteralPath $pythonPath) -notcontains $cppModule) {
    Add-Content -LiteralPath $pythonPath -Value $cppModule -Encoding ASCII
}

if (-not (Test-Path -LiteralPath (Join-Path $tools "doctest-${doctestVersion}/doctest/doctest.h"))) {
    $checksum = '414a3200a7452d5903f30dece63899d46ea00c7e5ac72aeF290a65be741d548d994ede8b42f020a894177451565f7c99d5929801d4530a0ae192595c37011d37'
    $zip = Get-VerifiedPackage "doctest-${doctestVersion}.zip" "https://github.com/doctest/doctest/archive/refs/tags/v${doctestVersion}.zip" $checksum
    Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
}

$licenseHash = 'a76a1bc7c6651bf9e3d6c738c2d5b1568142177c5177a29f7e6a55a0429afb4dc80bfbb3e2552803fcd3c05b2e7a1099d125030717e0ab5a31a19b6bf3cd21a7'
$copyrightHash = '1097199c973039ad14406538fdcba30d8c9fe5a8a08c2fdeeA4a1d8d3d29c01c2ed07d3beb10928a42f1527ab54ef088c256efe223d41636cf2601c8cbcbf951'
Get-VerifiedPackage 'godot-license.txt' "${godotSource}/LICENSE.txt" $licenseHash | Out-Null
Get-VerifiedPackage 'godot-copyright.txt' "${godotSource}/COPYRIGHT.txt" $copyrightHash | Out-Null
Write-Host 'Portable tools and Windows x64 export templates are ready.'
