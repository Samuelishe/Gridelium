#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('Configure', 'Build', 'Test', 'Run', 'Export')]
    [string] $Action = 'Build',

    [ValidateSet('windows', 'core')]
    [string] $Preset = 'windows',

    [string] $ClionHome = $env:GRIDELIUM_CLION_HOME,

    [ValidateRange(1, 64)]
    [int] $Jobs = 8
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$local = Join-Path $root '.local'
$project = Join-Path $root 'game'
$editor = Join-Path $local 'tools/godot/Godot_v4.8-stable_win64_console.exe'

function Invoke-Checked([string] $Program, [string[]] $Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed with exit code $LASTEXITCODE."
    }
}

function Find-ClionHome {
    if ($ClionHome) {
        if (-not (Test-Path -LiteralPath (Join-Path $ClionHome 'bin/mingw/bin/g++.exe'))) {
            throw '-ClionHome or GRIDELIUM_CLION_HOME must point to a CLion installation with bundled MinGW.'
        }
        return (Resolve-Path -LiteralPath $ClionHome).Path
    }

    $ideRoots = @(
        (Join-Path $env:ProgramFiles 'JetBrains')
        (Join-Path $env:LOCALAPPDATA 'Programs')
        (Join-Path $env:LOCALAPPDATA 'JetBrains/Toolbox/apps')
    )
    $candidates = @(
        foreach ($found in Get-Command clion.exe, clion64.exe -CommandType Application -All -ErrorAction SilentlyContinue) {
            Split-Path -Parent (Split-Path -Parent $found.Source)
        }
        foreach ($instance in Get-Process clion, clion64 -ErrorAction SilentlyContinue) {
            if ($instance.Path) { Split-Path -Parent (Split-Path -Parent $instance.Path) }
        }
        $registry = @(
            'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
            'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
            'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
        )
        Get-ItemProperty -Path $registry -ErrorAction SilentlyContinue |
            Where-Object { $_.DisplayName -like 'CLion*' -and $_.InstallLocation } |
            ForEach-Object InstallLocation
        Get-ChildItem -LiteralPath $ideRoots -Directory -Filter 'CLion*' -ErrorAction SilentlyContinue |
            ForEach-Object FullName
        $legacyToolbox = Join-Path $env:LOCALAPPDATA 'JetBrains/Toolbox/apps/CLion'
        Get-ChildItem -LiteralPath $legacyToolbox -Filter 'product-info.json' -File -Depth 2 -ErrorAction SilentlyContinue |
            ForEach-Object DirectoryName
    )
    $installations = foreach ($candidate in $candidates | Sort-Object -Unique) {
        if (-not (Test-Path -LiteralPath (Join-Path $candidate 'bin/mingw/bin/g++.exe'))) { continue }
        $info = Join-Path $candidate 'product-info.json'
        if (-not (Test-Path -LiteralPath $info)) { continue }
        $product = Get-Content -LiteralPath $info -Raw | ConvertFrom-Json
        $version = [version] '0.0'
        $build = [version] '0.0'
        if ($product.version -match '^\d+(?:\.\d+){1,3}') { $version = [version] $Matches[0] }
        if ($product.buildNumber -match '\d+(?:\.\d+){1,3}') { $build = [version] $Matches[0] }
        [pscustomobject] @{ Path = $candidate; Version = $version; Build = $build }
    }
    $selected = $installations | Sort-Object -Property Version, Build -Descending | Select-Object -First 1
    if ($selected) {
        return $selected.Path
    }
    return $null
}

function Get-CacheEntries([string] $Cache) {
    $entries = @{}
    Get-Content -LiteralPath $Cache | ForEach-Object {
        if ($_ -match '^([^/#][^:]*):[^=]+=(.*)$') {
            $entries[$Matches[1]] = $Matches[2]
        }
    }
    return $entries
}

function Write-ToolVersion([string] $Name, [string] $Program) {
    $version = & $Program --version
    if ($LASTEXITCODE -ne 0) {
        throw "Cannot read the $Name version from $Program."
    }
    Write-Host "$Name at $Program ($($version | Select-Object -First 1))"
}

function Import-GodotResources([string] $Log, [switch] $Recovery) {
    $importArguments = @('--headless', '--path', $project, '--log-file', $Log, '--editor', '--import')
    if ($Recovery) { $importArguments += '--recovery-mode' }
    Invoke-Checked $editor $importArguments
    if (Select-String -LiteralPath $Log -Pattern 'ERROR:' -Quiet) {
        throw "Godot reported an import error. See $Log."
    }
}

