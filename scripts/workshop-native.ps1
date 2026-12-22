# Сквозная проверка мастерской использует только каталоги текущего нативного прогона.

function Read-WorkshopBook([string] $Path) {
    $lines = Read-TestDataLines $Path
    Assert ($lines[0] -match '^GRIDELIUM BOOK 1 [0-9]+$' -and $lines[1] -in @('1', '2')) 'Unexpected saved book format.'
    $schema = [int]$lines[1]
    $properties = -split $lines[5]
    $position = 6
    $layout = @($properties[0..1] -join ' ')
    $pages = @(for ($page = 0; $page -lt [int]$properties[4]; $page++) {
        $heading = -split $lines[$position++]
        $layout += ($heading -join ' ')
        $objects = @(for ($entry = 0; $entry -lt [int]$heading[3]; $entry++) {
            $body = $lines[$position++]
            $fields = $body -split ' '
            $kind = [int]$fields[6]
            $format = 9
            if ($schema -eq 2 -and $kind -eq 0) {
                $format = [int]$fields[7]
                $fields = $fields[0..6] + $fields[8..($fields.Count - 1)]
            }
            if ($kind -eq 1) {
                while ($body -notmatch '"(?:[^"\\]|\\.)*"$') {
                    Assert ($position -lt $lines.Count) 'Unterminated text in saved book.'
                    $body += [string][char]10 + $lines[$position++]
                }
            }
            if ($kind -eq 0) {
                $layout += ($fields[0..7] + $fields[12..($fields.Count - 1)] -join ' ')
            } else {
                $layout += $body
            }
            [pscustomobject]@{
                Id = $fields[0]; X = [double]$fields[1]; Y = [double]$fields[2]; Width = [double]$fields[3]
                Height = [double]$fields[4]; Angle = [double]$fields[5]; Kind = $kind; Body = $body; Fields = $fields; Format = $format
            }
        })
        [pscustomobject]@{ Id = $heading[0]; Background = [int]$heading[1]; Objects = $objects }
    })
    $puzzles = @($pages.Objects | Where-Object Kind -eq 0)
    [pscustomobject]@{
        Id = $lines[3]; Name = $lines[4]; Revision = [long]$lines[2]; Pages = $pages
        Layout = ($layout -join [char]10); Puzzles = $puzzles; Images = [int]$lines[$position]
    }
}

function Get-WorkshopFiles([string] $Owner) {
    $directory = Join-Path $data "profiles/$Owner/books"
    if (Test-Path -LiteralPath $directory) {
        Get-ChildItem -LiteralPath $directory -File -Filter '*.gsv'
    }
}

function Save-WorkshopBook([string] $Owner, [switch] $Keyboard) {
    $before = @(Get-WorkshopFiles $Owner)
    Assert ($before.Count -le 1) 'The isolated editor unexpectedly handles multiple books.'
    $revision = if ($before) { (Read-WorkshopBook $before[0].FullName).Revision } else { 0 }
    if ($Keyboard) { Press-NativeKey $script:window 83 17 } else { Click-Key 'BK_SAVE' }
    Wait-Until {
        $files = @(Get-WorkshopFiles $Owner)
        $files.Count -eq 1 -and (Read-WorkshopBook $files[0].FullName).Revision -gt $revision
    } 'The native Save action did not commit a new workbook revision.' 10000
    Read-WorkshopBook (@(Get-WorkshopFiles $Owner)[0].FullName)
}

function Book-Canvas {
    # Координаты соответствуют раскладке компактных панелей редактора при режиме «Вписать».
    $window = Get-NativeClient $script:window
    $left = [Math]::Max(122, [Math]::Min(184, $window.Width * 0.13))
    $right = [Math]::Max(234, [Math]::Min(315, $window.Width * 0.29))
    $width = [Math]::Max(100, $window.Width - $left - $right - 56)
    $height = [Math]::Max(180, $window.Height - 102)
    $scale = [Math]::Min(($width - 38) / 210, ($height - 38) / 297)
    @{
        X = $window.X + $left + 28 + ($width - $scale * 210) / 2
        Y = $window.Y + 68 + ($height - $scale * 297) / 2
        Scale = $scale
    }
}

