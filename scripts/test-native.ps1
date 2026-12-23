[CmdletBinding()]
param(
    [ValidateSet('Profiles', 'Focus', 'Presentation', 'DisplayModes', 'CustomHelp', 'Migration', 'Campaign', 'Workshop', 'WorkshopR5', 'LargeBoards', 'Interface', 'All')]
    [string] $Scenario = 'All',
    [switch] $UsePackage,
    [switch] $List
)

if ($List) {
    (Get-Command $PSCommandPath).Parameters['Scenario'].Attributes.ValidValues
    return
}
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'native-ui.ps1')
. (Join-Path $PSScriptRoot 'workshop-native.ps1')
$project = Split-Path -Parent $PSScriptRoot
$game = Join-Path $project 'game'
$editor = Join-Path $project '.local/tools/godot/Godot_v4.8-stable_win64.exe'
$package = Join-Path $project 'out/windows-x64/Gridelium.exe'
$nativeArtifactFolder = switch ($Scenario) {
    'Workshop' { '.local/r4-native/' }
    'Campaign' { '.local/r3-native/' }
    'LargeBoards' { '.local/r5-native/' }
    'WorkshopR5' { '.local/r5-native/' }
    'Interface' { '.local/interface-native/' }
    default { '.local/r2-native/' }
}
$artifact = Join-Path $project ($nativeArtifactFolder + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + "-$PID")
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
    $control = Require-NativeElement $script:window (T $Key) -Interactive
    Click-NativeElement $script:window $control
    Wait-Until { $control.Current.HasKeyboardFocus } "The field $Key did not receive keyboard focus."
    Press-NativeKey $script:window 36
    Press-NativeKey $script:window 35 16
    if ($Value.Length -eq 0) { Press-NativeKey $script:window 8 }
    else { [GrideliumNative]::TypeText($Value) }
    $pattern = $null
    if ($control.TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern, [ref]$pattern)) {
        Wait-Until { $pattern.Current.Value -ceq $Value } "The field $Key did not receive the requested text."
    } else {
        Start-Sleep -Milliseconds 150
    }
}
function Choose([string] $Field, [string] $Value) {
    $tab = switch ($Field) { 'LANGUAGE' { 'TAB_INTERFACE' } 'PANEL_MODE' { 'TAB_CONTROLS' }
        'WINDOW_MODE' { 'TAB_DISPLAY' } 'RESOLUTION' { 'TAB_DISPLAY' } }
    if ($tab) { Click-Key $tab }
    Click-Key $Field
    Click-Name $Value
}
function Profile-Button([string] $Name) { $Name }

function Read-TestDataLines([string] $Path) {
    # Дескриптор проверки даёт приложению атомарно заменить файл во время чтения.
    $sharing = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $stream = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, $sharing)
    try {
        $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::UTF8)
        try { $reader.ReadToEnd() -split '\r?\n' } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}

function Active-Profile {
    $lines = Read-TestDataLines (Join-Path $data 'profiles.gsv')
    $lines[3]
}
function Player-File([string] $Id) { Join-Path $data "profiles/$Id/player.gsv" }

function Read-Player([string] $Id) {
    $lines = Read-TestDataLines (Player-File $Id)
    $extra = [int]($lines[0] -like 'GRIDELIUM PLAYER 2 *')
    if ($lines[3 + $extra] -eq '0') {
        return @{ Preferences = $lines[2]; Active = $false; Results = [int]$lines[4 + $extra] }
    }
    $end = [array]::IndexOf($lines, '"')
    if ($lines[3 + $extra] -ne '1' -or $end -lt (13 + $extra)) { throw 'Unexpected player snapshot record.' }
    $extended = $lines[4 + $extra] -like '*"GRIDELIUM PLAY 2 *'
    $grid = 9 + $extra + [int]$extended
    @{
        Preferences = $lines[2]
        Active = $true
        Attempt = $lines[4 + $extra].Split(' ')[0]
        Policy = $lines[7 + $extra]
        Code = $lines[8 + $extra]
        Format = if ($extended) { [int]$lines[$grid - 1].Split(' ')[0] } else { 9 }
        Givens = if ($extended) { @((-split $lines[$grid].Trim()) | ForEach-Object { [int]$_ }) } else { $lines[$grid] }
        Solution = if ($extended) { @((-split $lines[$grid + 1].Trim()) | ForEach-Object { [int]$_ }) } else { $lines[$grid + 1] }
        Cells = (-split $lines[$grid + 2].Trim())
        History = $lines[($grid + 3)..($end-1)] -join '|'
        Results = [int]$lines[$end+1]
    }
}

