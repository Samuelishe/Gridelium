# Помощники для нативных проверок. Действия выполняются только в окне тестового процесса.
Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes
if (-not ('GrideliumNative' -as [type])) {
    $nativeReferences = @('System.dll', 'System.Drawing.dll', 'System.Windows.Forms.dll')
    if ($PSVersionTable.PSEdition -eq 'Core') {
        $nativeReferences += @('System.Windows.Forms.Primitives.dll', 'System.Drawing.Primitives.dll',
            'System.Threading.dll', 'System.Threading.Thread.dll', 'System.ComponentModel.Primitives.dll',
            'System.ComponentModel.TypeConverter.dll')
        $desktopCore = Join-Path $PSHOME 'System.Private.Windows.Core.dll'
        if (Test-Path -LiteralPath $desktopCore) { $nativeReferences += $desktopCore }
    }
    Add-Type -ReferencedAssemblies $nativeReferences -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

public static class GrideliumNative {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct Point { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)]
    private struct KeyboardInput {
        public ushort Vk, Scan;
        public uint Flags, Time;
        public UIntPtr Extra;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct MouseInput {
        public int X, Y;
        public uint Data, Flags, Time;
        public UIntPtr Extra;
    }
    [StructLayout(LayoutKind.Explicit)]
    private struct InputValue {
        [FieldOffset(0)] public KeyboardInput Keyboard;
        [FieldOffset(0)] public MouseInput Mouse;
    }
    [StructLayout(LayoutKind.Sequential)] private struct Input { public uint Type; public InputValue Value; }

    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr window, uint command);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr window, uint flags);
    private delegate bool WindowVisitor(IntPtr window, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(WindowVisitor visitor, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetWindowText(
        IntPtr window, System.Text.StringBuilder name, int capacity);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll")] private static extern bool AttachThreadInput(uint source, uint target, bool attach);
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window, out Rect rectangle);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect rectangle);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr window, ref Point point);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr window, int command);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(
        IntPtr window, IntPtr place, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, UIntPtr key, IntPtr data);
    [DllImport("user32.dll")] private static extern uint MapVirtualKey(uint key, uint mode);
    [DllImport("user32.dll")] private static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] private static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
    [DllImport("user32.dll", SetLastError=true)] private static extern uint SendInput(uint count, Input[] input, int size);

    public static void Focus(IntPtr window) {
        uint unused;
        uint activeThread = GetWindowThreadProcessId(GetForegroundWindow(), out unused);
        uint currentThread = GetCurrentThreadId();
        bool attached = activeThread != 0 && currentThread != activeThread &&
            AttachThreadInput(currentThread, activeThread, true);
        try {
            SetForegroundWindow(window);
        } finally {
            if (attached) AttachThreadInput(currentThread, activeThread, false);
        }
    }

    public static void Mouse(uint flags, uint data) {
        mouse_event(flags, 0, 0, data, UIntPtr.Zero);
    }

    public static void Key(byte value, bool release) {
        uint extended = (value >= 0x21 && value <= 0x2e) ? 1u : 0u;
        keybd_event(value, (byte)MapVirtualKey(value, 0), extended | (release ? 2u : 0u), UIntPtr.Zero);
    }

    public static void TypeText(string text) {
        foreach (char unit in text) {
            var input = new Input[2];
            input[0].Type = input[1].Type = 1;
            input[0].Value.Keyboard.Scan = input[1].Value.Keyboard.Scan = unit;
            input[0].Value.Keyboard.Flags = 4;
            input[1].Value.Keyboard.Flags = 6;
            if (SendInput(2, input, Marshal.SizeOf(typeof(Input))) != 2) {
                throw new InvalidOperationException("Windows refused keyboard input.");
            }
        }
    }

    public static IntPtr OpenFocusProbe() {
        var ready = new ManualResetEvent(false);
        IntPtr handle = IntPtr.Zero;
        var thread = new Thread(() => {
            using (var form = new Form()) {
                form.Text = "Gridelium test focus target";
                form.StartPosition = FormStartPosition.Manual;
                form.Location = new System.Drawing.Point(68, 90);
                form.Size = new System.Drawing.Size(285, 155);
                form.Shown += (sender, eventArgs) => {
                    handle = form.Handle;
                    ready.Set();
                };
                Application.Run(form);
            }
        });
        thread.IsBackground = true;
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        if (ready.WaitOne(6000)) {
            ready.Dispose();
            return handle;
        }
        throw new InvalidOperationException("The native focus target did not open.");
    }

    public static IntPtr OwnedDialog(IntPtr main, uint ownerProcess, string title) {
        IntPtr result = IntPtr.Zero;
        EnumWindows((window, unused) => {
            if (window == main || !IsWindowVisible(window)) return true;
            uint process;
            GetWindowThreadProcessId(window, out process);
            if (process != ownerProcess && GetWindow(window, 4) != main) return true;
            var name = new System.Text.StringBuilder(260);
            GetWindowText(window, name, name.Capacity);
            if (title.Length != 0 && !name.ToString().Equals(title, StringComparison.OrdinalIgnoreCase)) return true;
            if (name.Length == 0) return true;
            result = window;
            return false;
        }, IntPtr.Zero);
        return result;
    }
}
'@
}

