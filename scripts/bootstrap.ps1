#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('Core', 'Godot', 'Export')]
    [string] $Scope = 'Godot',

    [switch] $Offline
)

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
. (Join-Path $PSScriptRoot 'package-cache.ps1')

function Get-Package([string] $Name, [string] $Purpose, [string] $Url, [string] $Sha512) {
    Get-VerifiedPackage -Directory $downloads -Name $Name -Purpose $Purpose -Url $Url -Sha512 $Sha512 -Offline:$Offline
}

function Initialize-GodotDevelopment {
    $cpp = Join-Path $tools "godot-cpp-${cppVersion}"
    if (-not (Test-Path -LiteralPath (Join-Path $cpp 'gdextension/extension_api-4-8.json')) -or
        -not (Test-Path -LiteralPath (Join-Path $cpp 'CMakeLists.txt')) -or
        -not (Test-Path -LiteralPath (Join-Path $cpp 'binding_generator.py'))) {
        $checksum = '251d7dbc3d1a6c6e6b30c55a15cc7302de48b5bf4c2052c173c27b5d2ac86b70e03bb7d89e12aac64884d13945354cd9a0b0e367f22c9d035c12654dd0779feb'
        $zip = Get-Package 'godot-cpp-10.0.1.zip' 'GDExtension bindings' "https://github.com/godotengine/godot-cpp/archive/refs/tags/${cppVersion}.zip" $checksum
        Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
    } else {
        Write-Host "Ready: godot-cpp $cppVersion (GDExtension bindings)"
    }
    $python = Join-Path $tools 'python'
    $pythonPath = Join-Path $python 'python313._pth'
    if (-not (Test-Path -LiteralPath (Join-Path $python 'python.exe')) -or
        -not (Test-Path -LiteralPath (Join-Path $python 'python313.dll')) -or
        -not (Test-Path -LiteralPath $pythonPath)) {
        $checksum = 'e485000754741cf84c0e0018b59269bff05133cff9dc0cdb250dfc5e6fd714bfa64b1479fd8ab38ee3c1f26c18bb0758cdeea7d3f76b1c4424b0603e8a20e489'
        $zip = Get-Package "python-${pythonVersion}.zip" 'GDExtension binding generator' "https://www.python.org/ftp/python/${pythonVersion}/python-${pythonVersion}-embed-amd64.zip" $checksum
        Expand-Archive -LiteralPath $zip -DestinationPath $python -Force
    } else {
        Write-Host "Ready: Python $pythonVersion (GDExtension binding generator)"
    }
    # Встроенный Python изолирован. Генератор CMake импортирует модуль через python -c.
    $cppModule = "..\godot-cpp-${cppVersion}"
    if ((Get-Content -LiteralPath $pythonPath) -notcontains $cppModule) {
        Add-Content -LiteralPath $pythonPath -Value $cppModule -Encoding ASCII
    }

    $godot = Join-Path $tools 'godot'
    $editor = Join-Path $godot "Godot_v${godotVersion}-stable_win64_console.exe"
    if (-not (Test-Path -LiteralPath $editor) -or
        -not (Test-Path -LiteralPath (Join-Path $godot "Godot_v${godotVersion}-stable_win64.exe"))) {
        $checksum = '77434f7784af1cdec189904028a8ba1fe491c101d95eed480f9fe09d960eb33c06bd1115b03f5ad70a644315973b869296eb1cc9b8be45940b0acce4a0dd9b7a'
        $zip = Get-Package "godot-${godotVersion}.zip" 'Godot editor and resource import' "${godotRelease}/Godot_v${godotVersion}-stable_win64.exe.zip" $checksum
        Expand-Archive -LiteralPath $zip -DestinationPath $godot -Force
    } else {
        Write-Host "Ready: Godot $godotVersion (editor and resource import)"
    }
    $selfContained = Join-Path $godot '._sc_'
    if (-not (Test-Path -LiteralPath $selfContained)) {
        New-Item -ItemType File -Path $selfContained | Out-Null
    }
}