function Game-Geometry([int] $Size = 9) {
    $client = Get-NativeClient $script:window
    $scale = [Math]::Max(0.70, [Math]::Min(1.22, $client.Height / 720.0))
    $rail = [Math]::Round(306 * $scale)
    $gap = [Math]::Round(32 * $scale)
    $available = [Math]::Min($client.Height - 136*$scale, $client.Width - $rail - $gap - 64*$scale)
    if ($Size -eq 9) { $available = [Math]::Min(810, $available) }
    $side = [Math]::Floor($available/$Size)*$Size
    @{
        X = $client.X + [Math]::Round(($client.Width-$side-$rail-$gap)*0.5)
        Y = $client.Y + [Math]::Round(($client.Height-[Math]::Max($side,503*$scale))*0.5+15*$scale)
        Step = $side/$Size
        Scale = $scale
        Side = $side
        Rail = $rail
        RailX = $client.X + [Math]::Round(($client.Width-$side-$rail-$gap)*0.5) + $side + $gap
        ToolX = [Math]::Round(($client.Width-$side-$rail-$gap)*0.5) + $side + $gap + [Math]::Round(72*$scale)
        ToolY = [Math]::Round(($client.Height-[Math]::Max($side,503*$scale))*0.5+15*$scale) + [Math]::Round(266*$scale)
    }
}
function Cell([int] $Index, [int] $Size = 9) {
    $board = Game-Geometry $Size
    $left = $board.X + ($Index % $Size) * $board.Step
    $top = $board.Y + [Math]::Floor($Index / $Size) * $board.Step
    $sample = [Drawing.Bitmap]::new(1, 1)
    $graphics = [Drawing.Graphics]::FromImage($sample)
    try {
        for ($attempt = 0; $attempt -lt 3; $attempt++) {
            Click-NativePoint $script:window ([int]($left + $board.Step / 2)) ([int]($top + $board.Step / 2))
            for ($frame = 0; $frame -lt 6; $frame++) {
                $graphics.CopyFromScreen([int]($left + $board.Step * 0.15),
                    [int]($top + $board.Step * 0.16), 0, 0, $sample.Size)
                $color = $sample.GetPixel(0, 0)
                $rgb = '{0:x2}{1:x2}{2:x2}' -f $color.R, $color.G, $color.B
                if ($rgb -in @('edd2a6', 'a9c8ed', 'eaaed4', 'e7c9a5')) { return }
                Start-Sleep -Milliseconds 25
            }
        }
        throw "The board did not select cell $Index at the expected position."
    } finally {
        $graphics.Dispose()
        $sample.Dispose()
    }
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
    Wait-FittedBoard 9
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
    Wait-Until { (Read-Player $a).Cells[3*$aBlank[0]+1] -eq '2' } 'Player A candidate was not saved.'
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
    Click-Key 'TAB_SOUND'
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
    Click-Key 'PLAY'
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
    Click-Key 'PLAY'
    if (Find-NativeElement $script:window (T 'CONTINUE') 250) { Click-Key 'CONTINUE' }
    else { Click-Key 'START'; Wait-FittedBoard 9 }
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
    Click-Key 'PLAY'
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
        $paperTop = -1
        for ($y = 112; $y -lt 200 -and $paperTop -lt 0; $y++) {
            $start = -1
            for ($x = 0; $x -lt $bitmap.Width; $x++) {
                $pixel = $bitmap.GetPixel($x, $y)
                if ($pixel.R -gt 242 -and $pixel.G -gt 242 -and $pixel.B -gt 242) {
                    if ($start -lt 0) { $start = $x }
                } else {
                    if ($start -ge 0 -and $x - $start -ge 100) {
                        $paperLeft = $start
                        $paperRight = $x - 1
                        $paperTop = $y
                        break
                    }
                    $start = -1
                }
            }
        }
        Assert ($paperLeft -ge 0 -and $paperRight -gt $paperLeft) "A4 page is absent from $Image."
        $scale = ($paperRight - $paperLeft + 1) / 210.0
        $left = $paperLeft + (210.0 - $GridMm) / 2 * $scale
        $top = $paperTop + 57.0 * $scale
        $step = $GridMm * $scale / 9.0
        foreach ($vertical in @($false,$true)) {
            for ($edge = 0; $edge -le 9; $edge++) {
                # Тонкий штрих PDF растеризуется с частичным покрытием нескольких пикселей.
                $dark = 0
                for ($sample = 0; $sample -lt 9; $sample++) {
                    $totalInk = 0
                    for ($offset = -3; $offset -le 3; $offset++) {
                        $x = if ($vertical) { $left + $edge*$step + $offset } else { $left + ($sample+0.32)*$step }
                        $y = if ($vertical) { $top + ($sample+0.32)*$step } else { $top + $edge*$step + $offset }
                        $totalInk += (255 - $bitmap.GetPixel([int]$x,[int]$y).R)
                    }
                    if ($totalInk -ge 35) { $dark++ }
                }
                Assert ($dark -ge 8) "Missing preview line $edge (vertical=$vertical) in $Image."
            }
        }
    } finally {
        $bitmap.Dispose()
    }
}

function Set-QuickPreviewDisplay([string] $Mode) {
    Click-Key 'BACK'
    Click-Key 'MENU'
    Click-Key 'SETTINGS'
    Choose 'WINDOW_MODE' (T $Mode)
    Click-Key 'SAVE_SETTINGS'
    Click-Key 'CONFIRM'
    Click-Key 'MENU'
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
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
    Click-Key 'WORK_QUICK'
    Click-NativeElement $script:window (Get-QuickFormControl 'ADVANCED')
    Set-QuickPuzzleCode '91823'
    Wait-QuickOutput
    Click-NativeElement $script:window (Get-QuickFormControl 'ADVANCED')
    Click-NativeElement $script:window (Get-QuickFormControl 'INCLUDE_ANSWER')
    Photo '12-a4-puzzle'
    Go-PreviewPage 2
    Photo '13-a4-answer'
    foreach ($size in @(@(964,541), @(1280,720), @(1366,768), @(1440,900))) {
        Resize-Game $size[0] $size[1]
        Require-NativeElement $script:window (T 'EXPORT') -Interactive | Out-Null
        Photo "a4-$($size[0])x$($size[1])-answer"
        Assert-A4Grid "a4-$($size[0])x$($size[1])-answer" 90
        Go-PreviewPage 1
        Photo "a4-$($size[0])x$($size[1])-puzzle"
        Assert-A4Grid "a4-$($size[0])x$($size[1])-puzzle" 162
        Go-PreviewPage 2
    }
    Set-QuickPreviewDisplay 'FULLSCREEN'
    Go-PreviewPage 2
    Photo 'a4-fullscreen-answer'
    Assert-A4Grid 'a4-fullscreen-answer' 90
    Go-PreviewPage 1
    Photo 'a4-fullscreen-puzzle'
    Assert-A4Grid 'a4-fullscreen-puzzle' 162
    Set-QuickPreviewDisplay 'WINDOWED'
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
    Click-Key 'PLAY'
    Click-Key 'CONTINUE'
    $policy = (Read-Player $id).Policy.Split(' ')
    Assert ($policy[4] -eq '0' -and $policy[5] -eq '-1') 'Restart changed the assistance policy.'
    Write-Host 'PASS native wheel, stationary primary actions and independent custom limits across restart'
}

