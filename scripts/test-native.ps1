[CmdletBinding()]
param(
    [ValidateSet('Profiles', 'Focus', 'Presentation', 'DisplayModes', 'CustomHelp', 'Migration', 'All')]
    [string] $Scenario = 'All',
    [switch] $UsePackage
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'native-ui.ps1')
$project = Split-Path -Parent $PSScriptRoot
$game = Join-Path $project 'game'
$editor = Join-Path $project '.local/tools/godot/Godot_v4.8-stable_win64.exe'
$package = Join-Path $project 'out/windows-x64/Gridelium.exe'
$artifact = Join-Path $project ('.local/r2-native/' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + "-$PID")
$data = Join-Path $artifact 'data'
if ($UsePackage -and -not (Test-Path -LiteralPath $package)) { throw 'Export the Windows package first.' }
if (-not $UsePackage -and (-not (Test-Path -LiteralPath $editor) -or
    -not (Test-Path -LiteralPath (Join-Path $game 'bin/gridelium.dll')) -or
    -not (Test-Path -LiteralPath (Join-Path $game 'i18n/strings.en.translation')))) {
    throw 'Build and import the development game before running native checks.'
}
New-Item -ItemType Directory -Path $data -Force | Out-Null
$strings = @{}
Import-Csv -Encoding UTF8 -LiteralPath (Join-Path $game 'i18n/strings.csv') | ForEach-Object {
    $strings[$_.keys] = $_
}
$script:language = 'ru'
$script:window = [IntPtr]::Zero
$script:process = $null
$script:launches = 0

