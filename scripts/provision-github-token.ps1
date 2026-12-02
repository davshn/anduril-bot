<#
.SYNOPSIS
Stores the GitHub token for the belly's GitHub tab, over its USB port.

.DESCRIPTION
Reads a fine-grained personal access token from a local file that is never part of
the repository, sends it to the belly as "GHTOKEN <token>", and waits for
"github token saved". The belly keeps it in NVS, so it survives restarts and
app-only updates; a full flash of merged-binary.bin at 0x0 or an erase clears it.
The token is never printed. -Erase removes it from the belly.

.EXAMPLE
.\scripts\provision-github-token.ps1 -Port COM5
#>
param(
    [string]$Port = "COM5",
    [string]$TokenFile = (Join-Path $env:USERPROFILE ".anduril-secrets\github-token.txt"),
    [switch]$Erase
)

$ErrorActionPreference = "Stop"

if ($Erase) {
    $line = "GHTOKEN -"
    $expected = "github token erased"
} else {
    if (-not (Test-Path $TokenFile)) {
        throw "Token file not found: $TokenFile"
    }
    $token = (Get-Content $TokenFile -Raw).Trim()
    if ($token -notmatch '^[A-Za-z0-9_]{20,255}$') {
        throw "The token file must hold one GitHub token (letters, digits and _)."
    }
    $line = "GHTOKEN $token"
    $expected = "github token saved"
}

$serial = New-Object System.IO.Ports.SerialPort $Port, 115200
$serial.DtrEnable = $false
$serial.RtsEnable = $false
$serial.NewLine = "`n"
$serial.Open()
try {
    Start-Sleep -Milliseconds 200
    $null = $serial.ReadExisting()
    $serial.WriteLine("")
    $serial.WriteLine($line)
    $deadline = (Get-Date).AddSeconds(5)
    $received = ""
    while ((Get-Date) -lt $deadline) {
        $received += $serial.ReadExisting()
        if ($received -match [regex]::Escape($expected)) {
            Write-Output "The belly answered: $expected."
            return
        }
        if ($received -match "github token rejected[^\r\n]*") {
            throw "The belly refused the token: $($Matches[0])"
        }
        Start-Sleep -Milliseconds 100
    }
    throw "No answer from the belly on $Port. Is it running this firmware, and is the port free?"
} finally {
    $serial.Close()
}