function Read-Campaign([string] $Player) {
    $path = Join-Path $data "profiles/$Player/campaign.gsv"
    $result = @{ Preferences = @('0', '0', '0', '0'); Active = @{}; Records = @() }
    if (-not (Test-Path -LiteralPath $path)) { return $result }
    $lines = Read-TestDataLines $path
    Assert ($lines[0] -match '^GRIDELIUM CAMPAIGN 1 \d+$' -and $lines[1] -eq '1') 'Unexpected campaign manifest.'
    $result.Preferences = -split $lines[3]
    $activeCount = [int]$lines[4]
    for ($i = 0; $i -lt $activeCount; $i++) {
        $mission, $id = -split $lines[5 + $i]
        $result.Active[$mission] = $id
    }
    $recentIndex = 5 + $activeCount
    $countIndex = $recentIndex + 1 + [int]$lines[$recentIndex]
    $result.Records = @(for ($i = 1; $i -le [int]$lines[$countIndex]; $i++) {
        $fields = -split $lines[$countIndex + $i]
        Assert ($fields.Count -eq 16) 'Unexpected compact campaign result.'
        [pscustomobject]@{
            Id = $fields[0]; Mission = $fields[1]; Preset = [int]$fields[2]; Difficulty = [int]$fields[3]
            Checks = [int]$fields[8]; Reveals = [int]$fields[9]; Points = [int]$fields[12]; Seed = $fields[14]
        }
    })
    $result
}

