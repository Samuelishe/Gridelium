#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('List','Capture','Inspect','Test')]
    [string] $Action = 'List',
    [ValidateSet('menu','chapters','map','prepare','board','pause','victory','settings','controls','journal','records',
        'profiles','free','workshop','quick-print','library','editor','preview')]
    [string[]] $Screen = @('menu'),
    [ValidateSet('classic','blueprint','neon','space')]
    [string] $Theme = 'neon',
    [ValidateRange(1,24)]
    [int] $Mission = 7,
    [ValidateSet('easy','medium','hard','expert')]
    [string] $Preset = 'easy',
    [ValidateSet('default','frontal','orbit','zoom')]
    [string] $Camera = 'default',
    [ValidateSet('empty','populated','locked')]
    [string] $Fixture = 'empty',
    [ValidateSet('ru','en')]
    [string] $Language = 'ru',
    [ValidateSet('964x541','1280x720','1920x1080')]
    [string] $Resolution = '1280x720',
    [ValidateSet('navigation','camera-zoom-clamp','board-drag-swap','board-ctrl-copy','exhibit-motion','printing-glyph-centering')]
    [string] $Case,
    [string] $OutputDirectory,
    [string[]] $Click,
    [string[]] $Key,
    [string] $Hover,
    [switch] $ReducedEffects,
    [switch] $UsePackage
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
if ($Action -eq 'List') {
    'Capture, Inspect: menu chapters map prepare board pause victory settings controls journal records profiles free workshop quick-print library editor preview'
    'Test: navigation camera-zoom-clamp board-drag-swap board-ctrl-copy exhibit-motion printing-glyph-centering'
    'Legacy native scenarios: scripts/test-native.ps1 -List'
    return
}
if ($Action -eq 'Test' -and !$Case) { throw 'Select -Case. Use -Action List to list the checks.' }
if ($Case -eq 'printing-glyph-centering' -and $Action -eq 'Test') {
    $suite = Join-Path $project 'build/windows/gridelium_platform_tests.exe'
    if (!(Test-Path -LiteralPath $suite)) { throw 'Build the Windows gridelium_platform_tests target first.' }
    $previousPath = $env:Path
    try {
        $env:Path = (Join-Path $project 'game/bin') + ';' + $previousPath
        $result = & $suite '--test-case=print glyph outlines are centered in their physical boxes'
        $result | Write-Host
    } finally { $env:Path = $previousPath }
    if ($LASTEXITCODE -ne 0 -or -not ($result -match 'test cases:\s+1\s+\|\s+1 passed')) {
        throw 'The centered glyph check failed or no case matched.'
    }
    return
}

. (Join-Path $PSScriptRoot 'native-ui.ps1')
$game = Join-Path $project 'game'
$exe = if ($UsePackage) { Join-Path $project 'out/windows-x64/Gridelium.exe' }
else { Join-Path $project '.local/tools/godot/Godot_v4.8-stable_win64.exe' }
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Build or export the game first. Missing $exe" }
if ($Fixture -eq 'locked' -and ($Screen.Count -ne 1 -or $Screen[0] -ne 'map')) { throw 'The locked fixture is for the map.' }
if (!$OutputDirectory) {
    $OutputDirectory = Join-Path $project ('.local/inspect/' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + "-$PID")
}
$artifacts = (New-Item -ItemType Directory -Path $OutputDirectory -Force).FullName
$presets = @('easy','medium','hard','expert')
$requestedSize = $Resolution -split 'x' | ForEach-Object { [int]$_ }
$script:window = [IntPtr]::Zero
$script:process = $null

function Await-Log([string]$Pattern, [int]$Timeout = 20000) {
    $limit = [DateTime]::UtcNow.AddMilliseconds($Timeout)
    do {
        if ($script:process.HasExited) { throw "The inspected process exited. See $script:log." }
        if (Test-Path -LiteralPath $script:diagnostic) {
            $lines = @(Select-String -LiteralPath $script:diagnostic -SimpleMatch -Pattern $Pattern)
            if ($lines.Count) { return $lines }
        }
        Start-Sleep -Milliseconds 55
    } while ([DateTime]::UtcNow -lt $limit)
    throw "Timed out waiting for $Pattern. See $script:log and the isolated data in $script:diagnostic."
}