function Wait-NativeWindow([Diagnostics.Process] $Process) {
    $limit = [DateTime]::UtcNow.AddSeconds(15)
    do {
        $Process.Refresh()
        if ($Process.HasExited) { throw "Test process exited with $($Process.ExitCode)." }
        if ($Process.MainWindowHandle -ne [IntPtr]::Zero) { return $Process.MainWindowHandle }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $limit)
    throw 'Windows did not expose an interactive test window.'
}

function Focus-NativeWindow([IntPtr] $Window) {
    for ($i = 0; $i -lt 12; $i++) {
        [GrideliumNative]::Focus($Window)
        if ([GrideliumNative]::GetForegroundWindow() -eq $Window) { return }
        Start-Sleep -Milliseconds 75
    }
    # Если Windows ограничила программную активацию, можно щёлкнуть
    # по заголовку предъявленного тестового окна после проверки hit-test.
    $outer = [GrideliumNative+Rect]::new()
    $client = Get-NativeClient $Window
    if ([GrideliumNative]::GetWindowRect($Window, [ref]$outer) -and $client.Y - $outer.Top -ge 16) {
        $point = [GrideliumNative+Point]::new()
        $point.X = [int](($outer.Left + $outer.Right) / 2)
        $point.Y = [int](($outer.Top + $client.Y) / 2)
        $raised = [GrideliumNative]::SetWindowPos($Window, [IntPtr](-1), 0, 0, 0, 0, 0x13)
        if ($raised) {
            try {
                $hit = [GrideliumNative]::WindowFromPoint($point)
                if ($hit -eq $Window -or [GrideliumNative]::GetAncestor($hit, 2) -eq $Window) {
                    [GrideliumNative]::SetCursorPos($point.X, $point.Y) | Out-Null
                    [GrideliumNative]::Mouse(2, 0)
                    [GrideliumNative]::Mouse(4, 0)
                    Start-Sleep -Milliseconds 125
                }
            } finally {
                [GrideliumNative]::SetWindowPos($Window, [IntPtr](-2), 0, 0, 0, 0, 0x13) | Out-Null
            }
            if ([GrideliumNative]::GetForegroundWindow() -eq $Window) { return }
        }
    }
    throw 'Could not activate the test window.'
}

function Assert-NativeForeground([IntPtr] $Window) {
    $foreground = [GrideliumNative]::GetForegroundWindow()
    if ($foreground -ne $Window -and [GrideliumNative]::GetWindow($foreground, 4) -ne $Window) {
        throw 'A test window must be active before sending input.'
    }
}