function Initialize-WindowsExport {
    $godot = Join-Path $tools 'godot'
    $templateDir = Join-Path $godot "editor_data/export_templates/${godotVersion}.stable"
    if (-not (Test-Path -LiteralPath (Join-Path $templateDir 'windows_release_x86_64.exe')) -or
        -not (Test-Path -LiteralPath (Join-Path $templateDir 'windows_debug_x86_64.exe'))) {
        $checksum = '1a9f118018565249d83751c9278940b08c1c00bf5c02951a55741a122cefed497fe7178832ec3818b3887f7adab03b0e4f07b0526080325292d2a08679f7e307'
        $archive = Get-Package "godot-${godotVersion}-templates.tpz" 'official multi-platform archive, required only for exporting; about 1.26 GiB' "${godotRelease}/Godot_v${godotVersion}-stable_export_templates.tpz" $checksum
        New-Item -ItemType Directory -Force -Path $templateDir | Out-Null
        $zip = [IO.Compression.ZipFile]::OpenRead($archive)
        try {
            foreach ($name in 'windows_debug_x86_64.exe', 'windows_release_x86_64.exe', 'version.txt') {
                $entry = $zip.GetEntry("templates/$name")
                if ($null -eq $entry) {
                    throw "The verified export archive does not contain $name."
                }
                $destination = Join-Path $templateDir $name
                $staging = "$destination.partial"
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $staging, $true)
                [IO.File]::Move($staging, $destination, $true)
            }
        } finally {
            $zip.Dispose()
        }
    } else {
        Write-Host "Ready: Godot $godotVersion Windows x64 export templates"
    }

    $licenseHash = 'a76a1bc7c6651bf9e3d6c738c2d5b1568142177c5177a29f7e6a55a0429afb4dc80bfbb3e2552803fcd3c05b2e7a1099d125030717e0ab5a31a19b6bf3cd21a7'
    $copyrightHash = '1097199c973039ad14406538fdcba30d8c9fe5a8a08c2fdeeA4a1d8d3d29c01c2ed07d3beb10928a42f1527ab54ef088c256efe223d41636cf2601c8cbcbf951'
    Get-Package 'godot-license.txt' 'distribution license' "${godotSource}/LICENSE.txt" $licenseHash | Out-Null
    Get-Package 'godot-copyright.txt' 'distribution notices' "${godotSource}/COPYRIGHT.txt" $copyrightHash | Out-Null
}

try {
    $lock = [IO.File]::Open((Join-Path $downloads 'bootstrap.lock'), 'OpenOrCreate', 'Write', 'None')
} catch [IO.IOException] {
    throw "Cannot lock the package cache at $downloads. Check for another bootstrap process. $($_.Exception.Message)"
}
try {
    Write-Host "Preparing Gridelium dependencies: $Scope"
    $doctest = Join-Path $tools "doctest-${doctestVersion}/doctest/doctest.h"
    if (-not (Test-Path -LiteralPath $doctest -PathType Leaf)) {
        $checksum = '414a3200a7452d5903f30dece63899d46ea00c7e5ac72aeF290a65be741d548d994ede8b42f020a894177451565f7c99d5929801d4530a0ae192595c37011d37'
        $zip = Get-Package "doctest-${doctestVersion}.zip" 'automatic tests' "https://github.com/doctest/doctest/archive/refs/tags/v${doctestVersion}.zip" $checksum
        Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
    } else {
        Write-Host "Ready: doctest $doctestVersion (automatic tests)"
    }
    if ($Scope -ne 'Core') {
        Initialize-GodotDevelopment
    }
    if ($Scope -eq 'Export') {
        Initialize-WindowsExport
    }
    Write-Host "Gridelium dependencies are ready: $Scope"
} finally {
    $lock.Dispose()
}