function Book-InspectorControl([string] $Key) {
    $window = Get-NativeClient $script:window
    $right = [Math]::Max(234, [Math]::Min(315, $window.Width * 0.29))
    $inspectorLeft = $window.X + $window.Width - 14 - $right
    $inspectorRight = $window.X + $window.Width - 14
    $label = T $Key
    for ($attempt = 0; $attempt -lt 14; $attempt++) {
        $element = Find-NativeElement $script:window $label 150 -Interactive
        if ($element) {
            $rect = $element.Current.BoundingRectangle
            if ($rect.Left -ge $inspectorLeft - 1 -and $rect.Right -le $inspectorRight + 1 -and
                $rect.Top -ge $window.Y + 68 -and $rect.Bottom -le $window.Y + $window.Height - 34) {
                return $element
            }
        }
        $wheel = if ($attempt -eq 0) { 18 } else { -3 }
        $x = [int]($window.X + $window.Width - 14 - $right / 2)
        $y = [int]($window.Y + $window.Height - 72)
        Scroll-NativeAt $script:window $x $y $wheel
        Start-Sleep -Milliseconds 95
    }
    throw "Editor inspector did not expose $label."
}

function Click-BookInspector([string] $Key) {
    Click-NativeElement $script:window (Book-InspectorControl $Key)
    Start-Sleep -Milliseconds 100
}

function Set-BookNumber([string] $Key, [string] $Value) {
    Click-BookInspector $Key
    Press-NativeKey $script:window 36
    Press-NativeKey $script:window 35 16
    [GrideliumNative]::TypeText($Value)
    Press-NativeKey $script:window 13
    Start-Sleep -Milliseconds 85
}