function Start-Inspection([string]$Page) {
    $script:window = [IntPtr]::Zero
    $token = "$Theme-$Page-$Language-$Resolution"
    $script:log = Join-Path $artifacts "$token.log"
    $directory = Join-Path $artifacts "$token-data-$([guid]::NewGuid().ToString('N'))"
    New-Item -ItemType Directory -Path $directory | Out-Null
    $script:diagnostic = Join-Path $directory 'inspect-state.log'
    $previous = $env:GRIDELIUM_DEV_DATA_DIR
    $previousPath = $env:Path
    $arguments = @('--accessibility','always','--max-fps','60','--audio-driver','Dummy',
        '--log-file', ('"' + $script:log + '"'), '--resolution', $Resolution, '--position', '0,0')
    if (!$UsePackage) { $arguments = @('--path', ('"' + $game + '"')) + $arguments }
    $arguments += @('--','--dev','--isolated-data', "--inspect-screen=$Page", "--inspect-theme=$Theme",
        "--inspect-lang=$Language", "--inspect-fixture=$Fixture", "--inspect-camera=$Camera",
        "--inspect-mission=$Mission", "--inspect-preset=$($presets.IndexOf($Preset))")
    if ($ReducedEffects) { $arguments += "--inspect-reduced-effects" }
    $desktop = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    if ($Resolution -eq '1920x1080' -and $desktop.Width -eq 1920 -and $desktop.Height -eq 1080) {
        $arguments += '--inspect-borderless'
    }
    try {
        $env:GRIDELIUM_DEV_DATA_DIR = $directory
        if ($UsePackage) { $env:Path = "$env:SystemRoot\System32;$env:SystemRoot" }
        $working = if ($UsePackage) { "$env:SystemRoot\System32" } else { $project }
        $script:process = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $working -PassThru
    } finally {
        $env:GRIDELIUM_DEV_DATA_DIR = $previous
        $env:Path = $previousPath
    }
    $script:window = Wait-NativeWindow $script:process
    Focus-NativeWindow $script:window
    Await-Log "GRIDELIUM_INSPECT_READY $Page" | Out-Null
    $state = State
    $expectedScreens = @{menu=0;free=1;board=2;pause=3;victory=4;settings=5;controls=5;'quick-print'=6
        profiles=7;journal=8;chapters=10;map=11;prepare=12;records=13;workshop=14;library=15;editor=16;preview=17}
    if ($state.screen -ne $expectedScreens[$Page]) { throw "Expected $Page, game exposed screen $($state.screen). See $script:diagnostic." }
    if ($Page -eq 'quick-print') {
        $limit = [DateTime]::UtcNow.AddSeconds(8)
        while (!$state.quick_ready -and [DateTime]::UtcNow -lt $limit) { $state = State }
        if (!$state.quick_ready) { throw "The print preview did not finish. See $script:diagnostic." }
    }
    if ($Page -in @('map','prepare') -and $Theme -eq 'neon') {
        if ($null -eq $state.exhibit_draw_calls) { throw 'The inspected binary is missing exhibit render diagnostics.' }
        $limit = [DateTime]::UtcNow.AddSeconds(20)
        while ($state.exhibit_draw_calls -le 0 -and [DateTime]::UtcNow -lt $limit) { $state = State }
        if ($state.exhibit_draw_calls -le 0) { throw "The 3D exhibit did not render. See $script:diagnostic." }
    }
    if ($Page -eq 'board' -and $Theme -eq 'neon') {
        if ($null -eq $state.draw_calls) { throw 'The inspected binary is missing 3D render diagnostics. Rebuild or export it.' }
        $limit = [DateTime]::UtcNow.AddSeconds(12)
        while ($state.draw_calls -le 0 -and [DateTime]::UtcNow -lt $limit) { $state = State }
        if ($state.draw_calls -le 0) { throw "The 3D board did not render. See $script:diagnostic." }
    }
    Start-Sleep -Milliseconds 380
    $client = Get-NativeClient $script:window
    if ($client.Width -ne $requestedSize[0] -or $client.Height -ne $requestedSize[1]) {
        throw "Expected $Resolution client. Windows exposed $($client.Width)x$($client.Height)."
    }
    $token
}