function Get-NativeClient([IntPtr] $Window) {
    $rectangle = [GrideliumNative+Rect]::new()
    $origin = [GrideliumNative+Point]::new()
    if (-not [GrideliumNative]::GetClientRect($Window, [ref] $rectangle) -or
        -not [GrideliumNative]::ClientToScreen($Window, [ref] $origin)) { throw 'Could not locate test window.' }
    @{ X=$origin.X; Y=$origin.Y; Width=$rectangle.Right; Height=$rectangle.Bottom }
}

function Save-NativeImage([IntPtr] $Window, [string] $Path, [switch] $RequireContent) {
    Assert-NativeForeground $Window
    $bounds = Get-NativeClient $Window
    $bitmap = [Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($bounds.X, $bounds.Y, 0, 0, $bitmap.Size)
        $bitmap.Save($Path, [Drawing.Imaging.ImageFormat]::Png)
        if ($RequireContent) {
            $colors = [Collections.Generic.HashSet[int]]::new()
            for ($y = 1; $y -le 12; $y++) {
                for ($x = 1; $x -le 16; $x++) {
                    $pixel = $bitmap.GetPixel([int]($bounds.Width * $x / 17), [int]($bounds.Height * $y / 13))
                    [void]$colors.Add($pixel.ToArgb())
                }
            }
            $splashGray = [Drawing.Color]::FromArgb(36, 36, 36).ToArgb()
            $splash = $bitmap.GetPixel(8, 8).ToArgb() -eq $splashGray -and
                $bitmap.GetPixel($bounds.Width - 9, 8).ToArgb() -eq $splashGray -and
                $bitmap.GetPixel(8, $bounds.Height - 9).ToArgb() -eq $splashGray
            if ($colors.Count -lt 8 -or $splash) { throw "The client frame is blank or incomplete. See $Path." }
        }
    } finally {
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

function Click-NativePoint([IntPtr] $Window, [int] $X, [int] $Y) {
    if ([GrideliumNative]::GetForegroundWindow() -ne $Window) { Focus-NativeWindow $Window }
    Assert-NativeForeground $Window
    [GrideliumNative]::SetCursorPos($X, $Y) | Out-Null
    Start-Sleep -Milliseconds 30
    [GrideliumNative]::Mouse(2, 0)
    Start-Sleep -Milliseconds 18
    [GrideliumNative]::Mouse(4, 0)
    Start-Sleep -Milliseconds 25
}

function Click-NativeElement([IntPtr] $Window, [Windows.Automation.AutomationElement] $Element) {
    $rect = $Element.Current.BoundingRectangle
    if ($rect.Width -le 0 -or $rect.Height -le 0 -or $Element.Current.IsOffscreen) {
        throw "Element is outside the visible test surface: $($Element.Current.Name)."
    }
    Click-NativePoint $Window ([int]($rect.X + $rect.Width / 2)) ([int]($rect.Y + $rect.Height / 2))
}

function Scroll-NativeAt([IntPtr] $Window, [int] $X, [int] $Y, [int] $Detents) {
    Assert-NativeForeground $Window
    $client = Get-NativeClient $Window
    if ($X -lt $client.X -or $X -ge ($client.X + $client.Width) -or
        $Y -lt $client.Y -or $Y -ge ($client.Y + $client.Height)) {
        throw 'Mouse wheel target is outside the test window.'
    }
    [GrideliumNative]::SetCursorPos($X, $Y) | Out-Null
    $delta = [BitConverter]::ToUInt32([BitConverter]::GetBytes([int](120 * $Detents)), 0)
    [GrideliumNative]::Mouse(0x800, $delta)
}

function Drag-NativeAt([IntPtr] $Window, [int] $FromX, [int] $FromY, [int] $ToX, [int] $ToY,
    [switch] $Pan, [ValidateSet('none','press','release')] [string] $Ctrl = 'none',
    [scriptblock] $BeforeModifier, [scriptblock] $AfterModifier) {
    Assert-NativeForeground $Window
    $bounds = Get-NativeClient $Window
    foreach ($point in @(@($FromX, $FromY), @($ToX, $ToY))) {
        if ($point[0] -lt $bounds.X -or $point[0] -ge $bounds.X + $bounds.Width -or
            $point[1] -lt $bounds.Y -or $point[1] -ge $bounds.Y + $bounds.Height) {
            throw 'Native drag must stay within the isolated test window.'
        }
    }
    $down = if ($Pan) { 0x20 } else { 2 }
    $up = if ($Pan) { 0x40 } else { 4 }
    [GrideliumNative]::SetCursorPos($FromX, $FromY) | Out-Null
    Start-Sleep -Milliseconds 35
    if ($Ctrl -eq 'release') { [GrideliumNative]::Key(17, $false) }
    [GrideliumNative]::Mouse($down, 0)
    try {
        for ($step = 1; $step -le 7; $step++) {
            Start-Sleep -Milliseconds 30
            Assert-NativeForeground $Window
            [GrideliumNative]::SetCursorPos(
                [int]($FromX + ($ToX - $FromX) * $step / 7),
                [int]($FromY + ($ToY - $FromY) * $step / 7)) | Out-Null
        }
        Start-Sleep -Milliseconds 40
        if ($BeforeModifier) { & $BeforeModifier }
        if ($Ctrl -ne 'none') {
            [GrideliumNative]::Key(17, ($Ctrl -eq 'release'))
            Start-Sleep -Milliseconds 50
        }
        if ($AfterModifier) { & $AfterModifier }
    } finally {
        [GrideliumNative]::Mouse($up, 0)
        if ($Ctrl -ne 'none') {
            Start-Sleep -Milliseconds 40
            [GrideliumNative]::Key(17, $true)
        }
    }
}

function Set-NativeDialogPath([IntPtr] $Dialog, [string] $Path) {
    Focus-NativeWindow $Dialog
    Assert-NativeForeground $Dialog
    $root = [Windows.Automation.AutomationElement]::FromHandle($Dialog)
    $fileNameId = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::AutomationIdProperty, '1001')
    $editType = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::ControlTypeProperty, [Windows.Automation.ControlType]::Edit)
    $fileNameHost = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::AutomationIdProperty, 'FileNameControlHost')
    $classicLabel = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::AutomationIdProperty, '1090')
    $classicCombo = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::AutomationIdProperty, '1148')
    $fileNameRussian = [char[]](1048,1084,1103,32,1092,1072,1081,1083,1072) -join ''
    $dialogBounds = Get-NativeClient $Dialog
    $labelRegion = $dialogBounds.Y + 0.65 * $dialogBounds.Height
    $field = $null
    for ($attempt = 0; $attempt -lt 12 -and $null -eq $field; $attempt++) {
        $identified = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $fileNameId)
        if ($identified -and -not $identified.Current.IsOffscreen -and
            $identified.Current.BoundingRectangle.Top -ge $labelRegion -and
            $identified.Current.BoundingRectangle.Width -gt 60) {
            $field = $identified
        } else {
            $container = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $fileNameHost)
            if ($container) {
                $field = $container.FindFirst([Windows.Automation.TreeScope]::Descendants, $editType)
                if ($null -eq $field -and -not $container.Current.IsOffscreen -and
                    $container.Current.BoundingRectangle.Top -ge $labelRegion -and
                    $container.Current.BoundingRectangle.Width -gt 60) {
                    $field = $container
                }
            }
        }
        if ($null -eq $field) {
            $edits = @($root.FindAll([Windows.Automation.TreeScope]::Descendants, $editType) |
                Where-Object { $_.Current.IsEnabled -and -not $_.Current.IsOffscreen })
            $named = @($edits | Where-Object {
                $_.Current.Name -match "file\s*name|$fileNameRussian" -or $_.Current.AutomationId -match 'FileName'
            })
            if ($named.Count -eq 1) {
                $field = $named[0]
            } else {
                $possible = @($edits | Where-Object { $_.Current.AutomationId -notmatch 'Search|Address' })
                if ($possible.Count -eq 1) { $field = $possible[0] }
            }
        }
        if ($null -eq $field) { Start-Sleep -Milliseconds 75 }
    }
    if ($null -eq $field) {
        # OPENFILENAME также может публиковать подпись и комбобокс как Pane.
        $label = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $classicLabel)
        if ($label -and -not $label.Current.IsOffscreen) {
            $baseline = $label.Current.BoundingRectangle
            $field = $root.FindAll([Windows.Automation.TreeScope]::Descendants, $classicCombo) | Where-Object {
                $rect = $_.Current.BoundingRectangle
                -not $_.Current.IsOffscreen -and $rect.Left -ge $baseline.Right - 1 -and
                    $rect.Top -lt $baseline.Bottom -and $rect.Bottom -gt $baseline.Top -and $rect.Width -gt 60
            } | Sort-Object { $_.Current.BoundingRectangle.Width } -Descending | Select-Object -First 1
        }
    }
    if ($null -eq $field) {
        $controls = $root.FindAll([Windows.Automation.TreeScope]::Descendants, [Windows.Automation.Condition]::TrueCondition)
        $details = @($controls | Where-Object { -not $_.Current.IsOffscreen } |
            Select-Object -First 35 | ForEach-Object {
                "$($_.Current.ControlType.ProgrammaticName)[$($_.Current.AutomationId)] $($_.Current.Name)"
            }) -join ' | '
        throw "Could not identify the native dialog file name edit control. Visible controls: $details"
    }
    Click-NativeElement $Dialog $field
    Press-NativeKey $Dialog 65 17
    [GrideliumNative]::TypeText($Path)
    Press-NativeKey $Dialog 13
}