function T([string] $Key) {
    if (-not $strings.ContainsKey($Key)) { throw "Unknown translation key: $Key." }
    $strings[$Key].$script:language
}
function Assert([bool] $Result, [string] $Message) {
    if (-not $Result) { throw $Message }
}
function Wait-Until([scriptblock] $Condition, [string] $Failure, [int] $TimeoutMs=3500) {
    $limit = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    do {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 75
    } while ([DateTime]::UtcNow -lt $limit)
    throw $Failure
}
function Start-Game {
    $script:launches++
    $env:GRIDELIUM_DEV_DATA_DIR = $data
    $log = Join-Path $artifact "game-$script:launches.log"
    $launchArgs = @(
        '--log-file', ('"' + $log + '"'),
        '--accessibility', 'always', '--max-fps', '60', '--audio-driver', 'Dummy',
        '--position', '26,44', '--resolution', '1280x720', '--', '--isolated-data'
    )
    if ($UsePackage) {
        $savedPath = $env:Path
        try {
            $env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
            $script:process = Start-Process -FilePath $package -WorkingDirectory "$env:SystemRoot\System32" -ArgumentList $launchArgs -PassThru
        } finally { $env:Path = $savedPath }
    } else {
        $launchArgs = @('--path', ('"' + $game + '"')) + $launchArgs
        $script:process = Start-Process -FilePath $editor -WorkingDirectory $project -ArgumentList $launchArgs -PassThru
    }
    $script:window = Wait-NativeWindow $script:process
    Focus-NativeWindow $script:window
    Write-Host "Test window DPI: $([GrideliumNative]::GetDpiForWindow($script:window))"
    Wait-Until { Test-Path -LiteralPath (Join-Path $data 'profiles.gsv') } 'The game did not open the isolated registry.'
}
function Stop-Game {
    if ($script:process -and -not $script:process.HasExited) {
        [GrideliumNative]::PostMessage($script:window, 0x10, [UIntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        if (-not $script:process.WaitForExit(6000)) {
            Stop-Process -InputObject $script:process
            throw 'The test game did not close normally.'
        }
    }
}
function Photo([string] $Name) {
    Focus-NativeWindow $script:window
    Start-Sleep -Milliseconds 160
    Save-NativeImage $script:window (Join-Path $artifact "$Name.png")
}
function Click-Name([string] $Name) {
    Click-NativeElement $script:window (Require-NativeElement $script:window $Name -Interactive)
    Start-Sleep -Milliseconds 65
}
function Click-Key([string] $Key) { Click-Name (T $Key) }

function Field-Text([string] $Key, [string] $Value) {
    Click-Key $Key
    Press-NativeKey $script:window 65 17
    if ($Value.Length -eq 0) { Press-NativeKey $script:window 8 }
    else { [GrideliumNative]::TypeText($Value) }
}
function Choose([string] $Field, [string] $Value) {
    Click-Key $Field
    Click-Name $Value
}
function Profile-Button([string] $Name) { (T 'PROFILE_ACTIVE') + '  /  ' + $Name }
function Active-Profile {
    $lines = Get-Content -Encoding UTF8 -LiteralPath (Join-Path $data 'profiles.gsv')
    $lines[3]
}
function Player-File([string] $Id) { Join-Path $data "profiles/$Id/player.gsv" }

function Read-Player([string] $Id) {
    $lines = Get-Content -Encoding UTF8 -LiteralPath (Player-File $Id)
    if ($lines[3] -eq '0') {
        return @{ Preferences = $lines[2]; Active = $false; Results = [int]$lines[4] }
    }
    $end = [array]::IndexOf($lines, '"')
    if ($lines[3] -ne '1' -or $end -lt 13) { throw 'Unexpected player snapshot record.' }
    @{
        Preferences = $lines[2]
        Active = $true
        Attempt = $lines[4].Split(' ')[0]
        Policy = $lines[7]
        Code = $lines[8]
        Givens = $lines[9]
        Solution = $lines[10]
        Cells = (-split $lines[11].Trim())
        History = $lines[12..($end-1)] -join '|'
        Results = [int]$lines[$end+1]
    }
}

function Game-Geometry {
    $client = Get-NativeClient $script:window
    $scale = [Math]::Max(0.70, [Math]::Min(1.22, $client.Height / 720.0))
    $rail = [Math]::Round(306 * $scale)
    $gap = [Math]::Round(32 * $scale)
    $available = [Math]::Min(810, [Math]::Min(
        $client.Height - 136*$scale, $client.Width - $rail - $gap - 64*$scale))
    $side = [Math]::Floor($available/9)*9
    @{
        X = $client.X + [Math]::Round(($client.Width-$side-$rail-$gap)*0.5)
        Y = $client.Y + [Math]::Round(($client.Height-[Math]::Max($side,503*$scale))*0.5+15*$scale)
        Step = $side/9
        ToolX = [Math]::Round(($client.Width-$side-$rail-$gap)*0.5) + $side + $gap + [Math]::Round(72*$scale)
        ToolY = [Math]::Round(($client.Height-[Math]::Max($side,503*$scale))*0.5+15*$scale) + [Math]::Round(266*$scale)
    }
}
function Cell([int] $Index) {
    $board = Game-Geometry
    Click-NativePoint $script:window (
        $board.X + ($Index%9+0.5)*$board.Step
    ) (
        $board.Y + ([Math]::Floor($Index/9)+0.5)*$board.Step
    )
}

function Open-Player([string] $Current, [string] $Next) {
    Click-Name (Profile-Button $Current)
    Choose 'PROFILE_CHOOSE' $Next
    Click-Key 'PROFILE_USE'
}
function Create-First([string] $Name) {
    Field-Text 'PROFILE_NAME' $Name
    Click-Key 'PROFILE_CREATE'
    Require-NativeElement $script:window (Profile-Button $Name) | Out-Null
    Active-Profile
}
function New-Game {
    Click-Key 'PLAY'
    Click-Key 'START'
}
function Pause-Game {
    Press-NativeKey $script:window 32
    Require-NativeElement $script:window (T 'RESUME') | Out-Null
}

function Test-Profiles {
    $alice = 'Alice ' + [char]0x0394
    Photo '01-create-player'
    $a = Create-First $alice
    Photo '02-player-menu'
    Click-Key 'SETTINGS'
    Choose 'LANGUAGE' (T 'LANG_EN')
    Choose 'PANEL_MODE' (T 'PANEL_DRAG')
    Click-Key 'SAVE_SETTINGS'
    $script:language = 'en'
    Require-NativeElement $script:window (T 'PANEL_MODE') | Out-Null
    Click-Key 'MENU'
    Assert ((Read-Player $a).Preferences -match '^0 1 1 ') 'Player A settings did not persist.'
    New-Game
    Wait-Until { (Read-Player $a).Active } 'Player A game did not start.'
    $aStart = Read-Player $a
    $aBlank = @(0..80 | Where-Object {$aStart.Givens[$_] -eq '0'})
    Cell $aBlank[0]
    Press-NativeKey $script:window 49 17
    Cell $aBlank[1]
    Press-NativeKey $script:window (48 + [int]([string]$aStart.Solution[$aBlank[1]]))
    Cell $aBlank[2]
    Press-NativeKey $script:window (48 + [int]([string]$aStart.Solution[$aBlank[2]]))
    Press-NativeKey $script:window 90 17
    Pause-Game
    $aPaused = Read-Player $a
    Assert ($aPaused.Cells[3*$aBlank[0]+1] -eq '2') 'Player A candidate was not saved.'
    Assert ($aPaused.Cells[3*$aBlank[1]] -eq [string]$aStart.Solution[$aBlank[1]]) 'Player A number was not saved.'
    Click-Key 'MENU'
    Click-Name (Profile-Button $alice)
    Photo '03-choose-player'
    Click-Key 'PROFILE_CREATE'
    Field-Text 'PROFILE_NAME' 'Boris'
    Click-Key 'PROFILE_CREATE'
    $script:language = 'ru'
    Require-NativeElement $script:window (Profile-Button 'Boris') | Out-Null
    $b = Active-Profile
    Assert ($b -ne $a) 'Both players use the same id.'
    Assert (-not (Read-Player $b).Active) 'A session leaked to a new player.'
    Assert ((Read-Player $b).Preferences -match '^1 1 0 ') 'A preference leaked to a new player.'
    Click-Key 'STATISTICS'
    Require-NativeElement $script:window (T 'STATS_EMPTY') | Out-Null
    Photo '04-empty-stats'
    Click-Key 'MENU'
    Click-Key 'SETTINGS'
    Click-Key 'SOUND'
    Click-Key 'SAVE_SETTINGS'
    Click-Key 'MENU'
    Assert ((Read-Player $b).Preferences -match '^1 0 0 ') 'Player B settings did not save independently.'

    New-Game
    Wait-Until { (Read-Player $b).Active } 'Player B game did not start.'
    $bStart = Read-Player $b
    foreach ($index in @(0..80 | Where-Object {$bStart.Givens[$_] -eq '0'})) {
        Cell $index
        Press-NativeKey $script:window (48 + [int]([string]$bStart.Solution[$index]))
    }
    Require-NativeElement $script:window (T 'VICTORY') | Out-Null
    Assert (-not (Read-Player $b).Active -and (Read-Player $b).Results -eq 1) 'Victory did not replace the saved attempt with one result.'
    Assert ((Read-Player $a).Results -eq 0) 'Boris victory leaked to Alice.'
    Click-Key 'MENU'
    Click-Key 'STATISTICS'
    Require-NativeElement $script:window (T 'STATS_SOLVED') | Out-Null
    Photo '05-personal-stats'
    Choose 'DIFFICULTY' (T 'MEDIUM')
    Require-NativeElement $script:window (T 'STATS_NO_MATCH') | Out-Null
    Click-Key 'MENU'
    Open-Player 'Boris' $alice
    $script:language = 'en'
    Require-NativeElement $script:window (T 'CONTINUE') | Out-Null
    $aRestored = Read-Player $a
    Assert ($aRestored.Attempt -eq $aPaused.Attempt -and $aRestored.History -eq $aPaused.History -and
        ($aRestored.Cells -join ' ') -eq ($aPaused.Cells -join ' ')) 'Alice data changed during the switch.'
    Click-Key 'CONTINUE'
    Press-NativeKey $script:window 89 17
    Pause-Game
    Assert ((Read-Player $a).Cells[3*$aBlank[2]] -eq [string]$aStart.Solution[$aBlank[2]]) 'Restored redo was not replayed.'
    Click-Key 'MENU'
    Stop-Game
    Start-Game
    Require-NativeElement $script:window (Profile-Button $alice) | Out-Null
    Assert ((Active-Profile) -eq $a) 'The active player was not restored.'
    Click-Name (Profile-Button $alice)
    Click-Key 'PROFILE_RENAME'
    Field-Text 'PROFILE_NAME' 'Alice Renamed'
    Click-Key 'PROFILE_SAVE'
    Assert ((Active-Profile) -eq $a) 'Rename changed identity.'
    Choose 'PROFILE_CHOOSE' 'Boris'
    Click-Key 'PROFILE_DELETE'
    Require-NativeElement $script:window ((T 'PROFILE_DELETE_CONFIRM').Replace('{name}', 'Boris')) | Out-Null
    Photo '06-delete-player'
    Click-Key 'CONFIRM'
    Wait-Until { -not (Test-Path -LiteralPath (Player-File $b)) } 'Deleted player data remains active.'
    Assert ((Read-Player $a).Attempt -eq $aPaused.Attempt) 'Deleting Boris changed Alice data.'
    Click-Key 'MENU'
    Require-NativeElement $script:window (Profile-Button 'Alice Renamed') | Out-Null
    Write-Host 'PASS profiles, per-player settings, exact restore, victory, filtering, rename and deletion'
}

function Test-Focus {
    if ((Active-Profile) -eq '-') { Create-First 'Focus Player' | Out-Null }
    if (Find-NativeElement $script:window (T 'CONTINUE') 250) { Click-Key 'CONTINUE' }
    else { New-Game }
    $id = Active-Profile
    Wait-Until { (Read-Player $id).Active } 'Cannot start the focus game.'
    $helperWindow = [GrideliumNative]::OpenFocusProbe()
    try {
        Focus-NativeWindow $script:window
        if (Find-NativeElement $script:window (T 'RESUME') 300) { Click-Key 'RESUME' }
        Press-NativeKey $script:window 9 18
        Wait-Until { [GrideliumNative]::GetForegroundWindow() -ne $script:window } 'Native Alt+Tab did not transfer focus.'
        Focus-NativeWindow $script:window
        Require-NativeElement $script:window (T 'RESUME') | Out-Null
        Photo '07-pause-after-alt-tab'
        $held = (Read-Player $id).Policy
        Start-Sleep -Milliseconds 550
        Assert ((Read-Player $id).Policy -eq $held) 'The paused clock changed after refocusing.'
        for ($i = 0; $i -lt 3; $i++) {
            Click-Key 'RESUME'
            # Помещаем проверочное окно над игровым, сохраняя активным игровое окно до реального клика.
            [GrideliumNative]::SetWindowPos($helperWindow, [IntPtr](-1), 0, 0, 0, 0, 0x13) | Out-Null
            $helperRect = Get-NativeClient $helperWindow
            [GrideliumNative]::SetCursorPos($helperRect.X + 40, $helperRect.Y + 40) | Out-Null
            [GrideliumNative]::Mouse(2, 0)
            [GrideliumNative]::Mouse(4, 0)
            Wait-Until { [GrideliumNative]::GetForegroundWindow() -eq $helperWindow } 'Click did not focus the other window.'
            Start-Sleep -Milliseconds 250
            [GrideliumNative]::SetWindowPos($helperWindow, [IntPtr](-2), 0, 0, 0, 0, 0x13) | Out-Null
            Focus-NativeWindow $script:window
            Require-NativeElement $script:window (T 'RESUME') | Out-Null
        }
        Write-Host 'Verified repeated real focus transitions.'
        Click-Key 'RESUME'
        [GrideliumNative]::ShowWindowAsync($script:window, 6) | Out-Null
        Start-Sleep -Milliseconds 550
        [GrideliumNative]::ShowWindowAsync($script:window, 9) | Out-Null
        Focus-NativeWindow $script:window
        Require-NativeElement $script:window (T 'RESUME') | Out-Null
        Photo '08-pause-after-restore'
        Write-Host 'Verified pause and menu after minimizing and restoring.'
        Press-NativeKey $script:window 27
        Wait-Until { $null -eq (Find-NativeElement $script:window (T 'RESUME') 0) } 'Escape did not resume the game.'
        Press-NativeKey $script:window 27
        Require-NativeElement $script:window (T 'RESUME') | Out-Null
        Write-Host 'Verified Escape pause and resume.'
        Press-NativeKey $script:window 32
        Wait-Until { $null -eq (Find-NativeElement $script:window (T 'RESUME') 0) } 'Space did not resume the game.'
        Press-NativeKey $script:window 32
        Require-NativeElement $script:window (T 'RESUME') | Out-Null
        Write-Host 'Verified Space pause and resume.'
        Click-Key 'RESUME'

        # Начинаем перенос проверки обычным движением мыши и переводим фокус, пока кнопка нажата.
        $bounds = Get-NativeClient $script:window
        $board = Game-Geometry
        [GrideliumNative]::SetCursorPos($bounds.X + $board.ToolX, $bounds.Y + $board.ToolY) | Out-Null
        [GrideliumNative]::Mouse(2, 0)
        try {
            [GrideliumNative]::SetCursorPos($board.X + 18, $board.Y + 24) | Out-Null
            Focus-NativeWindow $helperWindow
            Start-Sleep -Milliseconds 250
        } finally { [GrideliumNative]::Mouse(4, 0) }
        Focus-NativeWindow $script:window
        Require-NativeElement $script:window (T 'RESUME') | Out-Null
        Assert ((Read-Player $id).Policy.Split(' ')[6] -eq '0') 'Focus loss consumed an assistant.'
        Click-Key 'MENU'
        Write-Host 'PASS native Alt+Tab, three focus cycles, minimize/restore, Esc, Space and focus during drag'
    } finally {
        [GrideliumNative]::PostMessage($helperWindow, 0x10, [UIntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
}

function Write-LegacyRecord([string] $Kind, [string] $Path, [string] $Payload) {
    [uint64] $sum = 2166136261
    foreach ($byte in [Text.Encoding]::UTF8.GetBytes($Payload)) {
        $sum = (($sum -bxor $byte) * 16777619) -band [uint64]4294967295
    }
    [IO.File]::WriteAllText($Path, "GRIDELIUM $Kind 1 $sum`n$Payload", [Text.UTF8Encoding]::new($false))
}

function Test-Migration {
    $settings = Join-Path $data 'settings.gsv'
    $play = Join-Path $data 'play.gsv'
    $solution = '534678912672195348198342567859761423426853791713924856961537284287419635345286179'
    $givens = '0' + $solution.Substring(1)
    $cells = @(0..80 | ForEach-Object {
        if ($_ -eq 0) { '0 4 0' } else { "$($givens[$_]) 0 0" }
    }) -join ' '
    Write-LegacyRecord 'SETTINGS' $settings "0 1 0 0 1280 720`n"
    $payload = @('1', '0 1 1 1 3 1 0 0 7312', '1', '0 1 1 1 3 1 0 0 1520',
        '91823', $givens, $solution, $cells, '1 1', '0 0 0 0 0 4 0', '') -join "`n"
    Write-LegacyRecord 'PLAY' $play $payload
    $legacyHash = (Get-FileHash -LiteralPath $play).Hash
    $script:language = 'en'
    Start-Game
    Require-NativeElement $script:window (T 'CONTINUE') | Out-Null
    $id = Active-Profile
    $result = Read-Player $id
    Assert ($result.Results -eq 1 -and $result.Givens -eq $givens -and $result.Cells[1] -eq '4' -and
        $result.Policy.Split(' ')[8] -eq '1520') 'R1 session or last compact result was not migrated exactly.'
    Assert ($result.Preferences -match '^0 0 1 ') 'R1 personal preferences did not migrate.'
    Click-Key 'CONTINUE'
    Press-NativeKey $script:window 90 17
    Pause-Game
    Assert ((Read-Player $id).Cells[1] -eq '0') 'R1 history could not be undone after migration.'
    Stop-Game
    Start-Game
    Assert ((Active-Profile) -eq $id -and (Read-Player $id).Results -eq 1) 'R1 result was imported twice.'
    Assert ((Get-FileHash -LiteralPath $play).Hash -eq $legacyHash) 'R1 data were modified.'
    Photo 'migration-continue'
    Write-Host 'PASS stable R1 migration, original bytes, exact notes and migrated Undo'
}

function Resize-Game([int] $Width, [int] $Height) {
    $inside = Get-NativeClient $script:window
    $outer = [GrideliumNative+Rect]::new()
    Assert ([GrideliumNative]::GetWindowRect($script:window, [ref] $outer)) 'Could not read outer window dimensions.'
    $chromeWidth = $outer.Right - $outer.Left - $inside.Width
    $chromeHeight = $outer.Bottom - $outer.Top - $inside.Height
    [GrideliumNative]::SetWindowPos($script:window, [IntPtr]::Zero, 0, 0,
        ($Width+$chromeWidth), ($Height+$chromeHeight), 0x14) | Out-Null
    Wait-Until {
        $size = Get-NativeClient $script:window
        $size.Width -eq $Width -and $size.Height -eq $Height
    } "Could not expose the $Width x $Height client area."
}

function Assert-A4Grid([string] $Image, [double] $GridMm) {
    $bitmap = [Drawing.Bitmap]::new((Join-Path $artifact "$Image.png"))
    try {
        $paperLeft = -1
        $paperRight = -1
        for ($x = [int]($bitmap.Width / 2); $x -lt $bitmap.Width; $x++) {
            $pixel = $bitmap.GetPixel($x, 132)
            if ($pixel.R -gt 242 -and $pixel.G -gt 242 -and $pixel.B -gt 242) {
                if ($paperLeft -lt 0) { $paperLeft = $x }
                $paperRight = $x
            }
        }
        Assert ($paperLeft -ge 0 -and $paperRight -gt $paperLeft) "A4 page is absent from $Image."
        $scale = ($paperRight - $paperLeft + 1) / 210.0
        $left = $paperLeft + (210.0 - $GridMm) / 2 * $scale
        $top = 116.0 + 57.0 * $scale
        $step = $GridMm * $scale / 9.0
        foreach ($vertical in @($false,$true)) {
            for ($edge = 0; $edge -le 9; $edge++) {
                $found = $false
                for ($offset = -3; $offset -le 3 -and -not $found; $offset++) {
                    $dark = 0
                    for ($sample = 0; $sample -lt 9; $sample++) {
                        $x = if ($vertical) { $left + $edge*$step + $offset } else { $left + ($sample+0.32)*$step }
                        $y = if ($vertical) { $top + ($sample+0.32)*$step } else { $top + $edge*$step + $offset }
                        if ($bitmap.GetPixel([int]$x,[int]$y).R -lt 184) { $dark++ }
                    }
                    $found = $dark -ge 8
                }
                Assert $found "Missing preview line $edge (vertical=$vertical) in $Image."
            }
        }
    } finally {
        $bitmap.Dispose()
    }
}

function Test-Presentation {
    if ((Active-Profile) -eq '-') { Create-First 'Presentation Player' | Out-Null }
    Click-Key 'SETTINGS'
    Choose 'WINDOW_MODE' (T 'BORDERLESS')
    Wait-Until { $null -eq (Find-NativeElement $script:window (T 'RESOLUTION') 0 -Interactive) } 'Borderless mode still displays window size.'
    Photo '09-fullscreen-settings'
    Choose 'WINDOW_MODE' (T 'WINDOWED')
    Require-NativeElement $script:window (T 'RESOLUTION') -Interactive | Out-Null
    Choose 'RESOLUTION' ('960 ' + [char]0x00d7 + ' 540')
    Click-Key 'SAVE_SETTINGS'
    Require-NativeElement $script:window (T 'KEEP_DISPLAY') | Out-Null
    Photo '10-display-confirm'
    Wait-Until {
        $bounds = Get-NativeClient $script:window
        $bounds.Width -eq 1280 -and $bounds.Height -eq 720
    } 'The display trial did not roll back automatically.' 15500
    Assert ($null -eq (Find-NativeElement $script:window (T 'KEEP_DISPLAY') 250)) 'The confirmation remained after rollback.'
    Click-Key 'MENU'
    Click-Key 'PLAY'
    if ($null -eq (Find-NativeElement $script:window (T 'PUZZLE_CODE') 250 -Interactive)) { Click-Key 'ADVANCED' }
    Photo '11-advanced-generator'
    Field-Text 'PUZZLE_CODE' 'invalid'
    Click-Key 'START'
    Require-NativeElement $script:window (T 'BAD_CODE') | Out-Null
    Choose 'ASSISTANCE' (T 'NONE')
    Field-Text 'PUZZLE_CODE' '91823'
    Click-Key 'START'
    if (Find-NativeElement $script:window (T 'REPLACE') 750) { Click-Key 'CONFIRM' }
    $id = Active-Profile
    Wait-Until {
        $current = Read-Player $id
        $current.Active -and $current.Code -eq '91823'
    } 'An explicit puzzle code was not accepted.'
    $before = Read-Player $id
    Press-NativeKey $script:window 67
    Press-NativeKey $script:window 82
    $bounds = Get-NativeClient $script:window
    $board = Game-Geometry
    Click-NativePoint $script:window ($bounds.X+$board.ToolX) ($bounds.Y+$board.ToolY)
    Pause-Game
    $after = Read-Player $id
    Assert ($after.Policy.Split(' ')[6] -eq '0' -and $after.Policy.Split(' ')[7] -eq '0' -and
        ($before.Cells -join ' ') -eq ($after.Cells -join ' ')) 'An unavailable assistant was actionable.'
    Click-Key 'MENU'
    Click-Key 'WORKSHOP'
    Click-Key 'ADVANCED'
    Field-Text 'PUZZLE_CODE' '91823'
    Click-Key 'GENERATE'
    Require-NativeElement $script:window (T 'COPY_CODE') | Out-Null
    Click-Key 'ADVANCED'
    Click-Key 'INCLUDE_ANSWER'
    Photo '12-a4-puzzle'
    Choose 'PAGE' (T 'ANSWER_PAGE')
    Photo '13-a4-answer'
    foreach ($size in @(@(964,541), @(1280,720), @(1366,768), @(1440,900), @(1920,1080))) {
        Resize-Game $size[0] $size[1]
        Require-NativeElement $script:window (T 'EXPORT') -Interactive | Out-Null
        Photo "a4-$($size[0])x$($size[1])-answer"
        Assert-A4Grid "a4-$($size[0])x$($size[1])-answer" 90
        Choose 'PAGE' (T 'PUZZLE_PAGE')
        Photo "a4-$($size[0])x$($size[1])-puzzle"
        Assert-A4Grid "a4-$($size[0])x$($size[1])-puzzle" 162
        Choose 'PAGE' (T 'ANSWER_PAGE')
    }
    Resize-Game 1280 720
    Click-Key 'EXPORT'
    Wait-Until {
        [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, (T 'EXPORT')) -ne [IntPtr]::Zero
    } 'Windows did not activate the owned export dialog.'
    $exportDialog = [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, (T 'EXPORT'))
    Press-NativeKey $exportDialog 13
    $pdf = Join-Path $data 'Gridelium.pdf'
    Wait-Until { Test-Path -LiteralPath $pdf } 'The native PDF export produced no file.'
    $content = [IO.File]::ReadAllText($pdf)
    Assert ($content.Contains('/Count 2')) 'The PDF does not contain both puzzle and answer pages.'
    Focus-NativeWindow $script:window
    Click-Key 'PRINT'
    Wait-Until {
        [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '') -ne [IntPtr]::Zero
    } 'Windows did not expose the print dialog.'
    $printDialog = [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '')
    Press-NativeKey $printDialog 27
    if ([GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '') -eq $printDialog) {
        [GrideliumNative]::PostMessage($printDialog, 0x10, [UIntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
    Wait-Until {
        [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '') -eq [IntPtr]::Zero
    } 'The native print dialog did not close after cancellation.'
    Focus-NativeWindow $script:window
    Write-Host 'PASS display rollback, hidden fullscreen size, code validation, disabled assistants and A4 export'
}

function Test-DisplayModes {
    if ((Active-Profile) -eq '-') { Create-First 'Display Player' | Out-Null }
    Click-Key 'SETTINGS'
    $old = Get-NativeClient $script:window
    foreach ($mode in @('FULLSCREEN', 'BORDERLESS')) {
        Choose 'WINDOW_MODE' (T $mode)
        Wait-Until {
            $null -eq (Find-NativeElement $script:window (T 'RESOLUTION') 0 -Interactive)
        } "Window size still appears for $mode."
        Click-Key 'SAVE_SETTINGS'
        Require-NativeElement $script:window (T 'KEEP_DISPLAY') | Out-Null
        Wait-Until {
            $preview = Get-NativeClient $script:window
            $preview.Width -gt $old.Width -or $preview.Height -gt $old.Height
        } "$mode did not display a fullscreen viewport."
        Press-NativeKey $script:window 27
        Wait-Until {
            $restored = Get-NativeClient $script:window
            $restored.Width -eq $old.Width -and $restored.Height -eq $old.Height
        } "$mode did not roll back to the original window."
        Require-NativeElement $script:window (T 'RESOLUTION') -Interactive | Out-Null
        Write-Host "PASS $mode applied a fullscreen viewport and restored the window on Escape"
    }
}

function Test-CustomHelp {
    if ((Active-Profile) -eq '-') { Create-First 'Help Player' | Out-Null }
    Click-Key 'PLAY'
    Choose 'ASSISTANCE' (T 'CUSTOM')
    $bounds = Get-NativeClient $script:window
    $start = (Require-NativeElement $script:window (T 'START') -Interactive).Current.BoundingRectangle
    $code = (Require-NativeElement $script:window (T 'PUZZLE_CODE') -Interactive).Current.BoundingRectangle
    [GrideliumNative]::SetCursorPos([int]($code.X + $code.Width / 2), [int]($start.Top - 18)) | Out-Null
    $wheelDown = [BitConverter]::ToUInt32([BitConverter]::GetBytes([int]-960), 0)
    [GrideliumNative]::Mouse(0x800, $wheelDown)
    Wait-Until { $null -ne (Find-NativeElement $script:window (T 'REVEALS') 0 -Interactive) } 'The mouse wheel did not expose the lower form.'
    $after = (Require-NativeElement $script:window (T 'START') -Interactive).Current.BoundingRectangle
    Assert ($start.Equals($after) -and $after.Bottom -le ($bounds.Y + $bounds.Height)) 'Scrolling moved the primary action.'

    Choose 'CHECKS' (T 'TOOL_LIMITED')
    Field-Text 'CHECK_COUNT' '0'
    Choose 'REVEALS' (T 'TOOL_UNLIMITED')
    Photo '14-custom-assist-limits'
    Click-Key 'START'
    $id = Active-Profile
    Wait-Until { (Read-Player $id).Active } 'The custom policy did not start a game.'
    $policy = (Read-Player $id).Policy.Split(' ')
    Assert ($policy[4] -eq '0' -and $policy[5] -eq '-1') 'The saved check and reveal limits were not independent.'
    Pause-Game
    Stop-Game
    Start-Game
    Click-Key 'CONTINUE'
    $policy = (Read-Player $id).Policy.Split(' ')
    Assert ($policy[4] -eq '0' -and $policy[5] -eq '-1') 'Restart changed the assistance policy.'
    Write-Host 'PASS native wheel, stationary primary actions and independent custom limits across restart'
}

try {
    if ($Scenario -eq 'Migration') {
        Test-Migration
    } else {
        Start-Game
        if ($Scenario -in @('Profiles','All')) { Test-Profiles }
        if ($Scenario -in @('Focus','All')) { Test-Focus }
        if ($Scenario -in @('Presentation','All')) { Test-Presentation }
        if ($Scenario -eq 'DisplayModes') { Test-DisplayModes }
        if ($Scenario -eq 'CustomHelp') { Test-CustomHelp }
    }
    Stop-Game
    $errors = Get-ChildItem -LiteralPath $artifact -Filter 'game-*.log' | Select-String -Pattern 'ERROR:'
    Assert (-not $errors) 'Godot reported errors; see native logs.'
    Write-Host "Artifacts: $artifact"
} finally {
    if ($script:process -and -not $script:process.HasExited) {
        try { Stop-Game } catch { Write-Warning $_.Exception.Message }
    }
}
