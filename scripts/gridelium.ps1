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
            throw 'GRIDELIUM_CLION_HOME does not point to a CLion installation with bundled MinGW.'
        }
        return (Resolve-Path -LiteralPath $ClionHome).Path
    }
    $clion = Get-Command clion.exe -ErrorAction SilentlyContinue
    if ($clion) {
        $homePath = Split-Path -Parent (Split-Path -Parent $clion.Source)
        if (Test-Path -LiteralPath (Join-Path $homePath 'bin/mingw/bin/g++.exe')) {
            return $homePath
        }
    }
    $candidate = Get-ChildItem -LiteralPath (Join-Path $env:ProgramFiles 'JetBrains') -Directory -Filter 'CLion*' -ErrorAction SilentlyContinue |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin/mingw/bin/g++.exe') } |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($candidate) {
        return $candidate.FullName
    }
    return $null
}

$savedPath = $env:Path
Push-Location -LiteralPath $root
try {
    $toolchain = Find-ClionHome
    $mingw = $null
    if ($toolchain) {
        $mingw = Join-Path $toolchain 'bin/mingw'
        $env:Path = "$(Join-Path $mingw 'bin');$(Join-Path $toolchain 'bin/ninja/win/x64');$savedPath"
        if (-not (Get-Command cmake.exe -ErrorAction SilentlyContinue)) {
            $bundledCmake = Join-Path $toolchain 'plugins/cmake/bin/cmake/win/x64/bin'
            $env:Path = "$bundledCmake;$env:Path"
        }
    } elseif (Get-Command g++.exe -ErrorAction SilentlyContinue) {
        $mingw = Split-Path -Parent (Split-Path -Parent (Get-Command g++.exe).Source)
    }

    if ($Action -in @('Configure', 'Build', 'Test', 'Export')) {
        $cache = Join-Path $root "build/$Preset/CMakeCache.txt"
        if ($Action -eq 'Configure' -or -not (Test-Path -LiteralPath $cache)) {
            if (-not (Get-Command g++.exe -ErrorAction SilentlyContinue) -or
                -not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) {
                throw 'Install CLion with bundled MinGW/Ninja, or make an x64 MinGW-w64 and Ninja available in PATH.'
            }
            $compiler = (Get-Command g++.exe).Source
            $ninja = (Get-Command ninja.exe).Source
            Invoke-Checked 'cmake.exe' @('--preset', $Preset, "-DCMAKE_CXX_COMPILER=$compiler", "-DCMAKE_MAKE_PROGRAM=$ninja")
        }
        if ($Action -in @('Build', 'Test', 'Export')) {
            Invoke-Checked 'cmake.exe' @('--build', '--preset', $Preset, '--parallel', $Jobs)
        }
    }

    if ($Action -eq 'Test') {
        Invoke-Checked 'ctest.exe' @('--preset', $Preset, '--no-tests=error')
    }

    if ($Action -in @('Run', 'Export')) {
        if ($Preset -ne 'windows') {
            throw 'Run and Export require the windows preset.'
        }
        if (-not (Test-Path -LiteralPath $editor)) {
            throw 'Run scripts/bootstrap.ps1 first.'
        }
        if (-not (Test-Path -LiteralPath (Join-Path $project 'bin/gridelium.dll'))) {
            throw 'Build the Windows GDExtension first.'
        }
        $translations = @(
            (Join-Path $project 'i18n/strings.en.translation'),
            (Join-Path $project 'i18n/strings.ru.translation')
        )
        if ($translations | Where-Object { -not (Test-Path -LiteralPath $_) }) {
            # При первом импорте Godot ищет ещё не созданные переводы.
            # Режим восстановления позволяет отдельно собрать ресурсы без расширения.
            $bootstrapLog = Join-Path $local 'godot-first-import.log'
            Invoke-Checked $editor @('--headless', '--path', $project, '--log-file', $bootstrapLog, '--editor', '--import', '--recovery-mode')
            if ($translations | Where-Object { -not (Test-Path -LiteralPath $_) }) {
                throw "Godot did not generate both translations. See $bootstrapLog."
            }
        }
        $importLog = Join-Path $local 'godot-import.log'
        Invoke-Checked $editor @('--headless', '--path', $project, '--log-file', $importLog, '--editor', '--import')
        if (Select-String -LiteralPath $importLog -Pattern 'ERROR:' -Quiet) {
            throw "Godot reported an import error. See $importLog."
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
        $objdump = Get-Command objdump.exe -ErrorAction SilentlyContinue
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
        Write-Host $exe
    }
}
finally {
    Pop-Location
    $env:Path = $savedPath
}