function Press-NativeKey([IntPtr] $Window, [byte] $Key, [byte] $Modifier=0) {
    if ([GrideliumNative]::GetForegroundWindow() -ne $Window) { Focus-NativeWindow $Window }
    Assert-NativeForeground $Window
    if ($Modifier) { [GrideliumNative]::Key($Modifier, $false) }
    try {
        [GrideliumNative]::Key($Key, $false)
        Start-Sleep -Milliseconds 18
        [GrideliumNative]::Key($Key, $true)
    } finally {
        if ($Modifier) { [GrideliumNative]::Key($Modifier, $true) }
    }
    Start-Sleep -Milliseconds 45
}

function Find-NativeElement([IntPtr] $Window, [string] $Name, [int] $TimeoutMs=3000, [switch] $Interactive) {
    $limit = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    $condition = if ($Interactive) {
        [Windows.Automation.Condition]::TrueCondition
    } else {
        [Windows.Automation.PropertyCondition]::new(
            [Windows.Automation.AutomationElement]::NameProperty, $Name)
    }
    do {
        $root = [Windows.Automation.AutomationElement]::FromHandle($Window)
        $matches = $root.FindAll([Windows.Automation.TreeScope]::Descendants, $condition)
        foreach ($element in $matches) {
            if ($element.Current.IsOffscreen) { continue }
            if ($Interactive) {
                $current = $element.Current
                $currentName = [string]$current.Name
                if ($currentName -ne $Name -and -not $currentName.StartsWith($Name + ': ')) { continue }
                if ($current.ControlType.ProgrammaticName -notmatch
                    'ControlType\.(Button|CheckBox|ComboBox|Document|Edit|Hyperlink|MenuItem|RadioButton|ListItem)$') { continue }
            }
            return $element
        }
        if ($TimeoutMs -gt 0) { Start-Sleep -Milliseconds 75 }
    } while ([DateTime]::UtcNow -lt $limit)
    return $null
}

function Require-NativeElement([IntPtr] $Window, [string] $Name, [switch] $Interactive) {
    $element = Find-NativeElement $Window $Name -Interactive:$Interactive
    if ($null -eq $element) {
        $root = [Windows.Automation.AutomationElement]::FromHandle($Window)
        $visible = $root.FindAll([Windows.Automation.TreeScope]::Descendants, [Windows.Automation.Condition]::TrueCondition) |
            ForEach-Object { $_.Current.Name } | Where-Object { $_ } | Select-Object -First 25
        throw "Missing visible element '$Name'. Visible names: $($visible -join ', ')."
    }
    return $element
}