function Write-WorkshopImage([string] $Path) {
    $image = [Drawing.Bitmap]::new(64, 40, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $surface = [Drawing.Graphics]::FromImage($image)
    $accent = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(148, 22, 95, 217))
    try {
        $surface.Clear([Drawing.Color]::Transparent)
        $surface.FillRectangle([Drawing.Brushes]::DarkRed, 0, 0, 38, 40)
        $surface.FillEllipse($accent, 21, 3, 41, 34)
        $surface.FillRectangle([Drawing.Brushes]::White, 9, 9, 8, 20)
        $image.Save($Path, [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $accent.Dispose()
        $surface.Dispose()
        $image.Dispose()
    }
}

function Wait-WorkshopDialog([string] $Key) {
    $caption = T $Key
    Wait-Until {
        [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, $caption) -ne [IntPtr]::Zero
    } "Windows did not open the dialog $caption."
    [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, $caption)
}

function Save-WorkshopPdf([string] $FileName) {
    $file = Join-Path $artifact $FileName
    Click-Key 'EXPORT'
    Set-NativeDialogPath (Wait-WorkshopDialog 'EXPORT') $file
    Wait-Until { (Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).Length -gt 256 } (
        "Could not export $FileName to the isolated artifact directory.") 15000
    Focus-NativeWindow $script:window
}

function Clear-BookSelection {
    $fit = Book-Canvas
    Click-NativePoint $script:window ([int]($fit.X + 202 * $fit.Scale)) ([int]($fit.Y + 279 * $fit.Scale))
}

function Pick-WorkshopPage([int] $Page) {
    Click-Name ((T 'BK_PAGE_N').Replace('{n}', "$Page"))
}

function Get-QuickFormControl([string] $Key) {
    $footer = Require-NativeElement $script:window (T 'WORK_OPEN_EDITOR') -Interactive
    $bounds = $footer.Current.BoundingRectangle
    $label = T $Key
    $top = (Get-NativeClient $script:window).Y + 112
    $scrollX = [int]($bounds.Left + 50)
    $scrollY = [int]($bounds.Top - 55)
    Scroll-NativeAt $script:window $scrollX $scrollY 15
    Start-Sleep -Milliseconds 150
    for ($attempt = 0; $attempt -lt 10; $attempt++) {
        $control = Find-NativeElement $script:window $label 200 -Interactive
        $direction = -2
        if ($control) {
            $rect = $control.Current.BoundingRectangle
            if ($rect.Top -ge $top -and $rect.Bottom -le $bounds.Top - 10) { return $control }
            if ($rect.Top -lt $top) { $direction = 2 }
        }
        Scroll-NativeAt $script:window $scrollX $scrollY $direction
        Start-Sleep -Milliseconds 100
    }
    throw "The control $label is outside the visible quick print form."
}

function Set-QuickPuzzleCode([string] $Value) {
    $null = Get-QuickFormControl 'PUZZLE_CODE'
    Field-Text 'PUZZLE_CODE' $Value
}

function Go-PreviewPage([int] $Page) {
    Field-Text 'PAGE' "$Page"
    Press-NativeKey $script:window 13
    $client = Get-NativeClient $script:window
    # Подсказка поля номера может закрыть край листа на снимке.
    [GrideliumNative]::SetCursorPos(($client.X + 4), ($client.Y + 4)) | Out-Null
    Start-Sleep -Milliseconds 100
}

function Choose-QuickOption([string] $Key, [string] $Value) {
    Click-NativeElement $script:window (Get-QuickFormControl $Key)
    Click-Name $Value
}

function Choose-QuickPrintPage([string] $Value) {
    Go-PreviewPage $(if ($Value -eq (T 'ANSWER_PAGE')) { 2 } else { 1 })
}

function Wait-QuickOutput {
    Wait-Until {
        $ready = Find-NativeElement $script:window (T 'EXPORT') 150 -Interactive
        $ready -and $ready.Current.IsEnabled
    } 'The quick document did not become ready.' 30000
}

function Test-WorkshopR5 {
    $owner = Create-First 'R5 Workshop'
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Wait-QuickOutput
    Field-Text 'WORK_PAGE_COUNT' '2'
    Choose-QuickOption 'WORK_PUZZLES_COUNT' '6'
    Wait-QuickOutput
    Choose-QuickOption 'WORK_SIDES' (T 'WORK_LONG_EDGE')
    Click-Key 'WORK_NEXT_PAGE'
    Photo 'r5-duplex-preview'
    Go-PreviewPage 1
    Save-WorkshopPdf 'r5-quick-9.pdf'
    $bytes = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $artifact 'r5-quick-9.pdf')))
    Assert ($bytes -match '/Count 2\b') 'Automatic quick refresh did not export two puzzle pages.'
    Choose-QuickOption 'WORK_PUZZLES_COUNT' '2'
    foreach ($size in @(12, 16)) {
        Choose-QuickOption 'PUZZLE_FORMAT' "$size × $size"
        Wait-QuickOutput
        Photo "r5-quick-$size"
        Save-WorkshopPdf "r5-quick-$size.pdf"
        $bytes = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $artifact "r5-quick-$size.pdf")))
        Assert ($bytes -match '/Count 2\b') "The $size document has the wrong page count."
    }
    Click-Key 'WORK_OPEN_EDITOR'
    $document = Save-WorkshopBook $owner
    Assert ($document.Pages.Count -eq 2 -and $document.Puzzles.Count -eq 4 -and
        @($document.Puzzles | Where-Object Format -ne 16).Count -eq 0) 'The actual editor document differs from the 16×16 quick layout.'
    Click-Key 'BK_ADD_DECOR'
    Click-BookInspector 'BK_DECOR_KIND'
    Photo 'r5-decoration-catalog'
    Click-Key 'BK_DECOR_PLANET'
    $document = Save-WorkshopBook $owner
    $decoration = @($document.Pages.Objects | Where-Object Kind -eq 3)
    Assert ($decoration.Count -eq 1 -and $decoration[0].Fields[7] -eq '3') 'Selected planet missing from the saved workbook.'
    Copy-Item -LiteralPath (@(Get-WorkshopFiles $owner)[0].FullName) -Destination (Join-Path $artifact 'r5-decorated-book.gsv')
    Click-Key 'BK_PREVIEW'
    Save-WorkshopPdf 'r5-decorated-tasks.pdf'
    Click-Key 'INCLUDE_ANSWER'
    Go-PreviewPage 3
    Photo 'r5-16-answers'
    Save-WorkshopPdf 'r5-decorated-with-answers.pdf'
    Click-Key 'BACK'
    $null = Save-WorkshopBook $owner
    Write-Host 'PASS automatic two-page layout, duplex preview, 12x12 and 16x16 PDFs, book and decorative catalog'
}

