param(
    [Parameter(Mandatory=$true)][int]$ProcessId,
    [string]$Text = "",
    [switch]$Enter,
    [int]$DelayMs = 55,
    [int]$AfterMs = 600,
    [string]$Shot = ""
)
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class TxKey {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint uCode, uint uMapType);
    [DllImport("user32.dll")] public static extern short VkKeyScanExW(char ch, IntPtr hkl);
    [DllImport("user32.dll")] public static extern uint MapVirtualKeyEx(uint uCode, uint uMapType, IntPtr hkl);
    public struct RECT { public int L, T, R, B; }
}
'@
$p = Get-Process -Id $ProcessId -ErrorAction Stop
$ws = New-Object -ComObject WScript.Shell
[void]$ws.AppActivate($ProcessId)
Start-Sleep -Milliseconds 400
$h = $p.MainWindowHandle
[TxKey]::ShowWindow($h, 9) | Out-Null
[TxKey]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 350
$rect = New-Object TxKey+RECT
[TxKey]::GetWindowRect($h, [ref]$rect) | Out-Null
[TxKey]::SetCursorPos([int](($rect.L+$rect.R)/2), [int](($rect.T+$rect.B)/2)) | Out-Null
[TxKey]::mouse_event(2,0,0,0,[UIntPtr]::Zero)
[TxKey]::mouse_event(4,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 250

function Send-Vk([byte]$vk, [byte]$scan) {
    [TxKey]::keybd_event($vk, $scan, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 35
    [TxKey]::keybd_event($vk, $scan, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds $DelayMs
}

$usHkl = [IntPtr]0x04090409
foreach ($ch in $Text.ToCharArray()) {
    $vkScan = [TxKey]::VkKeyScanExW($ch, $usHkl)
    if ($vkScan -eq -1) { continue }
    $vk = [byte]($vkScan -band 0xFF)
    $mods = [byte](($vkScan -shr 8) -band 0xFF)
    $shift = ($mods -band 1) -ne 0
    $ctrl  = ($mods -band 2) -ne 0
    $alt   = ($mods -band 4) -ne 0
    if ($shift) { [TxKey]::keybd_event(0x10, 0x2A, 0, [UIntPtr]::Zero) }
    if ($ctrl)  { [TxKey]::keybd_event(0x11, 0x1D, 0, [UIntPtr]::Zero) }
    if ($alt)   { [TxKey]::keybd_event(0x12, 0x38, 0, [UIntPtr]::Zero) }
    Send-Vk $vk ([byte][TxKey]::MapVirtualKeyEx([uint32]$vk, 0, $usHkl))
    if ($alt)   { [TxKey]::keybd_event(0x12, 0x38, 2, [UIntPtr]::Zero) }
    if ($ctrl)  { [TxKey]::keybd_event(0x11, 0x1D, 2, [UIntPtr]::Zero) }
    if ($shift) { [TxKey]::keybd_event(0x10, 0x2A, 2, [UIntPtr]::Zero) }
}
if ($Enter) {
    Send-Vk 0x0D 0x1C
}
Start-Sleep -Milliseconds $AfterMs
if ($Shot) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\dosbox-capture.ps1" -ProcessId $ProcessId -Shot $Shot | Out-Null
}
