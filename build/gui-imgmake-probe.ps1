param(
    [string]$ShotPrefix = 'gui-imgmake'
)
$ErrorActionPreference = 'Stop'
$code = @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
public class ImgProbe {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr insertAfter, int x, int y, int cx, int cy, uint flags);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
  [DllImport("user32.dll", SetLastError=true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
  [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx, dy; public uint mouseData, dwFlags, time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Explicit)] public struct INPUTUNION { [FieldOffset(0)] public KEYBDINPUT ki; [FieldOffset(0)] public MOUSEINPUT mi; }
  [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public INPUTUNION u; }
  public static List<IntPtr> TopDialogs(uint pid) {
    var res = new List<IntPtr>();
    EnumWindows((h,l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid && IsWindowVisible(h)) {
        var c = new StringBuilder(64); GetClassName(h, c, 64);
        if (c.ToString() == "#32770") res.Add(h);
      }
      return true;
    }, IntPtr.Zero);
    return res;
  }
  public static IntPtr FindChild(IntPtr dlg, string cls, int id) {
    IntPtr f = IntPtr.Zero;
    EnumChildWindows(dlg, (h,l) => {
      if (IsWindowVisible(h)) {
        var c = new StringBuilder(64); GetClassName(h, c, 64);
        if (c.ToString() == cls && GetDlgCtrlID(h) == id) { f = h; return false; }
      }
      return true;
    }, IntPtr.Zero);
    return f;
  }
  public static string DescribeChildren(IntPtr dlg) {
    var sb = new StringBuilder();
    EnumChildWindows(dlg, (h,l) => {
      var c = new StringBuilder(64); GetClassName(h, c, 64);
      string cls = c.ToString();
      if (cls == "Edit" || cls == "Button" || cls == "ComboBox" || cls == "ComboBoxEx32") {
        var t = new StringBuilder(512); GetWindowText(h, t, 512);
        sb.AppendLine("  " + cls + " id=" + GetDlgCtrlID(h) + " vis=" + IsWindowVisible(h) + " text='" + t + "'");
      }
      return true;
    }, IntPtr.Zero);
    return sb.ToString();
  }
  public static void TypeUnicode(string s) {
    foreach (char ch in s) {
      INPUT[] a = new INPUT[2];
      a[0].type = 1; a[0].u.ki.wVk = 0; a[0].u.ki.wScan = (ushort)ch; a[0].u.ki.dwFlags = 4;
      a[1].type = 1; a[1].u.ki.wVk = 0; a[1].u.ki.wScan = (ushort)ch; a[1].u.ki.dwFlags = 6;
      SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
      Thread.Sleep(12);
    }
  }
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr MainWindow(uint pid) {
    IntPtr f = IntPtr.Zero;
    EnumWindows((h,l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid && IsWindowVisible(h)) {
        var c = new StringBuilder(64); GetClassName(h, c, 64);
        if (c.ToString() == "SDLParent") { f = h; return false; }
      }
      return true;
    }, IntPtr.Zero);
    return f;
  }
  public static void Activate(IntPtr h) {
    ShowWindow(h, 9);
    SetWindowPos(h, new IntPtr(-1), 40, 40, 0, 0, 0x0043);
    IntPtr fg = GetForegroundWindow();
    uint fpid; uint tid = GetWindowThreadProcessId(fg, out fpid);
    uint cur = GetCurrentThreadId();
    if (tid != 0 && tid != cur) AttachThreadInput(cur, tid, true);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    if (tid != 0 && tid != cur) AttachThreadInput(cur, tid, false);
    Thread.Sleep(300);
  }
  public static void Click(IntPtr h) {
    RECT r; GetWindowRect(h, out r);
    SetCursorPos((r.L + r.R) / 2, (r.T + r.B) / 2);
    Thread.Sleep(120);
    mouse_event(2, 0, 0, 0, UIntPtr.Zero);
    Thread.Sleep(60);
    mouse_event(4, 0, 0, 0, UIntPtr.Zero);
    Thread.Sleep(250);
  }
  public static bool IsForeground(IntPtr h) { return GetForegroundWindow() == h; }
  public static void ClickRel(IntPtr h, int rx, int ry) {
    RECT r; GetWindowRect(h, out r);
    int sx = r.L + rx, sy = r.T + ry;
    SetCursorPos(sx - 2, sy - 2); Thread.Sleep(40);
    SetCursorPos(sx, sy); Thread.Sleep(150);
    mouse_event(1, 0, 0, 0, UIntPtr.Zero);
    mouse_event(2, 0, 0, 0, UIntPtr.Zero);
    Thread.Sleep(80);
    mouse_event(4, 0, 0, 0, UIntPtr.Zero);
    Thread.Sleep(500);
  }
}
'@
Add-Type -TypeDefinition $code
$cwd = Join-Path $PSScriptRoot 'probe-cwd-imgmake'
if (Test-Path $cwd) { Remove-Item -LiteralPath $cwd -Recurse -Force }
New-Item -ItemType Directory -Force -Path $cwd | Out-Null
$p = Start-Process -FilePath 'C:\DOSBox-X\dosbox-x.exe' -ArgumentList @('-noprimaryconf', '-nolocalconf') -WorkingDirectory $cwd -PassThru
try {
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 300
        $hwnd = [ImgProbe]::MainWindow([uint32]$p.Id)
    }
    if ($hwnd -eq [IntPtr]::Zero) { throw 'No DOSBox-X main window.' }
    for ($i = 0; $i -lt 40; $i++) {
        $p.Refresh()
        if ($p.MainWindowTitle -match 'COMMAND') { break }
        Start-Sleep -Milliseconds 300
    }
    Start-Sleep -Milliseconds 600
    $r = New-Object ImgProbe+RECT
    [ImgProbe]::GetWindowRect($hwnd, [ref]$r) | Out-Null
    "pid=$($p.Id) rect=($($r.L),$($r.T))-($($r.R),$($r.B)) size=$($r.R-$r.L)x$($r.B-$r.T)"
    [ImgProbe]::Activate($hwnd)
    "foreground=$([ImgProbe]::IsForeground($hwnd))"
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class ImgSend {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
}
'@
    [ImgSend]::PostMessage($hwnd, 0x111, [IntPtr]4975, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 900
    & "$PSScriptRoot\dosbox-capture.ps1" -ProcessId $p.Id -Shot (Join-Path $PSScriptRoot "$ShotPrefix-1-dialog.png") | Out-Null
    # click 1.44MB checkbox (row 2, middle), then OK button
    [ImgProbe]::ClickRel($hwnd, 343, 225)
    & "$PSScriptRoot\dosbox-capture.ps1" -ProcessId $p.Id -Shot (Join-Path $PSScriptRoot "$ShotPrefix-2-checked.png") | Out-Null
    [ImgProbe]::ClickRel($hwnd, 303, 358)
    Start-Sleep -Milliseconds 1800
    & "$PSScriptRoot\dosbox-capture.ps1" -ProcessId $p.Id -Shot (Join-Path $PSScriptRoot "$ShotPrefix-3-after-ok.png") | Out-Null
    $target = Join-Path $cwd 'GUI144.IMG'
    $dlgs = [ImgProbe]::TopDialogs([uint32]$p.Id)
    "dialogs after OK: $($dlgs.Count)"
    if ($dlgs.Count -gt 0) {
        $d = $dlgs[0]
        $t = New-Object System.Text.StringBuilder 256
        # simple title via DescribeChildren is not title; use GetWindowText through WList output below
        "--- controls ---"
        [ImgProbe]::DescribeChildren($d)
        $edit = [ImgProbe]::FindChild($d, 'Edit', 1148)
        $save = [ImgProbe]::FindChild($d, 'Button', 1)
        "edit=0x$('{0:X}' -f $edit.ToInt64()) save=0x$('{0:X}' -f $save.ToInt64())"
        if ($edit -ne [IntPtr]::Zero -and $save -ne [IntPtr]::Zero) {
            [ImgProbe]::SetForegroundWindow($d) | Out-Null
            Start-Sleep -Milliseconds 200
            [ImgProbe]::Click($edit)
            Start-Sleep -Milliseconds 200
            [ImgProbe]::TypeUnicode($target)
            Start-Sleep -Milliseconds 300
            [ImgProbe]::Click($save)
            Start-Sleep -Milliseconds 2500
        }
    }
    "files in cwd:"
    Get-ChildItem $cwd -Force | Select-Object Name,Length,LastWriteTime | Format-Table -AutoSize
    "recent IMG files in C:\DOSBox-X:"
    Get-ChildItem 'C:\DOSBox-X' -Filter '*.IMG' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt (Get-Date).AddMinutes(-3) } | Select-Object Name,Length,LastWriteTime | Format-Table -AutoSize
    "all visible windows for pid:"
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class WList {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  public static List<string> Get(uint pid) {
    var r = new List<string>();
    EnumWindows((h,l) => { uint p; GetWindowThreadProcessId(h,out p); if (p==pid && IsWindowVisible(h)) { var c=new StringBuilder(128); GetClassName(h,c,128); var t=new StringBuilder(256); GetWindowText(h,t,256); r.Add("0x"+h.ToInt64().ToString("X")+" ["+c+"] "+t); } return true; }, IntPtr.Zero);
    return r;
  }
}
'@
    [WList]::Get([uint32]$p.Id)
    $dlgs2 = [ImgProbe]::TopDialogs([uint32]$p.Id)
    foreach ($d2 in $dlgs2) { "--- remaining dialog children ---"; [ImgProbe]::DescribeChildren($d2) }
} finally {
    if (-not $p.HasExited) { $p.Kill() }
}
