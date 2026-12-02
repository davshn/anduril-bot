<#
.SYNOPSIS
Stores the room light's FastCon mesh key in the head, over its USB port.

.DESCRIPTION
Reads the key (8 hex digits) from a local file that is never part of the repository,
sends it to the head as "LIGHTKEY <key>", and waits for "light key saved". The head
keeps it in its NVS, so it survives restarts and app-only updates; a full erase or a
merged-binary flash at 0x0 clears it, and then this script must run again.
The key is never printed.

.EXAMPLE
.\head\tools\provision-light-key.ps1 -Port COM6
#>
param(
    [string]$Port = "COM6",
    [string]$KeyFile = (Join-Path $env:USERPROFILE ".anduril-secrets\fastcon-key.txt")
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $KeyFile)) {
    throw "Key file not found: $KeyFile"
}
$key = (Get-Content $KeyFile -Raw).Trim()
if ($key -notmatch '^[0-9a-fA-F]{8}$') {
    throw "The key file must hold exactly 8 hex digits."
}

$serial = New-Object System.IO.Ports.SerialPort $Port, 115200
$serial.DtrEnable = $false
$serial.RtsEnable = $false
$serial.NewLine = "`n"
$serial.ReadTimeout = 500
$serial.Open()
try {
    Start-Sleep -Milliseconds 200
    $null = $serial.ReadExisting()
    $serial.WriteLine("")
    $serial.WriteLine("LIGHTKEY $key")
    $deadline = (Get-Date).AddSeconds(5)
    $received = ""
    while ((Get-Date) -lt $deadline) {
        $received += $serial.ReadExisting()
        if ($received -match "light key saved") {
            Write-Output "The head saved the light key."
            return
        }
        if ($received -match "light key (rejected|not saved)[^\r\n]*") {
            throw "The head refused the key: $($Matches[0])"
        }
        Start-Sleep -Milliseconds 100
    }
    throw "No answer from the head on $Port. Is it running this firmware, and is the port free?"
} finally {
    $serial.Close()
}
