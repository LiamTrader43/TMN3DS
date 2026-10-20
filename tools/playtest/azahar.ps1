# Drives Azahar for a playtest: starts it with a .3dsx, presses the 3DS's buttons through the keyboard, takes
# screenshots of its window, closes it.
#
#   azahar.ps1 start [-App <3dsx>]          start Azahar (dismissing its "Update Available" prompt)
#   azahar.ps1 keys -Keys "<sequence>"      press buttons: space separated steps, each Button[:ms] (held that long,
#                                           default 80) or wait:<ms>; buttons A B X Y L R Up Down Left Right Start Select,
#                                           several held at once joined with + (Right+Y:300)
#   azahar.ps1 mash -Seconds <n> [-Dir Right] [-Shot <dir>] [-Every <s>] [-NoDrift]
#                                           play for n seconds: the direction held, Y attacks, now and then B (jump),
#                                           X (super attack), A (dodge); a screenshot every -Every seconds into -Shot
#   azahar.ps1 shot -Out <png>              screenshot Azahar's window
#   azahar.ps1 stop                         close Azahar
#
# The key map is the user's Azahar profile: A=0 B=5 X=6 Y=4, D-pad W A S D, L=T R=Y, Start=Enter, Select=Shift.
param(
    [Parameter(Mandatory = $true)][ValidateSet("start", "keys", "mash", "shot", "stop")][string]$Action,
    [string]$App = "$env:APPDATA\Azahar\sdmc\3ds\TMN3DS_Playtest.3dsx",
    [string]$Keys = "",
    [int]$Seconds = 30,
    [string]$Dir = "Right",
    [string]$Shot = "",
    [int]$Every = 10,
    [string]$Out = "",
    [switch]$NoDrift
)

$ErrorActionPreference = "Stop"
$Exe = "C:\Program Files\Azahar\azahar.exe"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Win {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

# The 3DS's buttons as the keys Azahar's profile maps them to (virtual-key codes)
$Map = @{
    "A" = 0x30; "B" = 0x35; "X" = 0x36; "Y" = 0x34; "Up" = 0x57; "Left" = 0x41; "Down" = 0x53; "Right" = 0x44;
    "L" = 0x54; "R" = 0x59; "Start" = 0x0D; "Select" = 0x10
}

function Get-Azahar {
    $p = Get-Process azahar -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if (-not $p) { throw "Azahar isn't running" }
    return $p
}

function Focus-Azahar {
    $p = Get-Azahar
    [Win]::ShowWindow($p.MainWindowHandle, 9) | Out-Null # (SW_RESTORE)
    [Win]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
    Start-Sleep -Milliseconds 50
    return $p
}

function Key-Down([string]$b) {
    $vk = $Map[$b]
    if ($null -eq $vk) { throw "no button $b" }
    [Win]::keybd_event([byte]$vk, [byte][Win]::MapVirtualKey($vk, 0), 0, [UIntPtr]::Zero)
}

function Key-Up([string]$b) {
    $vk = $Map[$b]
    [Win]::keybd_event([byte]$vk, [byte][Win]::MapVirtualKey($vk, 0), 2, [UIntPtr]::Zero) # (KEYEVENTF_KEYUP)
}

function Press([string]$buttons, [int]$ms) {
    $list = $buttons -split "\+"
    foreach ($b in $list) { Key-Down $b }
    Start-Sleep -Milliseconds $ms
    foreach ($b in $list) { Key-Up $b }
}

function Take-Shot([string]$path) {
    $p = Get-Azahar
    $r = New-Object Win+RECT
    [Win]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
    $dir = Split-Path -Parent $path
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    Write-Output $path
}

# The "Update Available" prompt Azahar shows as it starts: its Ignore button, through UI Automation
function Dismiss-Update {
    $root = [System.Windows.Automation.AutomationElement]::RootElement
    $cond = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty, "Ignore")
    for ($i = 0; $i -lt 20; $i++) {
        $button = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $cond)
        if ($button) {
            $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
            return $true
        }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

switch ($Action) {
    "start" {
        if (Get-Process azahar -ErrorAction SilentlyContinue) { throw "Azahar is already running" }
        Start-Process -FilePath $Exe -ArgumentList "`"$App`""
        if (Dismiss-Update) { Write-Output "dismissed the update prompt" }
        Start-Sleep -Seconds 2
        Focus-Azahar | Out-Null
        Write-Output "started $App"
    }
    "keys" {
        Focus-Azahar | Out-Null
        foreach ($step in ($Keys -split "\s+" | Where-Object { $_ })) {
            $parts = $step -split ":"
            if ($parts[0] -eq "wait") { Start-Sleep -Milliseconds ([int]$parts[1]); continue }
            $ms = if ($parts.Count -gt 1) { [int]$parts[1] } else { 80 }
            Press $parts[0] $ms
            Start-Sleep -Milliseconds 60
        }
    }
    "mash" {
        Focus-Azahar | Out-Null
        $end = (Get-Date).AddSeconds($Seconds)
        $nextShot = (Get-Date).AddSeconds($Every)
        $n = 0; $shots = 0
        $Back = @{ "Right" = "Left"; "Left" = "Right"; "Up" = "Down"; "Down" = "Up" }[$Dir]
        $Main = $Dir
        $started = Get-Date
        Key-Down $Dir
        try {
            while ((Get-Date) -lt $end) {
                $n++
                # (3 s of every 12 facing back: the enemies behind)
                $phase = ((Get-Date) - $started).TotalSeconds % 12
                $want = if ($phase -ge 9) { $Back } else { $Main }
                if ($want -ne $Dir) { Key-Up $Dir; $Dir = $want; Key-Down $Dir }
                Press "Y" 60
                Start-Sleep -Milliseconds 90
                if ($n % 9 -eq 0) { Press "B" 80; Start-Sleep -Milliseconds 120 }
                if ($n % 37 -eq 0) { Press "X" 80 }
                if ($n % 23 -eq 0) { Key-Up $Dir; Press "A" 80; Key-Down $Dir }
                # (drifting down, then up, now and then: along a wall to the way on)
                if (-not $NoDrift -and $n % 13 -eq 0) { Press "Down" 450 }
                if (-not $NoDrift -and $n % 29 -eq 0) { Press "Up" 600 }
                if ($Shot -and (Get-Date) -gt $nextShot) {
                    $shots++
                    Take-Shot (Join-Path $Shot ("shot_{0:D4}.png" -f $shots)) | Out-Null
                    $nextShot = (Get-Date).AddSeconds($Every)
                }
            }
        } finally { Key-Up $Dir }
        Write-Output "mashed $Seconds s, $shots screenshots"
    }
    "shot" { Take-Shot $Out }
    "stop" {
        Get-Process azahar -ErrorAction SilentlyContinue | ForEach-Object { $_.CloseMainWindow() | Out-Null }
        Start-Sleep -Seconds 2
        Get-Process azahar -ErrorAction SilentlyContinue | Stop-Process
        Write-Output "stopped"
    }
}
