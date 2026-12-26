param(
    [Parameter(Mandatory = $true)][int]$ProcessId,
    [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Keys,
    [Parameter(Mandatory = $true)][string]$Shot,
    [int]$SettleMs = 1200,
    [int]$TypeDelayMs = 35
)

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class TxDrive4 {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr hWnd, bool altTab);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    public struct RECT { public int L, T, R, B; }
}
'@

$p = Get-Process -Id $ProcessId
$p.Refresh()
$hwnd = $p.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { throw "No main window." }

$ws = New-Object -ComObject WScript.Shell
[void]$ws.AppActivate($ProcessId)
[void][TxDrive4]::ShowWindow($hwnd, 9)
[void][TxDrive4]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 400

$foreground = [TxDrive4]::GetForegroundWindow()
$fgPid = 0
[void][TxDrive4]::GetWindowThreadProcessId($foreground, [ref]$fgPid)
if ($foreground -ne $hwnd -and $fgPid -ne $ProcessId) {
    [TxDrive4]::SwitchToThisWindow($hwnd, $true)
    Start-Sleep -Milliseconds 500
    $foreground = [TxDrive4]::GetForegroundWindow()
    [void][TxDrive4]::GetWindowThreadProcessId($foreground, [ref]$fgPid)
}

if ($foreground -ne $hwnd -and $fgPid -ne $ProcessId) {
    throw "DOSBox window did not come to the foreground (got $foreground pid $fgPid, want $hwnd pid $ProcessId)."
}

$rect = New-Object TxDrive4+RECT
[void][TxDrive4]::GetWindowRect($hwnd, [ref]$rect)
$x = [int](($rect.L + $rect.R) / 2)
$y = [int]($rect.T + ($rect.B - $rect.T) * 0.6)
[void][TxDrive4]::SetCursorPos($x, $y)
[TxDrive4]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
[TxDrive4]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 400

if ($Keys.Length -gt 0) {
    if ($TypeDelayMs -le 0) {
        [System.Windows.Forms.SendKeys]::SendWait($Keys)
    } else {
        # DOSBox drops bursty synthetic input, so feed one character (or one
        # {TOKEN}) at a time.  Literal SendKeys metacharacters are escaped.
        $i = 0
        while ($i -lt $Keys.Length) {
            $chunk = $null
            if ($Keys[$i] -eq '{') {
                $end = $Keys.IndexOf('}', $i)
                if ($end -ge 0) {
                    $chunk = $Keys.Substring($i, $end - $i + 1)
                    $i = $end + 1
                }
            }
            if ($null -eq $chunk) {
                $c = [string]$Keys[$i]
                if ('+^%~()[]'.Contains($c)) {
                    $chunk = '{' + $c + '}'
                } else {
                    $chunk = $c
                }
                ++$i
            }
            [System.Windows.Forms.SendKeys]::SendWait($chunk)
            Start-Sleep -Milliseconds $TypeDelayMs
        }
    }
}
Start-Sleep -Milliseconds $SettleMs

[void][TxDrive4]::GetWindowRect($hwnd, [ref]$rect)
$width = $rect.R - $rect.L
$height = $rect.B - $rect.T
$bmp = New-Object System.Drawing.Bitmap $width, $height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][TxDrive4]::PrintWindow($hwnd, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
$bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
"saved $Shot"