function Stop-Inspection {
    if ($script:process -and !$script:process.HasExited) {
        $script:process.CloseMainWindow() | Out-Null
        if (!$script:process.WaitForExit(3500)) {
            Stop-Process -InputObject $script:process
            if (!$script:process.WaitForExit(3500)) { throw "Could not stop the inspected process. See $script:log." }
        }
    }
    $script:process = $null
}

function Save-Elements([string]$Path) {
    $root = [Windows.Automation.AutomationElement]::FromHandle($script:window)
    $nodes = $root.FindAll([Windows.Automation.TreeScope]::Descendants, [Windows.Automation.Condition]::TrueCondition)
    $items = foreach ($node in $nodes) {
        $item = $node.Current
        $r = $item.BoundingRectangle
        if ($item.Name -and !$item.IsOffscreen -and !$r.IsEmpty) {
            [ordered]@{ name=$item.Name; role=$item.ControlType.ProgrammaticName; enabled=$item.IsEnabled
                x=$r.X; y=$r.Y; width=$r.Width; height=$r.Height }
        }
    }
    ConvertTo-Json -InputObject @($items) -Depth 3 | Set-Content -LiteralPath $Path -Encoding utf8
}

function State {
    $prefix = 'GRIDELIUM_INSPECT_STATE '
    $count = @(Select-String -LiteralPath $script:diagnostic -SimpleMatch -Pattern $prefix).Count
    Press-NativeKey $script:window 121
    $limit = [DateTime]::UtcNow.AddSeconds(18)
    do {
        if ($script:process.HasExited) { throw "The inspected process exited. See $script:log." }
        $lines = @(Select-String -LiteralPath $script:diagnostic -SimpleMatch -Pattern $prefix)
        if ($lines.Count -gt $count) {
            $line = $lines[-1].Line
            return ($line.Substring($line.IndexOf($prefix) + $prefix.Length) | ConvertFrom-Json)
        }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $limit)
    throw "The game did not publish an inspection snapshot. See $script:diagnostic."
}
function Assert-Inspection([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}
function P([double]$X,[double]$Y) {
    $client = Get-NativeClient $script:window
    @([int]($client.X + $X),[int]($client.Y + $Y))
}
function Click-Label([string]$Name) {
    Click-NativeElement $script:window (Require-NativeElement $script:window $Name -Interactive)
}

if ($Action -eq 'Test') {
    if ($Case -eq 'navigation') { $Screen = @('menu'); $Mission = 1 }
    elseif ($Case -eq 'exhibit-motion') { $Screen = @('map'); $Theme = 'neon'; $Mission = 14 }
    else { $Screen = @('board'); $Theme = 'neon'; $Camera = 'default' }
    if ($Case -in @('board-drag-swap', 'board-ctrl-copy')) { $Preset = 'expert' }
}

$missionCount = @{classic=15;blueprint=18;neon=21;space=24}
if ($Mission -gt $missionCount[$Theme]) {
    throw "Theme '$Theme' has $($missionCount[$Theme]) missions. Select a mission from 1 to $($missionCount[$Theme])."
}

foreach ($page in $Screen) {
    $token = "$Theme-$page-$Language-$Resolution"
    try {
        Start-Inspection $page | Out-Null
        if ($Action -eq 'Test') {
            if ($Case -eq 'navigation') {
                Click-Label $(if ($Language -eq 'ru') { 'Кампания' } else { 'Campaign' })
                Click-Label $(if ($Language -eq 'ru') { 'Неон' } else { 'Neon' })
                $initialMap = State
                Assert-Inspection ($initialMap.screen -eq 11 -and $initialMap.mission -ne 7) 'Campaign map did not open at the initial selection.'
                $element = Require-NativeElement $script:window $(if ($Language -eq 'ru') { '07  Импульс' } else { '07  Pulse' }) -Interactive
                Click-NativeElement $script:window $element
                $map = State
                Assert-Inspection ($map.screen -eq 11 -and $map.mission -eq 7) 'Mission 07 was not selected on the map.'
                Click-Label $(if ($Language -eq 'ru') { 'Начать миссию' } else { 'Start mission' })
                $prepare = State
                Assert-Inspection ($prepare.screen -eq 12 -and $prepare.mission -eq 7) 'Mission 07 preparation did not open.'
            } elseif ($Case -eq 'camera-zoom-clamp') {
                $a = State
                $from = P ($a.area[0] + 10) ($a.area[1] + 11)
                $to = P ($a.area[0] + $a.area[2]*0.45) ($a.area[1] + 82)
                Drag-NativeAt $script:window $from[0] $from[1] $to[0] $to[1]
                $orbit = State
                Assert-Inspection ([Math]::Abs($orbit.axis[0] - $a.axis[0]) -gt 0.03) 'Empty-space drag did not orbit.'
                $anchor = $orbit.tiles[[int][Math]::Floor($orbit.tiles.Count / 2)]
                $mid = P $anchor[0] $anchor[1]
                Scroll-NativeAt $script:window $mid[0] $mid[1] 8
                Start-Sleep -Milliseconds 550
                $b = State
                Assert-Inspection ($b.span -lt $orbit.span * 0.9) 'Wheel did not zoom the board.'
                $zoomed = $b.tiles[[int][Math]::Floor($b.tiles.Count / 2)]
                Assert-Inspection ([Math]::Abs($zoomed[0] - $anchor[0]) -lt 8 -and
                    [Math]::Abs($zoomed[1] - $anchor[1]) -lt 8) 'Zoom did not preserve the tile under the pointer.'
                for ($i=0; $i -lt 3; $i++) {
                    Drag-NativeAt $script:window $from[0] $from[1] $to[0] $to[1] -Pan
                }
                $c = State
                Assert-Inspection ([Math]::Abs($c.eye[0] - $b.eye[0]) + [Math]::Abs($c.eye[2] - $b.eye[2]) -gt 0.1) 'Middle-button drag did not pan the camera.'
                $visible = @($c.tiles | Where-Object {
                    $_[0] -gt ($c.area[0] + 12) -and $_[0] -lt ($c.area[0] + $c.area[2] - 12) -and
                    $_[1] -gt ($c.area[1] + 12) -and $_[1] -lt ($c.area[1] + $c.area[3] - 12)
                })
                Assert-Inspection ($visible.Count -gt 0 -and $c.history -eq $a.history) 'Pan lost the board or changed puzzle history.'
                Press-NativeKey $script:window 86
                Start-Sleep -Milliseconds 500
                $center = State
                Assert-Inspection ([Math]::Abs($center.span - $b.span) -lt 0.04 -and
                    [Math]::Abs($center.axis[0] - $orbit.axis[0]) -lt 0.03) 'Centering changed angle or zoom.'
                $centerTile = $center.tiles[[int][Math]::Floor($center.tiles.Count / 2)]
                Assert-Inspection ([Math]::Abs($centerTile[0] - ($center.area[0] + $center.area[2] / 2)) -lt 10 -and
                    [Math]::Abs($centerTile[1] - ($center.area[1] + $center.area[3] / 2)) -lt 30) 'V did not center the board.'
            } elseif ($Case -eq 'exhibit-motion') {
                $beforePath = Join-Path $artifacts "$token-motion-a.png"
                $afterPath = Join-Path $artifacts "$token-motion-b.png"
                Assert-Inspection ((State).exhibit_draw_calls -gt 0) 'Exhibit must have rendered before both animation samples.'
                Save-NativeImage $script:window $beforePath -RequireContent
                Start-Sleep -Milliseconds 860
                Save-NativeImage $script:window $afterPath -RequireContent
                $before = [Drawing.Bitmap]::new($beforePath)
                $after = [Drawing.Bitmap]::new($afterPath)
                try {
                    $changed = 0
                    for ($y = [int]($before.Height * .15); $y -lt $before.Height * .48; $y += 3) {
                        for ($x = [int]($before.Width * .69); $x -lt $before.Width * .98; $x += 3) {
                            $a = $before.GetPixel($x, $y); $b = $after.GetPixel($x, $y)
                            $difference = [Math]::Abs([int]$a.R - $b.R) + [Math]::Abs([int]$a.G - $b.G) + [Math]::Abs([int]$a.B - $b.B)
                            if ($difference -ge 12) { $changed++ }
                        }
                    }
                    Assert-Inspection ($changed -ge 20) "The rendered exhibit did not visibly change ($changed sampled pixels)."
                } finally {
                    $before.Dispose()
                    $after.Dispose()
                }
            } elseif ($Case -eq 'board-ctrl-copy') {
                $initial = State
                $given = @(0..($initial.tiles.Count - 1) | Where-Object { $initial.tiles[$_][3] -ne 0 })[0]
                $blank = @(0..($initial.tiles.Count - 1) | Where-Object { $initial.tiles[$_][3] -eq 0 })[0]
                $a = P $initial.tiles[$given][0] $initial.tiles[$given][1]
                $b = P $initial.tiles[$blank][0] $initial.tiles[$blank][1]
                $allowed = { Assert-Inspection ((State).drop_allowed -eq $true) 'Copy target should be highlighted.' }
                $blocked = { Assert-Inspection ((State).drop_allowed -eq $false) 'Fixed source should block a move.' }
                Drag-NativeAt $script:window $a[0] $a[1] $b[0] $b[1] -Ctrl release -BeforeModifier $allowed -AfterModifier $blocked
                $rejected = State
                Assert-Inspection ($rejected.history -eq $initial.history -and $rejected.tiles[$blank][2] -eq 0 -and
                    $rejected.refusal -eq 'Fixed') 'Releasing Ctrl should refuse the move.'
                Drag-NativeAt $script:window $a[0] $a[1] $b[0] $b[1] -Ctrl press -BeforeModifier $blocked -AfterModifier $allowed
                $copied = State
                $value = $initial.tiles[$given][2]
                Assert-Inspection ($copied.tiles[$given][2] -eq $value -and $copied.tiles[$blank][2] -eq $value -and
                    $copied.history -eq ($initial.history + 1) -and !$copied.tiles[$blank][4]) 'Copy should insert one editable value.'
                Press-NativeKey $script:window 90 17
                $undo = State
                Assert-Inspection ($undo.tiles[$given][2] -eq $value -and $undo.tiles[$blank][2] -eq 0) 'Undo should remove only the copy.'
                Press-NativeKey $script:window 89 17
                $redo = State
                Assert-Inspection ($redo.tiles[$given][2] -eq $value -and $redo.tiles[$blank][2] -eq $value -and
                    $redo.cursor -eq $copied.cursor) 'Redo should restore the copy.'
                $spare = @(0..($redo.tiles.Count - 1) | Where-Object { $redo.tiles[$_][2] -eq 0 })
                Assert-Inspection ($spare.Count -ge 2) 'Candidate check requires two empty cells.'
                $source = $spare[0]; $target = $spare[1]
                $center = P $redo.tiles[$source][0] $redo.tiles[$source][1]
                $fromNote = P $redo.tiles[$source][6] $redo.tiles[$source][7]
                $toCell = P $redo.tiles[$target][0] $redo.tiles[$target][1]
                Click-NativePoint $script:window $center[0] $center[1]
                Press-NativeKey $script:window 49 17
                Press-NativeKey $script:window 50 17
                $notes = State
                Assert-Inspection ($notes.tiles[$source][5] -eq 6) 'Candidate fixture should contain two notes.'
                Drag-NativeAt $script:window $fromNote[0] $fromNote[1] $toCell[0] $toCell[1]
                $move = State
                Assert-Inspection ($move.tiles[$source][5] -eq 4 -and $move.tiles[$target][5] -eq 2 -and
                    $move.history -eq ($notes.history + 1)) 'Drag should move only the grabbed candidate.'
                Press-NativeKey $script:window 90 17
                $notesUndo = State
                Assert-Inspection ($notesUndo.tiles[$source][5] -eq 6 -and $notesUndo.tiles[$target][5] -eq 0) 'Undo should restore both candidate slots.'
            } elseif ($Case -eq 'board-drag-swap') {
                $initial = State
                $open = @(0..($initial.tiles.Count - 1) | Where-Object { $initial.tiles[$_][3] -eq 0 })
                Assert-Inspection ($open.Count -ge 2) 'The fixture does not have two editable cells.'
                $first = $open[0]; $second = $open[1]
                $a = P $initial.tiles[$first][0] $initial.tiles[$first][1]
                $b = P $initial.tiles[$second][0] $initial.tiles[$second][1]
                Click-NativePoint $script:window $a[0] $a[1]
                Press-NativeKey $script:window 49
                Click-NativePoint $script:window $b[0] $b[1]
                Press-NativeKey $script:window 50
                $filled = State
                Assert-Inspection ($filled.tiles[$first][2] -eq 1 -and $filled.tiles[$second][2] -eq 2) 'Fixture input was rejected.'
                Drag-NativeAt $script:window $a[0] $a[1] $b[0] $b[1]
                $swap = State
                Assert-Inspection ($swap.tiles[$first][2] -eq 2 -and $swap.tiles[$second][2] -eq 1 -and
                    $swap.history -eq ($filled.history + 1)) 'Drag did not atomically swap values.'
                Press-NativeKey $script:window 90 17
                $undo = State
                Assert-Inspection ($undo.tiles[$first][2] -eq 1 -and $undo.tiles[$second][2] -eq 2) 'Undo did not restore the two cells.'
                Press-NativeKey $script:window 89 17
                $redo = State
                Assert-Inspection ($redo.tiles[$first][2] -eq 2 -and $redo.tiles[$second][2] -eq 1 -and
                    $redo.cursor -eq $swap.cursor) 'Redo did not restore the swapped values.'
            }
        }
        foreach ($name in $Click) { Click-Label $name }
        foreach ($name in $Key) {
            $code = [System.Enum]::Parse([Windows.Forms.Keys], $name, $true)
            Press-NativeKey $script:window ([byte]$code)
        }
        if ($Hover) {
            $element = Require-NativeElement $script:window $Hover -Interactive
            $bounds = $element.Current.BoundingRectangle
            [GrideliumNative]::SetCursorPos([int]($bounds.X + $bounds.Width/2), [int]($bounds.Y + $bounds.Height/2)) | Out-Null
        }
        if ($Click -or $Key -or $Hover) { Start-Sleep -Milliseconds 260 }
        $imagePath = Join-Path $artifacts "$token.png"
        for ($capture = 0; ; $capture++) {
            try {
                Save-NativeImage $script:window $imagePath -RequireContent
                break
            } catch {
                if ($capture -ge 14 -or $_.Exception.Message -notlike 'The client frame is blank*') { throw }
                Start-Sleep -Milliseconds 200
            }
        }
        if ($Action -eq 'Inspect' -or $Action -eq 'Test') {
            Save-Elements (Join-Path $artifacts "$token.uia.json")
            State | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $artifacts "$token.state.json") -Encoding utf8
        }
        Stop-Inspection
        if (!(Test-Path -LiteralPath $script:log) -or (Select-String -Quiet -LiteralPath $script:log -Pattern 'ERROR:')) {
            throw "Godot reported an error or did not write $script:log."
        }
        if ($Action -eq 'Test') { Write-Host "PASS $Case" }
    } catch {
        if ($script:window -ne [IntPtr]::Zero -and $script:process -and !$script:process.HasExited) {
            try { Save-NativeImage $script:window (Join-Path $artifacts "$token-failure.png") } catch {}
        }
        throw
    } finally {
        Stop-Inspection
    }
}
Write-Host "Artifacts: $artifacts"