function Read-CampaignAttempt([string] $Player, [string] $Id) {
    $path = Join-Path $data "profiles/$Player/campaign-attempts/$Id.gsv"
    $lines = Read-TestDataLines $path
    $end = [array]::IndexOf($lines, '"')
    Assert ($lines[0] -match '^GRIDELIUM CAMPAIGN-ATTEMPT 1 \d+$' -and $end -ge 14 -and $lines[7] -eq '1') `
        'Unexpected campaign attempt snapshot.'
    @{
        Id = $Id; Mission = $lines[3]; Preset = [int]$lines[4]; Policy = (-split $lines[8]); Seed = $lines[9]
        Givens = $lines[10]; Solution = $lines[11]; Cells = (-split $lines[12].Trim())
        History = ($lines[13..($end - 1)] -join '|')
    }
}

function Mission-Name([int] $Number) { (T 'MISSION_NAME').Replace('{number}', "$Number") }
function Mission-Id([int] $Number, [string] $Chapter = 'classic') { '{0}-{1:00}' -f $Chapter, $Number }

function Return-ToMissionMap {
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        if (Find-NativeElement $script:window (Mission-Name 1) 250 -Interactive) { return }
        if (Find-NativeElement $script:window (T 'LEAVE_ATTEMPT') 250 -Interactive) { Click-Key 'LEAVE_ATTEMPT' }
        else { Click-Key 'BACK' }
        if (Find-NativeElement $script:window (Mission-Name 1) 700 -Interactive) { return }
    }
    throw 'The mission map did not open after native input.'
}

function Open-Mission([int] $Number) {
    $name = Mission-Name $Number
    $bounds = Get-NativeClient $script:window
    $bottom = $bounds.Y + $bounds.Height - 40
    $scrollX = [int]($bounds.X + $bounds.Width / 2)
    $scrollY = [int]($bounds.Y + $bounds.Height * 0.67)
    for ($step = 0; $step -lt 9; $step++) {
        $item = Find-NativeElement $script:window $name 200 -Interactive
        if ($item) {
            $rect = $item.Current.BoundingRectangle
            if ($rect.Top -ge ($bounds.Y + 112) -and $rect.Bottom -le $bottom) {
                Assert ($item.Current.IsEnabled) "The next mission is still locked: $name."
                Click-NativeElement $script:window $item
                if (Find-NativeElement $script:window (T 'MISSION_PRESET') 1000 -Interactive) { return }
            }
        }
        $wheel = if ($step -eq 0) { 12 } else { -2 }
        Scroll-NativeAt $script:window $scrollX $scrollY $wheel
        Start-Sleep -Milliseconds 130
    }
    throw "Mission is outside the reachable map: $name."
}

function Start-Mission([string] $Player, [string] $Mission, [string] $Preset, [string] $Action = 'MISSION_START') {
    $previous = (Read-Campaign $Player).Active[$Mission]
    Choose 'MISSION_PRESET' (T $Preset)
    Click-Key $Action
    if ($Action -eq 'MISSION_RESTART') { Click-Key 'CONFIRM' }
    Wait-Until {
        $active = (Read-Campaign $Player).Active[$Mission]
        $active -and $active -ne $previous
    } "The new attempt was not published for $Mission." 12000
    Read-CampaignAttempt $Player (Read-Campaign $Player).Active[$Mission]
}

function Win-Mission([string] $Player, [hashtable] $Attempt, [int] $ExpectedPoints) {
    Wait-FittedBoard 9
    for ($pass = 0; $pass -lt 3; $pass++) {
        if ((Read-Campaign $Player).Active[$Attempt.Mission] -ne $Attempt.Id) { break }
        try { $current = if ($pass -eq 0) { $Attempt } else { Read-CampaignAttempt $Player $Attempt.Id } }
        catch {
            if ((Read-Campaign $Player).Active[$Attempt.Mission] -ne $Attempt.Id) { break }
            throw
        }
        $remaining = @(0..80 | Where-Object { $current.Cells[3 * $_] -ne [string]$current.Solution[$_] })
        if ($pass -gt 0 -and $remaining.Count -gt 0) {
            Write-Host "Retrying $($remaining.Count) native cell inputs for $($Attempt.Mission)."
        }
        foreach ($index in $remaining) {
            Cell $index
            Press-NativeKey $script:window (48 + [int]([string]$Attempt.Solution[$index]))
        }
        Start-Sleep -Milliseconds 175
    }
    Wait-Until {
        $state = Read-Campaign $Player
        -not $state.Active.ContainsKey($Attempt.Mission) -and @($state.Records | Where-Object Id -eq $Attempt.Id).Count -eq 1
    } "The victory did not publish a single compact record for $($Attempt.Mission)." 8000
    Require-NativeElement $script:window ((T 'MISSION_SCORE').Replace('{points}', "$ExpectedPoints")) | Out-Null
    $record = (Read-Campaign $Player).Records | Where-Object Id -eq $Attempt.Id
    Assert ($record.Points -eq $ExpectedPoints -and $record.Seed -eq $Attempt.Seed) 'The compact result does not match the visible score and attempt.'
    $record
}

function Complete-Tutorial([string] $Player, [hashtable] $KnownEasy) {
    Click-Key 'CAMPAIGN_TUTORIAL'
    $scratch = @(0..80 | Where-Object { $KnownEasy.Givens[$_] -eq '0' })[0]
    $digit = 48 + [int]([string]$KnownEasy.Solution[$scratch])
    Photo '08-tutorial'
    Cell $scratch
    Press-NativeKey $script:window $digit
    Press-NativeKey $script:window 8
    Press-NativeKey $script:window $digit 17
    Press-NativeKey $script:window 90 17
    Press-NativeKey $script:window 89 17
    Press-NativeKey $script:window $digit
    Press-NativeKey $script:window 72
    Press-NativeKey $script:window 67
    Press-NativeKey $script:window 82
    Wait-Until { (Read-Campaign $Player).Preferences[1] -eq '2' } 'The played tutorial did not complete.'
    Require-NativeElement $script:window (T 'CHAPTER_CLASSIC') -Interactive | Out-Null
}

function Test-Campaign {
    $aName = 'Valeria'
    $bName = 'Boris'
    $a = Create-First $aName
    Click-Key 'CAMPAIGN'
    Require-NativeElement $script:window (T 'CAMPAIGN_WELCOME') | Out-Null
    Photo '01-campaign-intro'
    Click-Key 'CAMPAIGN_SKIP'
    $gate = (T 'CHAPTER_GATE').Replace('{points}', '10050').Replace('{chapter}', (T 'CHAPTER_CLASSIC'))
    Require-NativeElement $script:window $gate | Out-Null
    $lockedChapter = Require-NativeElement $script:window (T 'CHAPTER_BLUEPRINT') -Interactive
    Assert (-not $lockedChapter.Current.IsEnabled) 'Blueprint is initially unlocked.'
    Photo '02-chapters-before'
    Click-Key 'CHAPTER_CLASSIC'
    $lockedMission = Require-NativeElement $script:window (Mission-Name 5) -Interactive
    Assert (-not $lockedMission.Current.IsEnabled) 'Only the initial phase should be unlocked.'
    Photo '03-map-before'

    Open-Mission 3
    $third = Start-Mission $a (Mission-Id 3) 'MEDIUM'
    $blanks = @(0..80 | Where-Object { $third.Givens[$_] -eq '0' })
    Cell $blanks[0]
    Press-NativeKey $script:window 49 17
    Wait-Until { (Read-CampaignAttempt $a $third.Id).Cells[3*$blanks[0]+1] -eq '2' } 'The mission note was not saved.'
    Cell $blanks[1]
    Press-NativeKey $script:window (48 + [int]([string]$third.Solution[$blanks[1]]))
    Press-NativeKey $script:window 90 17
    Pause-Game
    Photo '04-mission-pause'
    Click-Key 'RESUME'
    Pause-Game
    $thirdSaved = Read-CampaignAttempt $a $third.Id
    Assert ($thirdSaved.Cells[3 * $blanks[0] + 1] -eq '2' -and $thirdSaved.Cells[3 * $blanks[1]] -eq '0') `
        'The postponed mission lost its note or Undo cursor.'
    Return-ToMissionMap
    Open-Mission 4
    $fourth = Start-Mission $a (Mission-Id 4) 'EASY'
    Pause-Game
    Return-ToMissionMap
    $active = (Read-Campaign $a).Active
    Assert ($active[(Mission-Id 3)] -eq $third.Id -and $active[(Mission-Id 4)] -eq $fourth.Id) `
        'Two missions did not keep their independent active attempts.'

    Open-Mission 1
    Photo '05-mission-setup'
    $first = Start-Mission $a (Mission-Id 1) 'EASY'
    $reveal = @(0..80 | Where-Object { $first.Givens[$_] -eq '0' })[0]
    Cell $reveal
    Press-NativeKey $script:window 82
    Wait-Until { (Read-CampaignAttempt $a $first.Id).Policy[7] -eq '1' } 'The real reveal action was not saved.'
    $first = Read-CampaignAttempt $a $first.Id
    $firstScore = Win-Mission $a $first 729
    Assert ($firstScore.Reveals -eq 1 -and $firstScore.Checks -eq 0) 'The result lost the actual assistant use.'
    Return-ToMissionMap
    Open-Mission 1
    $repeat = Start-Mission $a (Mission-Id 1) 'VERY_HARD' 'MISSION_REPLAY'
    Assert ($repeat.Id -ne $first.Id -and $repeat.Givens -ne $first.Givens -and $repeat.Preset -eq 3) 'A replay reused the first puzzle or the first preset.'
    Photo '06-classic-mission'
    $null = Win-Mission $a $repeat 1000
    Require-NativeElement $script:window ((T 'MISSION_PREVIOUS').Replace('{points}', '729')) | Out-Null
    Require-NativeElement $script:window ((T 'MISSION_CAMPAIGN_GAIN').Replace('{points}', '271')) | Out-Null
    Require-NativeElement $script:window (T 'MISSION_NEW_RECORD') | Out-Null
    Photo '07-mission-new-record'
    Return-ToMissionMap

    # Все победы здесь получены обычным нативным вводом. Снимок поставляет только подсказку решателю сценария.
    foreach ($number in @(2, 5, 6, 7, 8, 9, 10, 13, 14, 15)) {
        if ($number -eq 15) {
            Click-Key 'BACK'
            Require-NativeElement $script:window $gate | Out-Null
            Click-Key 'CHAPTER_CLASSIC'
        }
        Open-Mission $number
        $attempt = Start-Mission $a (Mission-Id $number) 'VERY_HARD'
        $null = Win-Mission $a $attempt 1000
        Return-ToMissionMap
    }
    $route = Read-Campaign $a
    Assert ($route.Records.Count -eq 12 -and $route.Active.Count -eq 2) 'Campaign history or unfinished attempts changed unexpectedly.'
    Click-Key 'BACK'
    Photo '09-chapter-unlocked'
    Click-Key 'CHAPTER_BLUEPRINT'
    Open-Mission 1
    $blueprint = Start-Mission $a (Mission-Id 1 'blueprint') 'EASY'
    Photo '10-blueprint-mission'
    $null = Win-Mission $a $blueprint 760
    Return-ToMissionMap
    Resize-Game 964 541
    Require-NativeElement $script:window (T 'BACK') -Interactive | Out-Null
    Photo '11-map-compact'
    Resize-Game 1280 720
    Click-Key 'BACK'
    Click-Key 'MENU'
    Assert ((Read-Player $a).Results -eq 0 -and -not (Read-Player $a).Active) 'Campaign scores leaked into free play.'
    Click-Key 'PLAY'
    Choose 'FREE_THEME' (T 'CHAPTER_BLUEPRINT')
    Assert ((Read-Campaign $a).Preferences[3] -eq '1') 'The earned theme was not selectable in free play.'
    Click-Key 'MENU'

    Click-Name (Profile-Button $aName)
    Click-Key 'PROFILE_CREATE'
    Field-Text 'PROFILE_NAME' $bName
    Click-Key 'PROFILE_CREATE'
    Require-NativeElement $script:window (Profile-Button $bName) | Out-Null
    $b = Active-Profile
    Assert ($b -ne $a -and (Read-Campaign $b).Records.Count -eq 0) 'Campaign history leaked between local profiles.'
    Click-Key 'SETTINGS'
    Choose 'LANGUAGE' (T 'LANG_EN')
    Click-Key 'SAVE_SETTINGS'
    $script:language = 'en'
    Click-Key 'MENU'
    Click-Key 'PLAY'
    Click-Key 'FREE_THEME_SHOW_ALL'
    Choose 'FREE_THEME' (T 'CHAPTER_SPACE')
    Choose 'DIFFICULTY' (T 'EASY')
    Click-Key 'ADVANCED'
    Field-Text 'PUZZLE_CODE' '91823'
    Click-Key 'START'
    Wait-Until { (Read-Player $b).Active } 'Free play no longer starts after selecting a theme.'
    $knownEasy = Read-Player $b
    Assert ($knownEasy.Code -eq '91823' -and (Read-Campaign $b).Preferences[3] -eq '3') 'Free board theme or puzzle code did not persist.'
    Photo '12-free-theme'
    Pause-Game
    Click-Key 'MENU'
    Click-Key 'CAMPAIGN'
    Complete-Tutorial $b $knownEasy
    Assert ((Read-Player $b).Attempt -eq $knownEasy.Attempt -and (Read-Player $b).Results -eq 0 -and
        (Read-Campaign $b).Records.Count -eq 0) 'Tutorial affected the free save or awarded a result.'
    Click-Key 'CHAPTER_CLASSIC'
    Open-Mission 1
    $bFirst = Start-Mission $b (Mission-Id 1) 'EASY'
    $null = Win-Mission $b $bFirst 760
    Return-ToMissionMap
    Open-Mission 1
    Click-Key 'MISSION_RANKING'
    Require-NativeElement $script:window $aName | Out-Null
    Require-NativeElement $script:window $bName | Out-Null
    Choose 'RATING_PRESET' (T 'EASY')
    Require-NativeElement $script:window ((T 'MISSION_POINTS').Replace('{points}', '729')) | Out-Null
    Require-NativeElement $script:window ((T 'MISSION_POINTS').Replace('{points}', '760')) | Out-Null
    Assert ((Active-Profile) -eq $b -and (Read-Player $b).Attempt -eq $knownEasy.Attempt) 'Reading rankings switched or modified the current profile.'
    Photo '13-mission-leaderboard'
    Click-Key 'BACK'
    Return-ToMissionMap
    Click-Key 'BACK'
    Click-Key 'MENU'
    Click-Key 'RANKINGS'
    Require-NativeElement $script:window ((T 'MISSION_POINTS').Replace('{points}', '11760')) | Out-Null
    Photo '14-overall-leaderboard'
    Choose 'RATING_SCOPE' (T 'RATING_BY_CHAPTER')
    Choose 'RATING_CHAPTER' (T 'CHAPTER_BLUEPRINT')
    Require-NativeElement $script:window ((T 'MISSION_POINTS').Replace('{points}', '760')) | Out-Null
    Require-NativeElement $script:window $aName | Out-Null
    Assert ($null -eq (Find-NativeElement $script:window $bName 200)) 'A profile with no chapter wins received a ranking row.'
    Click-Key 'MENU'

    Open-Player $bName $aName
    $script:language = 'ru'
    Stop-Game
    Start-Game
    Require-NativeElement $script:window (Profile-Button $aName) | Out-Null
    Assert ((Active-Profile) -eq $a -and (Read-Campaign $a).Records.Count -eq 13) 'Campaign progress or the active profile did not survive restart.'
    Click-Key 'CAMPAIGN'
    Click-Key 'CHAPTER_CLASSIC'
    Open-Mission 3
    Require-NativeElement $script:window (T 'MISSION_RESTART') -Interactive | Out-Null
    Click-Key 'MISSION_CONTINUE'
    $restored = Read-CampaignAttempt $a $third.Id
    Assert ($restored.Givens -eq $thirdSaved.Givens -and $restored.History -eq $thirdSaved.History -and
        ($restored.Cells -join ' ') -eq ($thirdSaved.Cells -join ' ') -and
        [long]$restored.Policy[8] -ge [long]$thirdSaved.Policy[8]) 'Restart failed to restore the original board, history or active time.'
    Press-NativeKey $script:window 89 17
    Pause-Game
    Assert ((Read-CampaignAttempt $a $third.Id).Cells[3 * $blanks[1]] -eq [string]$third.Solution[$blanks[1]]) `
        'Redo did not work after restoring the earlier mission.'
    Photo '15-restored-mission-pause'
    Return-ToMissionMap
    Click-Key 'BACK'
    Click-Key 'MENU'
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
    Photo '16-workshop-after-campaign'
    Click-Key 'EXPORT'
    Wait-Until {
        [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, (T 'EXPORT')) -ne [IntPtr]::Zero
    } 'The workshop export dialog did not open after campaign play.'
    $dialog = [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, (T 'EXPORT'))
    Press-NativeKey $dialog 13
    $pdf = Join-Path $data 'Gridelium.pdf'
    Wait-Until { (Test-Path -LiteralPath $pdf) -and [IO.File]::ReadAllText($pdf).Contains('/Count 1') } `
        'The workshop did not emit a one-page PDF after campaign play.'
    Write-Host 'PASS two native players, skipped and completed tutorial, separate attempts and restored Redo, replay and records, chapter thresholds, rewards, all local ranking scopes, free play and A4 export'
}

function Enter-BoardNumber([int] $Value, [byte] $Modifier = 0) {
    Press-NativeKey $script:window 13 $Modifier
    foreach ($digit in "$Value".ToCharArray()) {
        Press-NativeKey $script:window ([byte]$digit)
    }
    Press-NativeKey $script:window 13
}

function Wait-FittedBoard([int] $Size) {
    $pixel = [Drawing.Bitmap]::new(1, 1)
    $graphics = [Drawing.Graphics]::FromImage($pixel)
    try {
        Wait-Until {
            $board = Game-Geometry $Size
            $visible = $true
            foreach ($corner in @(@(0.15, 0.15), @(($Size - 0.15), ($Size - 0.15)))) {
                $graphics.CopyFromScreen([int]($board.X + $corner[0] * $board.Step),
                    [int]($board.Y + $corner[1] * $board.Step), 0, 0, $pixel.Size)
                $ink = $pixel.GetPixel(0, 0)
                $visible = $visible -and $ink.R -gt 145 -and $ink.G -gt 155 -and $ink.B -gt 130
            }
            $visible
        } "The fitted $Size grid was not rendered at both expected viewport corners." 8500
    } finally {
        $graphics.Dispose()
        $pixel.Dispose()
    }
}

function Test-LargeBoards {
    $player = Create-First 'R5'
    Click-Key 'SETTINGS'
    Choose 'PANEL_MODE' (T 'PANEL_DRAG')
    Click-Key 'SAVE_SETTINGS'
    Click-Key 'MENU'
    Require-NativeElement $script:window (T 'PLAY') | Out-Null
    foreach ($size in @(12, 16)) {
        Click-Key 'PLAY'
        Choose 'PUZZLE_FORMAT' "${size}×${size}"
        Click-Key 'START'
        if ($size -eq 16) { Click-Key 'CONFIRM' }
        Wait-Until { (Read-Player $player).Format -eq $size } "The $size grid did not start."
        $attempt = Read-Player $player
        $cell = 0..($attempt.Givens.Count - 1) | Where-Object {
            $attempt.Givens[$_] -eq 0 -and $attempt.Solution[$_] -ge 10
        } | Select-Object -First 1
        Assert ($null -ne $cell) 'The generated puzzle had no editable double-digit cell.'
        $solution = $attempt.Solution[$cell]
        Cell $cell $size
        Enter-BoardNumber $solution 17
        $note = 1 -shl $solution
        Wait-Until { (Read-Player $player).Cells[$cell * 3 + 1] -eq $note } 'Double-digit note was not recorded.'
        Photo "r5-$size-note"

        $before_pan = (Read-Player $player).Cells -join ' '
        $board = Game-Geometry $size
        $middleX = [int]($board.X + $board.Side / 2)
        $middleY = [int]($board.Y + $board.Side / 2)
        [GrideliumNative]::Key(17, $false)
        try {
            Scroll-NativeAt $script:window $middleX $middleY 2
            Start-Sleep -Milliseconds 120
        } finally {
            [GrideliumNative]::Key(17, $true)
        }
        Drag-NativeAt $script:window $middleX $middleY ($middleX + 64) ($middleY + 48) -Pan
        Assert (((Read-Player $player).Cells -join ' ') -eq $before_pan) 'Pan or zoom changed the grid.'
        Photo "r5-$size-zoom"
        Press-NativeKey $script:window 70
        Wait-FittedBoard $size
        Cell $cell $size
        Press-NativeKey $script:window 13
        Press-NativeKey $script:window 49
        Press-NativeKey $script:window 27
        Assert ((Read-Player $player).Cells[$cell * 3] -eq 0) 'Cancelling decimal entry changed the cell.'

        $gap = 8 * $board.Scale
        $key = ($board.Rail - 3 * $gap) / 4
        $digitX = [int]($board.RailX + (($solution - 1) % 4) * ($key + $gap) + $key / 2)
        $pitch = if ($size -eq 16) { 47 } else { 62 }
        $digitY = [int]($board.Y + (70 + [Math]::Floor(($solution - 1)/4) * $pitch) * $board.Scale)
        $cellX = [int]($board.X + ($cell % $size + 0.5) * $board.Step)
        $cellY = [int]($board.Y + ([Math]::Floor($cell / $size) + 0.5) * $board.Step)
        Drag-NativeAt $script:window $digitX $digitY $cellX $cellY
        Wait-Until { (Read-Player $player).Cells[$cell * 3] -eq $solution } 'Dragging a double-digit value failed.'
        Press-NativeKey $script:window 69
        Wait-Until { (Read-Player $player).Cells[$cell * 3] -eq 0 } 'Erase did not remove the double-digit value.'
        Press-NativeKey $script:window 90 17
        Wait-Until { (Read-Player $player).Cells[$cell * 3] -eq $solution } 'Undo did not restore the double-digit value.'
        Press-NativeKey $script:window 67
        Wait-Until { (Read-Player $player).Cells[$cell * 3 + 2] -eq 1 } 'Check did not confirm the double-digit value.'
        Photo "r5-$size-confirmed"
        Pause-Game
        if ($size -eq 12) { Click-Key 'MENU' }
    }
    $before = Read-Player $player
    Stop-Game
    Start-Game
    Click-Key 'PLAY'
    Click-Key 'CONTINUE'
    $after = Read-Player $player
    $restored = $after.Attempt -eq $before.Attempt -and ($after.Cells -join ' ') -eq ($before.Cells -join ' ')
    Assert $restored 'The 16×16 attempt did not survive restart.'
    Resize-Game 964 541
    Wait-FittedBoard 16
    Photo 'r5-16-compact'
    Pause-Game
    Click-Key 'MENU'
    Click-Key 'SETTINGS'
    Choose 'LANGUAGE' (T 'LANG_EN')
    Choose 'WINDOW_MODE' (T 'FULLSCREEN')
    Click-Key 'SAVE_SETTINGS'
    $script:language = 'en'
    Require-NativeElement $script:window (T 'KEEP_DISPLAY') | Out-Null
    Click-Key 'CONFIRM'
    Click-Key 'MENU'
    Click-Key 'PLAY'
    Click-Key 'CONTINUE'
    Wait-FittedBoard 16
    Photo 'r5-16-fullscreen-en'
    Write-Host 'PASS 12x12 and 16x16 native notes, pan and zoom, drag, erase, undo, check, restart, compact and English fullscreen layout'
}

function Test-Interface {
    $owner = Create-First 'Irwyn'
    foreach ($size in @(@(964, 541), @(1280, 720), @(1440, 900))) {
        Resize-Game $size[0] $size[1]
        Start-Sleep -Milliseconds 340
        Photo "menu-$($size[0])x$($size[1])-ru"
    }
    Resize-Game 1280 720
    Start-Sleep -Milliseconds 260
    Press-NativeKey $script:window 9
    Photo 'menu-keyboard-focus'
    $campaign = (Require-NativeElement $script:window (T 'CAMPAIGN') -Interactive).Current.BoundingRectangle
    [GrideliumNative]::SetCursorPos([int]($campaign.Left + $campaign.Width / 2),
        [int]($campaign.Top + $campaign.Height / 2)) | Out-Null
    Photo 'menu-hover'
    [GrideliumNative]::Mouse(2, 0)
    try {
        Photo 'menu-pressed'
        $client = Get-NativeClient $script:window
        [GrideliumNative]::SetCursorPos($client.X + $client.Width - 22, $client.Y + $client.Height - 20) | Out-Null
        Start-Sleep -Milliseconds 60
    } finally {
        [GrideliumNative]::Mouse(4, 0)
    }

    Click-Name 'Irwyn'
    Require-NativeElement $script:window (T 'PROFILE_CHOOSE') -Interactive | Out-Null
    Photo 'profiles'
    Press-NativeKey $script:window 27
    Click-Key 'CAMPAIGN'
    Click-Key 'CAMPAIGN_SKIP'
    $locked = Require-NativeElement $script:window (T 'CHAPTER_BLUEPRINT') -Interactive
    Assert (-not $locked.Current.IsEnabled) 'A locked chapter became enabled.'
    Photo 'campaign-disabled'
    Click-Key 'CHAPTER_CLASSIC'
    Require-NativeElement $script:window (Mission-Name 1) -Interactive | Out-Null
    Photo 'campaign-missions'
    Click-Key 'MENU'
    Click-Key 'RANKINGS'
    Photo 'rankings'
    Click-Key 'BACK'
    Click-Key 'STATISTICS'
    Require-NativeElement $script:window (T 'STATS_EMPTY') | Out-Null
    Photo 'statistics'
    Click-Key 'MENU'
    Click-Key 'PLAY'
    Photo 'free-play'
    Press-NativeKey $script:window 27

    Click-Key 'SETTINGS'
    Photo 'settings-display'
    Click-Key 'ABOUT'
    Require-NativeElement $script:window (T 'LICENSE') | Out-Null
    Photo 'settings-about'
    Click-Key 'TAB_DATA'
    Require-NativeElement $script:window (T 'OPEN_DATA') -Interactive | Out-Null
    Click-Key 'TAB_SOUND'
    Photo 'settings-sound-on'
    Click-Key 'SOUND'
    Photo 'settings-sound-off'
    Choose 'LANGUAGE' (T 'LANG_EN')
    Choose 'WINDOW_MODE' (T 'FULLSCREEN')
    Click-Key 'SAVE_SETTINGS'
    $script:language = 'en'
    Require-NativeElement $script:window (T 'KEEP_DISPLAY') | Out-Null
    Photo 'display-confirmation'
    Click-Key 'CONFIRM'
    Click-Key 'MENU'
    Photo 'menu-fullscreen-en'
    Click-Key 'SETTINGS'
    Choose 'WINDOW_MODE' (T 'WINDOWED')
    Click-Key 'SAVE_SETTINGS'
    Click-Key 'CONFIRM'
    Click-Key 'MENU'
    Assert ((Read-Player $owner).Preferences -match '^0 0 ') 'Language and sound preferences did not persist.'

    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
    Click-Key 'BACK'
    Require-NativeElement $script:window (T 'WORK_QUICK') -Interactive | Out-Null
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
    Photo 'workshop-fit'
    Click-Key 'BK_ZOOM_IN'
    Click-Key 'BK_ZOOM_IN'
    $client = Get-NativeClient $script:window
    $x = [int]($client.X + $client.Width * 0.73)
    $y = [int]($client.Y + $client.Height * 0.50)
    Photo 'workshop-before-pan'
    Drag-NativeAt $script:window $x $y ($x - 55) ($y + 105)
    Photo 'workshop-zoom-pan'
    Assert-CanvasMoved 'workshop-before-pan' 'workshop-zoom-pan' 0.58 0.85
    Click-Key 'BK_FIT'
    Click-Key 'MENU'
    Require-NativeElement $script:window (T 'PLAY') -Interactive | Out-Null
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
    Click-Key 'WORK_OPEN_EDITOR'
    Click-Key 'MENU'
    Require-NativeElement $script:window (T 'WORK_UNSAVED') | Out-Null
    Photo 'unsaved-confirmation'
    Press-NativeKey $script:window 27
    Require-NativeElement $script:window (T 'BK_PREVIEW') -Interactive | Out-Null
    $before = Save-WorkshopBook $owner
    Click-Key 'BK_ZOOM_IN'
    $canvas = Book-Canvas
    $x = [int]($canvas.X + 105 * $canvas.Scale)
    $y = [int]($canvas.Y + 145 * $canvas.Scale)
    [GrideliumNative]::SetCursorPos($x, $y) | Out-Null
    Photo 'editor-before-space-pan'
    [GrideliumNative]::Key(32, $false)
    try {
        Start-Sleep -Milliseconds 80
        Drag-NativeAt $script:window $x $y ($x + 60) ($y + 35)
    } finally {
        [GrideliumNative]::Key(32, $true)
    }
    Photo 'editor-space-pan'
    Assert-CanvasMoved 'editor-before-space-pan' 'editor-space-pan' 0.34 0.66
    Click-Key 'BK_FIT'
    Assert ((Save-WorkshopBook $owner).Layout -ceq $before.Layout) 'Canvas movement changed the saved book layout.'
    Click-Key 'BK_PREVIEW'
    Press-NativeKey $script:window 27
    Require-NativeElement $script:window (T 'BK_PREVIEW') -Interactive | Out-Null
    Click-Key 'MENU'
    Require-NativeElement $script:window (T 'PLAY') -Interactive | Out-Null
    Write-Host 'PASS interface artwork, navigation, settings, display rollback controls, print zoom and editor pan'
}

function Assert-CanvasMoved([string] $Before, [string] $After, [double] $Left, [double] $Right) {
    $a = [Drawing.Bitmap]::new((Join-Path $artifact "$Before.png"))
    $b = [Drawing.Bitmap]::new((Join-Path $artifact "$After.png"))
    try {
        $changed = 0
        for ($y = [int]($a.Height * 0.30); $y -lt $a.Height * 0.72; $y += 7) {
            for ($x = [int]($a.Width * $Left); $x -lt $a.Width * $Right; $x += 7) {
                if ([Math]::Abs($a.GetPixel($x, $y).R - $b.GetPixel($x, $y).R) -ge 50) { $changed++ }
            }
        }
        Assert ($changed -gt 35) "Dragging did not visibly move the canvas in $After."
    } finally {
        $a.Dispose()
        $b.Dispose()
    }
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
        if ($Scenario -eq 'Campaign') { Test-Campaign }
        if ($Scenario -eq 'Workshop') { Test-Workshop }
        if ($Scenario -eq 'WorkshopR5') { Test-WorkshopR5 }
        if ($Scenario -eq 'LargeBoards') { Test-LargeBoards }
        if ($Scenario -eq 'Interface') { Test-Interface }
    }
    Stop-Game
    $errors = Get-ChildItem -LiteralPath $artifact -Filter 'game-*.log' | Select-String -Pattern 'ERROR:'
    Assert (-not $errors) 'Godot reported errors; see native logs.'
    if ($Scenario -in @('Campaign','Workshop')) {
        $saveAlerts = @($strings['SAVE_ERROR'].ru, $strings['SAVE_ERROR'].en)
        $saveErrors = Get-ChildItem -LiteralPath $artifact -Filter 'game-*.log' | Select-String -SimpleMatch -Pattern $saveAlerts
        Assert (-not $saveErrors) 'The application reported a save error; see native logs.'
    }
    Write-Host "Artifacts: $artifact"
} catch {
    Write-Host "Failure artifacts: $artifact"
    Write-Host $_.ScriptStackTrace
    if ($Scenario -in @('Campaign','Workshop','WorkshopR5','LargeBoards','Interface') -and $script:process -and -not $script:process.HasExited) {
        $dialog = [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '')
        if ($dialog -ne [IntPtr]::Zero) {
            try {
                Focus-NativeWindow $dialog
                Save-NativeImage $dialog (Join-Path $artifact 'failure-dialog.png')
                Press-NativeKey $dialog 27
            } catch { Write-Warning $_.Exception.Message }
        }
        try { Photo 'failure' } catch { Write-Warning $_.Exception.Message }
    }
    throw
} finally {
    if ($script:process -and -not $script:process.HasExited) {
        try { Stop-Game } catch { Write-Warning $_.Exception.Message }
    }
}
