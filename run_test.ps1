# Runs a build for a while, saves window captures to shots\, closes it and prints the log tail.
param([string]$Script = "", [string]$Preset = 'debug', [int[]]$At = @(10, 25, 45), [int]$Skip = 61, [int]$First = 70, [string]$Dir = "", [string]$GameArgs = "")
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public class W { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r); [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags); [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; } }
'@
$d = "$PSScriptRoot\out\build\$Preset"; $shots = "$PSScriptRoot\shots"; New-Item -ItemType Directory -Force $shots | Out-Null
if ($Dir) { $d = $Dir }
$env:ININJA_SCRIPT = $Script
Add-Type -AssemblyName System.Windows.Forms
$scale = (Get-CimInstance Win32_VideoController | Select-Object -First 1).CurrentHorizontalResolution / [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Width
$start = @{ FilePath = "$d\ININJA.exe"; WorkingDirectory = $d; PassThru = $true }; if ($GameArgs) { $start.ArgumentList = $GameArgs }
$p = Start-Process @start
$prev = 0
foreach ($t in $At) {
    Start-Sleep -Seconds ($t - $prev); $prev = $t; $p.Refresh()
    if ($p.HasExited) { "exited before ${t}s, code $('{0:X8}' -f $p.ExitCode)"; break }
    $r = New-Object W+RECT; [void][W]::GetWindowRect($p.MainWindowHandle, [ref]$r); $w = [int](($r.R - $r.L) * $scale); $h = [int](($r.B - $r.T) * $scale)
    if ($w -gt 0) {
        $bmp = New-Object System.Drawing.Bitmap $w, $h; $g = [System.Drawing.Graphics]::FromImage($bmp)
        $dc = $g.GetHdc(); [void][W]::PrintWindow($p.MainWindowHandle, $dc, 2); $g.ReleaseHdc($dc)  # the window itself, whatever covers it
        $small = New-Object System.Drawing.Bitmap $bmp, 960, ([int](960 * $h / $w)); $small.Save("$shots\t$t.png")
        $g.Dispose(); $bmp.Dispose(); $small.Dispose(); "shot at ${t}s ${w}x${h}"
    }
}
if (-not $p.HasExited) { [void]$p.CloseMainWindow(); Start-Sleep 3; if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; "force killed" } }
$log = Get-ChildItem "$d\logs" | Sort-Object LastWriteTime | Select-Object -Last 1
$lines = Get-Content $log.FullName | Where-Object { $_ -notmatch 'vertex shader|exports running' }
"$($log.Name) lines: $($lines.Count)"
$lines | Select-Object -Skip $Skip -First $First | ForEach-Object { if ($_.Length -gt 170) { $_.Substring(0, 170) } else { $_ } }
