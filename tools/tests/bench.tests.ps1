#requires -Version 5
# Fake-port tests for tools/benchlib.ps1 (no serial hardware needed).
# Run: powershell -NoProfile -ExecutionPolicy Bypass -File tools/tests/bench.tests.ps1

. (Join-Path $PSScriptRoot '..\benchlib.ps1')

class FakePort {
    $Chunks
    $Written
    $IsOpen

    FakePort([string[]]$chunks) {
        $this.Chunks = New-Object System.Collections.Queue
        foreach ($c in $chunks) { $this.Chunks.Enqueue($c) }
        $this.Written = New-Object System.Text.StringBuilder
        $this.IsOpen = $true
    }

    [void] Write([string]$s) { [void]$this.Written.Append($s) }

    [string] ReadExisting() {
        if ($this.Chunks.Count -eq 0) { return "" }
        return [string]$this.Chunks.Dequeue()
    }
}

$script:failures = 0
function Check([string]$name, [bool]$ok) {
    if ($ok) {
        Write-Host "PASS $name"
    } else {
        Write-Host "FAIL $name"
        $script:failures++
    }
}

# A cold boot runs the full suite before the prompt; its RESULT must be
# consumed, not treated as the command result.
$startup = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@(
    "[abort requested]`n",
    "SUMMARY: 42/42 passed, 0 failed (aborted)`nRESULT: FAIL first suite 0`nready: ? for commands`n"))
Check "cold boot returns to the prompt" (Wait-BenchPrompt -Port $port -Startup $startup -TimeoutSec 2 -PollMs 10)
Check "boot RESULT is captured in startup" ($startup.ToString() -match "RESULT: FAIL first suite 0")

# The boot-suite RESULT is already in the buffer when the command is sent.
# Command output alone must not be mistaken for a finished run.
$startup = New-Object System.Text.StringBuilder
[void]$startup.Append("RESULT: FAIL first suite 0`nready: ? for commands`n")
$buf = New-Object System.Text.StringBuilder
[void]$buf.Append($startup.ToString())
$resumeAt = $buf.Length
$port = [FakePort]::new(@("T01 probe 0x42 PASS - ack`n"))
$done = Wait-BenchResult -Port $port -Buffer $buf -ResumeAt $resumeAt `
    -Deadline (Get-Date).AddMilliseconds(400) -PollMs 10
Check "boot RESULT does not end the command wait" (-not $done)
Check "command output is still collected" ($buf.ToString() -match "T01 probe 0x42")

# A RESULT received after the command ends the wait.
$buf = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@(
    "T01 probe 0x42 PASS - ack`n",
    "SUMMARY: 50/50 passed, 0 failed`nRESULT: PASS`n"))
$done = Wait-BenchResult -Port $port -Buffer $buf -ResumeAt 0 `
    -Deadline (Get-Date).AddSeconds(2) -PollMs 10
Check "command RESULT ends the wait" $done

# The line editor echoes ^C only at the prompt, so it is a valid prompt signal.
$startup = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@("^C`n"))
Check "line editor echo counts as the prompt" (Wait-BenchPrompt -Port $port -Startup $startup -TimeoutSec 1 -PollMs 10)

# No prompt at all must fail instead of sending the command blindly.
$startup = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@())
Check "prompt timeout returns false" (-not (Wait-BenchPrompt -Port $port -Startup $startup -TimeoutSec 0 -PollMs 10))

# A sweep has no RESULT; it ends after the last point (400 kHz, 8-byte block).
$buf = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@("sweep 2000 reads/point`n", "100 kHz 0x80 x8: 2000 ok 0 wbad 0 rbad 0 diff`n"))
Check "sweep does not end at 100 kHz" (-not (Wait-BenchResult -Port $port -Buffer $buf -ResumeAt 0 `
    -Deadline (Get-Date).AddMilliseconds(300) -PollMs 10))
$buf = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@("sweep 2000 reads/point`n", "400 kHz 0x80 x8: 2000 ok 0 wbad 0 rbad 0 diff`n"))
Check "sweep ends after the last point" (Wait-BenchResult -Port $port -Buffer $buf -ResumeAt 0 `
    -Deadline (Get-Date).AddSeconds(2) -PollMs 10)

# An aborted sweep returns to the "> " prompt without a final point.
$buf = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@("sweep 2000 reads/point`n", ("`r> " + [char]27 + "[K")))
Check "prompt return ends the wait" (Wait-BenchResult -Port $port -Buffer $buf -ResumeAt 0 `
    -Deadline (Get-Date).AddSeconds(2) -PollMs 10)

# A port that closes mid-run must not hang the wait.
$buf = New-Object System.Text.StringBuilder
$port = [FakePort]::new(@())
$port.IsOpen = $false
Check "closed port stops the wait" (-not (Wait-BenchResult -Port $port -Buffer $buf -ResumeAt 0 `
    -Deadline (Get-Date).AddSeconds(2) -PollMs 10))

if ($script:failures -ne 0) {
    Write-Host "$($script:failures) bench test(s) failed"
    exit 1
}
Write-Host "all bench tests passed"