$savedPath = $env:Path
Push-Location -LiteralPath $root
try {
    if ($Action -in @('Run', 'Export') -and $Preset -ne 'windows') {
        throw 'Run and Export require the windows preset.'
    }
    if ($Action -in @('Run', 'Export') -and -not (Test-Path -LiteralPath $editor)) {
        throw 'Run .\scripts\bootstrap.ps1 -Scope Godot to prepare the editor.'
    }
    if ($Action -eq 'Export') {
        $template = Join-Path $local 'tools/godot/editor_data/export_templates/4.8.stable/windows_release_x86_64.exe'
        if (-not (Test-Path -LiteralPath $template)) {
            throw 'Run .\scripts\bootstrap.ps1 -Scope Export to prepare Windows x64 export templates.'
        }
    }
    $toolchain = Find-ClionHome
    $mingw = $null
    if ($toolchain) {
        $metadata = Join-Path $toolchain 'product-info.json'
        if (Test-Path -LiteralPath $metadata) {
            $product = Get-Content -LiteralPath $metadata -Raw | ConvertFrom-Json
            Write-Host "CLion $($product.version) ($($product.buildNumber)) at $toolchain"
        } else {
            Write-Host "CLion installation: $toolchain"
        }
        $mingw = Join-Path $toolchain 'bin/mingw'
        $env:Path = "$(Join-Path $mingw 'bin');$(Join-Path $toolchain 'bin/ninja/win/x64');$savedPath"
        if (-not (Get-Command cmake.exe -ErrorAction SilentlyContinue)) {
            $bundledCmake = Join-Path $toolchain 'plugins/cmake/bin/cmake/win/x64/bin'
            $env:Path = "$bundledCmake;$env:Path"
        }
    } else {
        $systemCompiler = Get-Command g++.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($systemCompiler) {
            $mingw = Split-Path -Parent (Split-Path -Parent $systemCompiler.Source)
        }
    }

    if ($Action -in @('Configure', 'Build', 'Test', 'Export')) {
        $compiler = (Get-Command g++.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
        $ninja = (Get-Command ninja.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
        $cmake = (Get-Command cmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
        if (-not $compiler -or -not $ninja -or -not $cmake) {
            throw 'Install CLion with bundled MinGW/Ninja/CMake, or make x64 MinGW-w64, Ninja and CMake available in PATH.'
        }
        Write-ToolVersion 'CMake' $cmake
        Write-ToolVersion 'Ninja' $ninja
        Write-ToolVersion 'GCC' $compiler
        $expected = @{
            CMAKE_CACHEFILE_DIR = Join-Path $root "build/$Preset"
            CMAKE_HOME_DIRECTORY = $root
            CMAKE_COMMAND = $cmake
            CMAKE_CXX_COMPILER = $compiler
            CMAKE_MAKE_PROGRAM = $ninja
        }
        $configureArguments = @('--preset', $Preset, "-DCMAKE_CXX_COMPILER=$compiler", "-DCMAKE_MAKE_PROGRAM=$ninja")
        if ($Preset -eq 'windows') {
            $python = Join-Path $local 'tools/python/python.exe'
            if (-not (Test-Path -LiteralPath $python)) {
                throw 'Run .\scripts\bootstrap.ps1 -Scope Godot to prepare the binding generator.'
            }
            Write-ToolVersion 'Python' $python
            if (Test-Path -LiteralPath $editor) {
                Write-ToolVersion 'Godot' $editor
            }
            $expected.Python3_EXECUTABLE = $python
            $configureArguments += "-DPython3_EXECUTABLE=$python"
        }
        $cache = Join-Path $expected.CMAKE_CACHEFILE_DIR 'CMakeCache.txt'
        $buildFile = Join-Path $expected.CMAKE_CACHEFILE_DIR 'build.ninja'
        $configure = $Action -eq 'Configure' -or -not (Test-Path -LiteralPath $buildFile)
        if (Test-Path -LiteralPath $cache) {
            $previous = Get-CacheEntries $cache
            # В предыдущих сборках путь Python мог храниться во внутренней записи FindPython3.
            if (-not $previous.Python3_EXECUTABLE -and $previous._Python3_EXECUTABLE) {
                $previous.Python3_EXECUTABLE = $previous._Python3_EXECUTABLE
            }
            $stale = @($expected.Keys | Where-Object {
                $expected[$_].Replace('\', '/') -ne ([string] $previous[$_]).Replace('\', '/')
            })
            if ($previous.CMAKE_GENERATOR -ne 'Ninja') { $stale += 'CMAKE_GENERATOR' }
            if ($stale.Count) {
                Write-Host "Reconfiguring stale $Preset cache ($($stale -join ', '))."
                $configureArguments += '--fresh'
                $configure = $true
            }
        } else {
            $configure = $true
        }
        if ($configure) {
            Invoke-Checked $cmake $configureArguments
        }
        if ($Action -in @('Build', 'Test', 'Export')) {
            Invoke-Checked $cmake @('--build', '--preset', $Preset, '--parallel', $Jobs)
        }
    }

    if ($Action -eq 'Test') {
        Invoke-Checked (Join-Path (Split-Path -Parent $cmake) 'ctest.exe') @('--preset', $Preset, '--no-tests=error')
    }

    if ($Action -in @('Run', 'Export')) {
        if (-not (Test-Path -LiteralPath (Join-Path $project 'bin/gridelium.dll'))) {
            throw 'Build the Windows GDExtension first.'
        }
        $translations = @(
            (Join-Path $project 'i18n/strings.en.translation'),
            (Join-Path $project 'i18n/strings.ru.translation')
        )
        if ($translations | Where-Object { -not (Test-Path -LiteralPath $_) }) {
            # Godot 4.8 на Windows может аварийно завершиться после первого импорта с GDExtension.
            # Сначала импортируем ресурсы отдельно, затем проверяем полный проект с расширением.
            Import-GodotResources -Log (Join-Path $local 'godot-first-import.log') -Recovery
        }
        $importLog = Join-Path $local 'godot-import.log'
        Import-GodotResources -Log $importLog
        if ($translations | Where-Object { -not (Test-Path -LiteralPath $_) }) {
            throw "Godot did not generate both translations. See $importLog."
        }
    }

    if ($Action -eq 'Run') {
        Invoke-Checked $editor @('--path', $project)
    }

    if ($Action -eq 'Export') {
        $output = Join-Path $root 'out/windows-x64'
        $notices = Join-Path $output 'licenses'
        $exe = Join-Path $output 'Gridelium.exe'
        New-Item -ItemType Directory -Force -Path $output, $notices | Out-Null
        $exportLog = Join-Path $local 'godot-export.log'
        Invoke-Checked $editor @('--headless', '--path', $project, '--log-file', $exportLog, '--export-release', 'Windows x64', $exe)
        if (Select-String -LiteralPath $exportLog -Pattern 'ERROR:' -Quiet) {
            throw "Godot reported an export error. See $exportLog."
        }

        if (-not (Test-Path -LiteralPath $exe) -or -not (Test-Path -LiteralPath (Join-Path $output 'Gridelium.pck'))) {
            throw 'Godot did not create the executable and PCK.'
        }
        $native = @(Get-ChildItem -LiteralPath $output -Filter 'gridelium.dll' -Recurse -File)
        if ($native.Count -ne 1) {
            throw 'The Windows export must contain exactly one gridelium.dll.'
        }
        $objdump = Get-Command objdump.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $runtimeNames = @('libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll')
        if ($objdump) {
            $imports = & $objdump.Source -p $native[0].FullName | Select-String 'DLL Name:'
            if ($LASTEXITCODE -ne 0 -or -not $imports) {
                throw 'Cannot inspect native imports.'
            }
            $imports | ForEach-Object { Write-Host $_.Line.Trim() }
            foreach ($runtime in $runtimeNames) {
                if (($imports -match [regex]::Escape($runtime)) -and
                    -not (Test-Path -LiteralPath (Join-Path $project "bin/$runtime"))) {
                    throw "Build output does not include the required runtime $runtime."
                }
            }
        }
        foreach ($runtime in $runtimeNames) {
            $bundledRuntime = Join-Path $project "bin/$runtime"
            if (Test-Path -LiteralPath $bundledRuntime) {
                Copy-Item -LiteralPath $bundledRuntime -Destination $native[0].DirectoryName -Force
            }
        }

        Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $notices 'Gridelium-0BSD.txt')
        Copy-Item -LiteralPath (Join-Path $root 'game/art/neon/fonts/OFL.txt') -Destination (Join-Path $notices 'Russo-One-OFL.txt')
        Copy-Item -LiteralPath (Join-Path $local 'downloads/godot-license.txt') -Destination (Join-Path $notices 'Godot-MIT.txt')
        Copy-Item -LiteralPath (Join-Path $local 'downloads/godot-copyright.txt') -Destination (Join-Path $notices 'Godot-third-party.txt')
        Copy-Item -LiteralPath (Join-Path $local 'tools/godot-cpp-10.0.1-stable/LICENSE.md') -Destination (Join-Path $notices 'godot-cpp-MIT.md')
        if ($mingw) {
            $compilerNotices = Join-Path $mingw 'licenses'
            if (Test-Path -LiteralPath $compilerNotices) {
                foreach ($component in @('gcc', 'crt', 'headers', 'winpthreads')) {
                    $path = Join-Path $compilerNotices $component
                    if (Test-Path -LiteralPath $path) {
                        $componentNotices = Join-Path $notices "mingw-$component"
                        New-Item -ItemType Directory -Force -Path $componentNotices | Out-Null
                        Get-ChildItem -LiteralPath $path -File | Copy-Item -Destination $componentNotices -Force
                    }
                }
            }
            if ($toolchain) {
                @(
                    'The MinGW runtime binaries were copied from the selected JetBrains CLion toolchain.',
                    'JetBrains bundle build recipes and source references: https://github.com/JetBrains/clion-bundle-buildenv',
                    'GNU GCC source releases: https://gcc.gnu.org/releases.html',
                    'MinGW-w64 source: https://github.com/mingw-w64/mingw-w64'
                ) | Set-Content -LiteralPath (Join-Path $notices 'mingw-runtime-sources.txt') -Encoding ASCII
            }
        }
        $devLink = Join-Path $output 'Gridelium DEV.lnk'
        $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($devLink)
        $shortcut.TargetPath = $exe
        $shortcut.Arguments = '-- --dev'
        $shortcut.Description = 'Gridelium developer mode'
        $shortcut.Save()
        Write-Host $exe
        Write-Host $devLink
    }
}
finally {
    Pop-Location
    $env:Path = $savedPath
}
