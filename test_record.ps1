# TeleRec 录屏流程自动化测试（需在解锁桌面后运行）
# 默认快捷键：Ctrl+Alt+R 开始/停止、Ctrl+Alt+F10 暂停/继续（P 被占用时的备用键）、Ctrl+Alt+S 停止保存
# 界面底部会显示实际生效的快捷键，如不同请修改下方 $PauseKey
param(
    [int]$RecordSec = 4,     # 第一段录制秒数
    [int]$PauseSec = 6,      # 暂停秒数
    [int]$ResumeSec = 4,     # 继续后录制秒数
    [byte]$PauseKey = 0x79   # 0x50=P, 0x79=F10
)

$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class HK {
  [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
  public const uint KEYUP = 0x0002;
  public static void Combo(byte k1, byte k2, byte k3) {
    keybd_event(k1,0,0,(UIntPtr)0); keybd_event(k2,0,0,(UIntPtr)0);
    keybd_event(k3,0,0,(UIntPtr)0);
    keybd_event(k3,0,KEYUP,(UIntPtr)0); keybd_event(k2,0,KEYUP,(UIntPtr)0); keybd_event(k1,0,KEYUP,(UIntPtr)0);
  }
}
'@

function Send-Hotkey([byte]$key) {
    [HK]::Combo(0x11, 0x12, $key)   # Ctrl + Alt + key
    Start-Sleep -Milliseconds 300
}

$t0 = Get-Date
Write-Output "[$(Get-Date -Format HH:mm:ss)] Ctrl+Alt+R 开始录制..."
Send-Hotkey 0x52
Start-Sleep -Seconds $RecordSec

Write-Output "[$(Get-Date -Format HH:mm:ss)] 暂停..."
Send-Hotkey $PauseKey
Start-Sleep -Seconds $PauseSec

Write-Output "[$(Get-Date -Format HH:mm:ss)] 继续..."
Send-Hotkey $PauseKey
Start-Sleep -Seconds $ResumeSec

Write-Output "[$(Get-Date -Format HH:mm:ss)] Ctrl+Alt+S 停止保存..."
Send-Hotkey 0x53
$wall = [math]::Round(((Get-Date) - $t0).TotalSeconds, 0)
Start-Sleep -Seconds 3

# 找最新的 mp4
$dir = Join-Path ([Environment]::GetFolderPath('MyVideos')) 'TeleRec'
if (-not (Test-Path $dir)) { Write-Output "FAIL: 输出目录不存在（录制未开始？）"; exit 1 }
$f = Get-ChildItem $dir -Filter *.mp4 | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $f) { Write-Output "FAIL: 未找到输出的 mp4 文件"; exit 1 }
Write-Output "文件: $($f.FullName)  大小: $([math]::Round($f.Length/1KB)) KB"

$shell = New-Object -ComObject Shell.Application
$folder = $shell.Namespace($f.DirectoryName)
$duration = $folder.GetDetailsOf($folder.ParseName($f.Name), 27)  # 时长
$expect = $RecordSec + $ResumeSec
Write-Output "墙钟耗时: $wall 秒   视频时长: $duration   (预期约 $expect 秒，暂停 $PauseSec 秒不计入)"
Write-Output "如视频时长明显大于墙钟 - 暂停秒数，说明暂停未生效，请确认界面显示的暂停快捷键。"
Write-Output "测试完成。"