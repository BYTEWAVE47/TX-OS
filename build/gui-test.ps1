param(
    [Parameter(Mandatory = $true)][string]$ImagePath,
    [int]$DriveCommand = 4362
)
$ErrorActionPreference = 'Stop'
$code = @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
public class GuiTest {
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
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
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
  public static string FullTest(uint pid, IntPtr main, string path, int cmd) {
    var log = new StringBuilder();
    PostMessage(main, 0x111, (IntPtr)cmd, IntPtr.Zero);
    Thread.Sleep(1000);
    log.AppendLine("After menu command:");
    log.Append(DescribeDialogs(pid));
    var dlgs = Dialogs(pid);
    if (dlgs.Count == 0) return log.ToString();
    IntPtr dlg = dlgs[0];
    if (Title(dlg) != "Select an image file for Drive A:") return log.ToString();
    IntPtr edit = FindChild(dlg, "Edit", 1148);
    IntPtr open = FindChild(dlg, "Button", 1);
    log.AppendLine("edit=0x" + edit.ToInt64().ToString("X") + " open=0x" + open.ToInt64().ToString("X"));
    if (edit == IntPtr.Zero || open == IntPtr.Zero) return log.ToString();
    SetForegroundWindow(dlg);
    Thread.Sleep(200);
    Click(edit);
    Thread.Sleep(250);
    TypeUnicode(path);
    Thread.Sleep(300);
    Click(open);
    Thread.Sleep(1600);
    log.AppendLine("After Open:");
    log.Append(DescribeDialogs(pid));
    return log.ToString();
  }
  public static void SaveWindow(IntPtr h, string path) {
    RECT r; GetWindowRect(h, out r);
    using (var bmp = new System.Drawing.Bitmap(r.R - r.L, r.B - r.T))
    using (var g = System.Drawing.Graphics.FromImage(bmp)) {
      IntPtr hdc = g.GetHdc(); PrintWindow(h, hdc, 2); g.ReleaseHdc(hdc);
      bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
    }
  }
}
'@
Add-Type -TypeDefinition $code -ReferencedAssemblies System.Drawing
$p = Start-Process -FilePath 'C:\DOSBox-X\dosbox-x.exe' -ArgumentList @('-noprimaryconf', '-nolocalconf') -PassThru
try {
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 30 -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 300
        $hwnd = [GuiTest]::MainWindow([uint32]$p.Id)
    }
    if ($hwnd -eq [IntPtr]::Zero) { throw 'No DOSBox-X main window.' }
    for ($i = 0; $i -lt 40; $i++) {
        $p.Refresh()
        if ($p.MainWindowTitle -match 'COMMAND') { break }
        Start-Sleep -Milliseconds 300
    }
    Start-Sleep -Milliseconds 500
    "started pid=$($p.Id) hwnd=0x$('{0:X}' -f $hwnd.ToInt64()) title=[$((Get-Process -Id $p.Id).MainWindowTitle)]"
    [GuiTest]::FullTest([uint32]$p.Id, $hwnd, $ImagePath, $DriveCommand)
    Start-Sleep -Milliseconds 500
    [GuiTest]::SaveWindow($hwnd, 'C:\Users\BYTEWAVE\Documents\TXOS\build\gui-test-main.png')
    'saved build\gui-test-main.png'
} finally {
    if (-not $p.HasExited) { $p.Kill() }
}