function Test-Workshop {
    $owner = Create-First 'Workshop Alice'
    New-Game
    Wait-Until { (Read-Player $owner).Active } 'Free play fixture did not become active.'
    Pause-Game
    Click-Key 'MENU'
    Click-Key 'CAMPAIGN'
    Click-Key 'CAMPAIGN_SKIP'
    Click-Key 'CHAPTER_CLASSIC'
    Open-Mission 1
    $firstMission = Start-Mission $owner (Mission-Id 1) 'EASY'
    $null = Win-Mission $owner $firstMission 760
    Return-ToMissionMap
    Click-Key 'BACK'
    Click-Key 'MENU'
    $freeBefore = Read-Player $owner
    $campaignPath = Join-Path $data "profiles/$owner/campaign.gsv"
    $campaignBefore = (Get-FileHash -LiteralPath $campaignPath).Hash

    Click-Key 'WORKSHOP'
    Click-Key 'WORK_QUICK'
    Field-Text 'WORK_PAGE_COUNT' '2'
    Choose-QuickOption 'WORK_PUZZLES_COUNT' '4'
    Choose-QuickOption 'DIFFICULTY' (T 'WORK_MIXED')
    Click-NativeElement $script:window (Get-QuickFormControl 'ADVANCED')
    Set-QuickPuzzleCode '91823'
    Wait-QuickOutput
    Require-NativeElement $script:window (T 'WORK_OPEN_EDITOR') -Interactive | Out-Null
    Photo '01-quick-multipage'
    Click-Key 'WORK_OPEN_EDITOR'
    $snapshot = Save-WorkshopBook $owner
    Assert ($snapshot.Pages.Count -eq 2 -and $snapshot.Puzzles.Count -eq 8 -and
        $snapshot.Puzzles[0].Fields[8] -eq '91823') 'Quick transfer did not preserve the generated puzzle batch.'

    $fit = Book-Canvas
    $start = $snapshot.Puzzles[0]
    $midX = [int]($fit.X + ($start.X + $start.Width / 2) * $fit.Scale)
    $midY = [int]($fit.Y + ($start.Y + $start.Height / 2) * $fit.Scale)
    Drag-NativeAt $script:window $midX $midY ($midX + 23) ($midY + 17)
    $moved = (Save-WorkshopBook $owner).Puzzles[0]
    Assert ($moved.Id -eq $start.Id -and $moved.X -gt $start.X + 5 -and $moved.Y -gt $start.Y + 5) (
        'Moving the object by mouse did not change its physical position.')
    $cornerX = [int]($fit.X + ($moved.X + $moved.Width) * $fit.Scale)
    $cornerY = [int]($fit.Y + ($moved.Y + $moved.Height) * $fit.Scale)
    Drag-NativeAt $script:window $cornerX $cornerY ($cornerX + 15) ($cornerY + 15)
    $resized = (Save-WorkshopBook $owner).Puzzles[0]
    Assert ($resized.Width -gt $moved.Width + 3 -and $resized.Width -eq $resized.Height) (
        'Dragging the resize handle did not preserve square cells.')
    $rotationX = [int]($fit.X + ($resized.X + $resized.Width / 2) * $fit.Scale)
    $rotationY = [int]($fit.Y + $resized.Y * $fit.Scale - 22)
    Drag-NativeAt $script:window $rotationX $rotationY ($rotationX + 24) ($rotationY + 12)
    Assert ([Math]::Abs((Save-WorkshopBook $owner).Puzzles[0].Angle) -gt 4) 'Rotation handle did not move the object.'
    Set-BookNumber 'BK_ANGLE' '12.5'
    Set-BookNumber 'BK_WIDTH' '98'
    $positioned = Save-WorkshopBook $owner
    Assert ($positioned.Puzzles[0].Angle -eq 12.5 -and $positioned.Puzzles[0].Width -eq 98) (
        'Editor numeric geometry fields did not commit the requested physical values.')

    Click-Key 'BK_ADD_SUDOKU'
    Wait-Until {
        $save = Find-NativeElement $script:window (T 'BK_SAVE') 200 -Interactive
        $save -and $save.Current.IsEnabled
    } 'The additional puzzle did not generate.' 15000
    Set-BookNumber 'BK_X' '68'
    Set-BookNumber 'BK_Y' '58'
    Set-BookNumber 'BK_WIDTH' '68'
    $overlap = Save-WorkshopBook $owner
    Assert ($overlap.Puzzles.Count -eq 9 -and $overlap.Pages[0].Objects[-1].X -eq 68) 'The additional puzzle is missing.'
    $overlappingId = $overlap.Pages[0].Objects[-1].Id
    Click-BookInspector 'BK_SEND_BACK'
    Assert ((Save-WorkshopBook $owner).Pages[0].Objects[0].Id -eq $overlappingId) 'Layer order did not change.'

    Click-Key 'BK_ADD_TEXT'
    Click-BookInspector 'BK_TEXT_VALUE'
    Press-NativeKey $script:window 65 17
    $title = (T 'WORK_EDITOR') + ' A4'
    [GrideliumNative]::TypeText($title)
    Press-NativeKey $script:window 13
    [GrideliumNative]::TypeText('Spring edition')
    Click-BookInspector 'BK_APPLY_TEXT'
    Set-BookNumber 'BK_X' '17'
    Set-BookNumber 'BK_Y' '8'
    Click-Key 'BK_ADD_DECOR'
    Set-BookNumber 'BK_X' '153'
    Set-BookNumber 'BK_Y' '231'
    $source = Join-Path $artifact 'r4-import-source.png'
    Write-WorkshopImage $source
    Photo '02-editor-before-import'
    Click-Key 'BK_ADD_IMAGE'
    Set-NativeDialogPath (Wait-WorkshopDialog 'WORK_IMAGE_DIALOG') $source
    Wait-Until { [GrideliumNative]::OwnedDialog($script:window, [uint32]$script:process.Id, '') -eq [IntPtr]::Zero } (
        'The native image picker did not finish.')
    Focus-NativeWindow $script:window
    Set-BookNumber 'BK_X' '138'
    Set-BookNumber 'BK_Y' '241'
    Set-BookNumber 'BK_WIDTH' '52'
    Set-BookNumber 'BK_OPACITY' '82'
    $imageState = Save-WorkshopBook $owner
    Assert ($imageState.Images -eq 1 -and @($imageState.Pages[0].Objects | Where-Object Kind -eq 2).Count -eq 1) (
        'The imported bitmap was not embedded in the document.')
    Remove-Item -LiteralPath $source
    Clear-BookSelection
    Click-BookInspector 'BK_BACKGROUND'
    Click-Name (T 'BK_BG_DOTS')
    Assert ((Save-WorkshopBook $owner).Pages[0].Background -eq 1) 'Page background did not change.'

    Click-Key 'BK_ADD_PAGE'
    Assert ((Save-WorkshopBook $owner).Pages.Count -eq 3) 'A new page was not added.'
    Pick-WorkshopPage 1
    Click-Key 'BK_DUP_PAGE'
    $copy = Save-WorkshopBook $owner
    Assert ($copy.Pages.Count -eq 4 -and $copy.Puzzles.Count -eq 14) 'Duplicating a populated page lost its objects.'
    [string[]]$allIds = @($copy.Pages.Id) + @($copy.Pages.Objects.Id)
    Assert (@($allIds | Sort-Object -Unique).Count -eq $allIds.Count) 'The page duplicate reused object identifiers.'
    Clear-BookSelection
    Press-NativeKey $script:window 90 17
    Assert ((Save-WorkshopBook $owner).Pages.Count -eq 3) 'Undo did not remove the duplicate page.'
    Clear-BookSelection
    Press-NativeKey $script:window 89 17
    $redo = Save-WorkshopBook $owner -Keyboard
    Assert ($redo.Layout -ceq $copy.Layout) 'Redo did not restore object IDs, layout and layers.'

    Pick-WorkshopPage 1
    Click-Key 'BK_ZOOM_IN'
    $nearCenterX = [int]($fit.X + 104 * $fit.Scale)
    $nearCenterY = [int]($fit.Y + 140 * $fit.Scale)
    Drag-NativeAt $script:window $nearCenterX $nearCenterY ($nearCenterX + 11) ($nearCenterY + 16) -Pan
    Photo '03-editor-zoom-and-pan'
    Click-Key 'BK_FIT'
    Resize-Game 964 541
    Photo '04-editor-compact'
    Require-NativeElement $script:window (T 'BK_PREVIEW') -Interactive | Out-Null
    Resize-Game 1440 900
    Photo '05-editor-large'
    Resize-Game 1280 720
    Assert ((Save-WorkshopBook $owner).Layout -ceq $redo.Layout) 'Zoom, pan or client resize changed physical document geometry.'

    Stop-Game
    Start-Game
    Assert ((Active-Profile) -eq $owner) 'Restart selected a different profile.'
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_LIBRARY'
    Click-Key 'WORK_BK_RENAME'
    $bookName = $title + ' 2027'
    Field-Text 'WORK_BOOK_NAME' $bookName
    Click-Key 'WORK_SAVE_NAME'
    Click-Key 'WORK_BK_OPEN'
    $reopened = Save-WorkshopBook $owner
    Assert ($reopened.Name -ceq ('"' + $bookName + '"') -and $reopened.Layout -ceq $redo.Layout -and $reopened.Images -eq 1) (
        'Opening the renamed book after restart did not restore layout, name and embedded image.')
    Assert ((@($reopened.Pages.Objects | Where-Object Kind -eq 1).Body -join '') -match [regex]::Escape($title)) (
        'The saved Cyrillic text did not survive restart.')
    Photo '06-editor-reopened'
    Clear-BookSelection
    Click-BookInspector 'BK_REGEN_BOOK'
    Wait-Until {
        $save = Find-NativeElement $script:window (T 'BK_SAVE') 250 -Interactive
        $save -and $save.Current.IsEnabled
    } 'The editor did not finish regenerating the book.' 15000
    $refreshed = Save-WorkshopBook $owner
    Assert ($refreshed.Layout -ceq $reopened.Layout -and $refreshed.Puzzles.Count -eq 14 -and $refreshed.Images -eq 1) (
        'Regeneration did not preserve page and object properties.')
    $oldPuzzles = @($reopened.Puzzles | ForEach-Object { $_.Fields[10] })
    $newPuzzles = @($refreshed.Puzzles | ForEach-Object { $_.Fields[10] })
    Assert (@($newPuzzles | Sort-Object -Unique).Count -eq $newPuzzles.Count -and
        @($newPuzzles | Where-Object { $_ -cin $oldPuzzles }).Count -eq 0) 'Regeneration repeated old or current givens.'
    $fixture = @(Get-WorkshopFiles $owner)[0].FullName
    Copy-Item -LiteralPath $fixture -Destination (Join-Path $artifact 'r4-regenerated-book.gsv')

    Click-Key 'BK_PREVIEW'
    foreach ($page in 1..4) {
        Go-PreviewPage $page
        Photo "r4-preview-page-$page"
    }
    Save-WorkshopPdf 'r4-no-answers.pdf'
    Click-Key 'INCLUDE_ANSWER'
    foreach ($page in 1..2) {
        Go-PreviewPage (4 + $page)
        Photo "r4-preview-answer-$page"
    }
    Save-WorkshopPdf 'r4-with-answers.pdf'
    Click-Key 'BACK'
    $null = Save-WorkshopBook $owner
    Click-Key 'BACK'
    Click-Key 'BACK'
    Click-Key 'MENU'

    Click-Key 'STATISTICS'
    Require-NativeElement $script:window (T 'STATS_EMPTY') | Out-Null
    Click-Key 'MENU'
    Click-Key 'RANKINGS'
    Require-NativeElement $script:window ((T 'MISSION_POINTS').Replace('{points}', '760')) | Out-Null
    Click-Key 'MENU'
    $freeAfter = Read-Player $owner
    Assert ($freeBefore.Attempt -eq $freeAfter.Attempt -and $freeBefore.Givens -eq $freeAfter.Givens -and
        $freeBefore.History -eq $freeAfter.History -and $freeBefore.Results -eq $freeAfter.Results -and
        ($freeBefore.Cells -join ' ') -eq ($freeAfter.Cells -join ' ') -and
        (Get-FileHash -LiteralPath $campaignPath).Hash -eq $campaignBefore) 'Workshop changed unrelated free or campaign data.'

    Click-Name (Profile-Button 'Workshop Alice')
    Click-Key 'PROFILE_CREATE'
    Field-Text 'PROFILE_NAME' 'Workshop Boris'
    Click-Key 'PROFILE_CREATE'
    Require-NativeElement $script:window (Profile-Button 'Workshop Boris') | Out-Null
    $other = Active-Profile
    Click-Key 'WORKSHOP'
    Click-Key 'WORK_LIBRARY'
    Require-NativeElement $script:window (T 'WORK_NO_BOOKS') | Out-Null
    Assert ($other -ne $owner -and @(Get-WorkshopFiles $other).Count -eq 0) 'Another profile can see saved books.'
    Photo '07-other-profile-library'
    Write-Host 'PASS native quick-to-editor, manipulation, layers, Unicode, imported image, books and regeneration'
    Write-Host 'PASS native export with and without answers, isolated library and preserved free/campaign data'
}
