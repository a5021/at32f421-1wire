# Helpers for bench.ps1, kept separate so they can be tested with a fake port.
# A port here is any object with IsOpen, Write(string) and ReadExisting() -> string.

function Wait-BenchPrompt {
    param(
        $Port,
        [System.Text.StringBuilder]$Startup,
        [int]$TimeoutSec = 120,
        [int]$PollMs = 300
    )

    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $Port.Write([char]3)
        Start-Sleep -Milliseconds $PollMs
        $c = $Port.ReadExisting()
        if ($c) { [void]$Startup.Append($c) }
        $t = $Startup.ToString()
        # "ready" is printed once after the boot suite; "^C" is echoed by the
        # line editor, which only runs at the prompt. Both mean it is safe to send.
        if ($t -match "ready: \? for commands" -or $t -match '\^C') { return $true }
    }
    return $false
}

function Wait-BenchResult {
    param(
        $Port,
        [System.Text.StringBuilder]$Buffer,
        [int]$ResumeAt,
        [datetime]$Deadline,
        [int]$PollMs = 300
    )

    while ((Get-Date) -lt $Deadline) {
        Start-Sleep -Milliseconds $PollMs
        if (-not $Port.IsOpen) { return $false }
        try { $c = $Port.ReadExisting() } catch { return $false }
        if (-not $c) { continue }
        [void]$Buffer.Append($c)
        # Only output received after the command counts: the boot suite's
        # RESULT is already in the buffer and must not end the wait.
        $post = $Buffer.ToString($ResumeAt, $Buffer.Length - $ResumeAt)
        if ($post -match "RESULT:") { return $true }
        # An aborted query (sweep, repeat) returns to the prompt without RESULT.
        # lineedit_redraw writes "\r> " followed by an erase-to-end sequence.
        if ($post -match "\r> ") { return $true }
        if ($post -match "sweep " -and $c -match "kHz") {
            # a full sweep is 9 points; the last one is 400 kHz with an 8-byte block
            if ($post -match "400 kHz 0x80 x8") {
                Start-Sleep -Milliseconds 400
                [void]$Buffer.Append($Port.ReadExisting())
                return $true
            }
        }
    }
    return $false
}
