<#
.SYNOPSIS
Stores up to three Google calendars for the belly's calendar tab, over its USB port.

.DESCRIPTION
Reads a JSON file that is never part of the repository, with up to three calendars:

  [
    { "name": "Personal", "color": "#3F7FBF", "url": "https://calendar.google.com/calendar/ical/.../basic.ics" },
    { "name": "Trabajo",  "color": "#E91E63", "url": "https://calendar.google.com/calendar/ical/.../basic.ics" }
  ]

Each "url" is the calendar's secret address in iCal format, from Google Calendar's
settings ("Integrate calendar"). Whoever has it reads the calendar, so the script never
prints it. The calendars go to slots 1, 2 and 3 in order, as
"CALENDAR <slot> <color> <url> <name>", and the slots left over are erased. The belly
keeps them in NVS, so they survive restarts and app-only updates; a full flash of
merged-binary.bin at 0x0 or an erase clears them. -List shows the stored slots
without their addresses. -Erase removes all three.

.EXAMPLE
.\scripts\provision-calendars.ps1 -Port COM5
#>
param(
    [string]$Port = "COM5",
    [string]$CalendarFile = (Join-Path $env:USERPROFILE ".anduril-secrets\calendars.json"),
    [switch]$List,
    [switch]$Erase
)

$ErrorActionPreference = "Stop"
$MaxCalendars = 3

$commands = @()
if ($List) {
    $commands += , @("CALENDAR ?", "calendar 3 [^\r\n]*\r?\n")
} else {
    $calendars = @()
    if (-not $Erase) {
        if (-not (Test-Path $CalendarFile)) {
            throw "Calendar file not found: $CalendarFile"
        }
        # Windows PowerShell 5.1 emits a JSON array as one object: unroll it into its items.
        $calendars = @(Get-Content $CalendarFile -Raw -Encoding UTF8 | ConvertFrom-Json | ForEach-Object { $_ })
        if ($calendars.Count -lt 1 -or $calendars.Count -gt $MaxCalendars) {
            throw "The calendar file must hold 1 to $MaxCalendars calendars."
        }
    }
    for ($slot = 1; $slot -le $MaxCalendars; $slot++) {
        if ($slot -le $calendars.Count) {
            $calendar = $calendars[$slot - 1]
            $name = "$($calendar.name)".Trim()
            $color = "$($calendar.color)".Trim()
            $url = "$($calendar.url)".Trim()
            if ($color -notmatch '^#[0-9A-Fa-f]{6}$') {
                throw "Calendar $slot ($name): the color must be #RRGGBB."
            }
            if ($url -cnotmatch '^https://[A-Za-z0-9.-]+/[!-~]*$' -or $url.Length -gt 512) {
                throw "Calendar $slot ($name): the url must be an https address with a plain host and a path, of at most 512 characters."
            }
            $bytes = [System.Text.Encoding]::UTF8.GetByteCount($name)
            if ($bytes -lt 1 -or $bytes -gt 32) {
                throw "Calendar $slot ($name): the name must have 1 to 32 bytes."
            }
            $commands += , @("CALENDAR $slot $color $url $name", "calendar $slot saved")
        } else {
            $commands += , @("CALENDAR $slot -", "calendar $slot erased")
        }
    }
}

$serial = New-Object System.IO.Ports.SerialPort $Port, 115200
$serial.DtrEnable = $false
$serial.RtsEnable = $false
$serial.NewLine = "`n"
$serial.Encoding = [System.Text.Encoding]::UTF8
$serial.Open()
try {
    Start-Sleep -Milliseconds 200
    $null = $serial.ReadExisting()
    $serial.WriteLine("")
    foreach ($command in $commands) {
        $line, $expected = $command
        $serial.WriteLine($line)
        $deadline = (Get-Date).AddSeconds(5)
        $received = ""
        $answered = $false
        while ((Get-Date) -lt $deadline) {
            $received += $serial.ReadExisting()
            if ($received -match "calendar rejected[^\r\n]*") {
                throw "The belly refused it: $($Matches[0])"
            }
            if ($received -match $expected) {
                $answered = $true
                break
            }
            Start-Sleep -Milliseconds 100
        }
        if (-not $answered) {
            throw "No answer from the belly on $Port. Is it running this firmware, and is the port free?"
        }
        if ($List) {
            ($received -split "`r?`n") | Where-Object { $_ -match '^calendar \d' } | Write-Output
        } else {
            Write-Output "The belly answered: $expected."
        }
    }
} finally {
    $serial.Close()
}
