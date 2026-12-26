param(
    [Parameter(Mandatory = $true)][string]$ImagePath,
    [Parameter(Mandatory = $true)][int]$DriveCommand,
    [string]$ShotPrefix = 'gui-mount',
    [switch]$AutoAccept
)
$ErrorActionPreference = 'Stop'
$code = @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
public class GuiProbe {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
  [DllImport("user32.dll", SetLastError=true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx, dy; public uint mouseData, dwFlags, time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Explicit)] public struct INPUTUNION { [FieldOffset(0)] public KEYBDINPUT ki; [FieldOffset(0)] public MOUSEINPUT mi; }
  [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public INPUTUNION u; }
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
  public static List<IntPtr> Dialogs(uint pid) {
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
  public static string Title(IntPtr h) { var t = new StringBuilder(1024); GetWindowText(h, t, 1024); return t.ToString(); }
  public static string DescribeDialogs(uint pid) {
    var sb = new StringBuilder();
    foreach (IntPtr d in Dialogs(pid)) {
      sb.AppendLine("dialog: " + Title(d));
      EnumChildWindows(d, (ch,l) => {
        if (IsWindowVisible(ch)) {
          var c = new StringBuilder(64); GetClassName(ch, c, 64);
          var t = new StringBuilder(1024); GetWindowText(ch, t, 1024);
          if (t.Length > 0) sb.AppendLine("  " + c + " | " + t);
        }
        return true;
      }, IntPtr.Zero);
    }
    if (sb.Length == 0) sb.AppendLine("(no dialog)");
    return sb.ToString();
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
  public static IntPtr FindButtonText(IntPtr dlg, string contains) {
    IntPtr f = IntPtr.Zero;
    EnumChildWindows(dlg, (h,l) => {
      if (IsWindowVisible(h)) {
        var c = new StringBuilder(64); GetClassName(h, c, 64);
        if (c.ToString() == "Button") {
          string t = Title(h);
          if (t.Contains(contains)) { f = h; return false; }
        }
      }
      return true;
    }, IntPtr.Zero);
    return f;
  }
  public static void Click(IntPtr h) {
    RECT r; GetWindowRect(h, out r);
    SetCursorPos((r.L + r.R) / 2, (r.T + r.B) / 2);
    mouse_event(2, 0, 0, 0, UIntPtr.Zero);
    mouse_event(4, 0, 0, 0, UIntPtr.Zero);
  }
  public static void TypeUnicode(string s) {
    foreach (char ch in s) {
      INPUT[] a = new INPUT[2];
      a[0].type = 1; a[0].u.ki.wVk = 0; a[0].u.ki.wScan = (ushort)ch; a[0].u.ki.dwFlags = 4;
      a[1].type = 1; a[1].u.ki.wVk = 0; a[1].u.ki.wScan = (ushort)ch; a[1].u.ki.dwFlags = 6;
      SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
      Thread.Sleep(18);
    }
  }
  public static void CloseDialogs(uint pid) {
    for (int k = 0; k < 5; k++) {
      var ds = Dialogs(pid);
      if (ds.Count == 0) break;
      PostMessage(ds[0], 0x10, IntPtr.Zero, IntPtr.Zero);
      Thread.Sleep(400);
    }
  }
}
'@
Add-Type -TypeDefinition $code
$cwd = Join-Path $PSScriptRoot 'probe-cwd'
New-Item -ItemType Directory -Force -Path $cwd | Out-Null
$p = Start-Process -FilePath 'C:\DOSBox-X\dosbox-x.exe' -ArgumentList @('-noprimaryconf', '-nolocalconf') -WorkingDirectory $cwd -PassThru
try {
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 300
        $hwnd = [GuiProbe]::MainWindow([uint32]$p.Id)
    }
    if ($hwnd -eq [IntPtr]::Zero) { throw 'No DOSBox-X main window.' }
    for ($i = 0; $i -lt 40; $i++) {
        $p.Refresh()
        if ($p.MainWindowTitle -match 'COMMAND') { break }
        Start-Sleep -Milliseconds 300
    }
    Start-Sleep -Milliseconds 500
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class ProbeSend {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
}
'@
    [ProbeSend]::PostMessage($hwnd, 0x111, [IntPtr]$DriveCommand, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 1200
    "started pid=$($p.Id) hwnd=0x$('{0:X}' -f $hwnd.ToInt64()) title=[$((Get-Process -Id $p.Id).MainWindowTitle)]"
    "After menu command:"
    [GuiProbe]::DescribeDialogs([uint32]$p.Id)
    $dlgs = [GuiProbe]::Dialogs([uint32]$p.Id)
    if ($dlgs.Count -gt 0) {
        $dlg = $dlgs[0]
        $title = [GuiProbe]::Title($dlg)
        if ($title.StartsWith('Select an image file')) {
            $edit = [GuiProbe]::FindChild($dlg, 'Edit', 1148)
            $open = [GuiProbe]::FindChild($dlg, 'Button', 1)
            if ($edit -ne [IntPtr]::Zero -and $open -ne [IntPtr]::Zero) {
                [GuiProbe]::SetForegroundWindow($dlg) | Out-Null
                Start-Sleep -Milliseconds 200
                [GuiProbe]::Click($edit); Start-Sleep -Milliseconds 250
                [GuiProbe]::TypeUnicode($ImagePath); Start-Sleep -Milliseconds 300
                [GuiProbe]::Click($open); Start-Sleep -Milliseconds 1800
                "After Open:"
                [GuiProbe]::DescribeDialogs([uint32]$p.Id)
                if ($AutoAccept) {
                    $dlgs2 = [GuiProbe]::Dialogs([uint32]$p.Id)
                    if ($dlgs2.Count -gt 0 -and [GuiProbe]::Title($dlgs2[0]).StartsWith('Mounting FAT32')) {
                        $yes = [GuiProbe]::FindChild($dlgs2[0], 'Button', 6)
                        if ($yes -eq [IntPtr]::Zero) { $yes = [GuiProbe]::FindChild($dlgs2[0], 'Button', 1) }
                        if ($yes -ne [IntPtr]::Zero) {
                            if ($yes -ne [IntPtr]::Zero) { "clicking button" } else { 'button not found' }
                            [GuiProbe]::Click($yes)
                            Start-Sleep -Milliseconds 2000
                            "After Yes:"
                            [GuiProbe]::DescribeDialogs([uint32]$p.Id)
                        } else { 'Yes button not found' }
                    }
                }
            } else { 'edit/open not found' }
        }
    }
    & "$PSScriptRoot\dosbox-capture.ps1" -ProcessId $p.Id -Shot (Join-Path $PSScriptRoot "$ShotPrefix-after.png") | Out-Null
    [GuiProbe]::CloseDialogs([uint32]$p.Id)
    Start-Sleep -Milliseconds 400
    & "$PSScriptRoot\txkey.ps1" -ProcessId $p.Id -Text 'mount' -Enter -AfterMs 700 -Shot (Join-Path $PSScriptRoot "$ShotPrefix-mount.png")
} finally {
    try { [GuiProbe]::CloseDialogs([uint32]$p.Id) } catch {}
    if (-not $p.HasExited) { $p.Kill() }
}
