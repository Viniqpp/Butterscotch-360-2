# Boots every game in dist\butterscotch\games in Xenia without a save, mashes A through
# the title and intro, and fails a game whose log shows an error, crash or hang, or that
# never leaves its first rooms. Catches regressions before anything goes to the console.
#
#   .\tools\xdk\smoke_test.ps1              all games, 60 s each
#   .\tools\xdk\smoke_test.ps1 -Only ch2    data.win paths matching "ch2"... e.g. chapter2
param([int]$Seconds = 60, [string]$Only = "")
$root = Resolve-Path "$PSScriptRoot\..\.."
$games = Join-Path $root "dist\butterscotch\games"
$wins = Get-ChildItem $games -Recurse -Filter data.win |
    Where-Object { $_.FullName -notmatch '\\backup\\' -and (-not $Only -or $_.FullName -match $Only) }
# A for 4 steps every 30 steps, from step 300 on (INPUT.TXT: "start length BUTTON").
$presses = (10..400 | ForEach-Object { "$($_ * 30) 4 A" }) -join ";"
$bad = "Unknown function|not implemented|FATAL|CRASH|HANG|Access Violation|could not decode|upload failed"
$results = foreach ($w in $wins) {
    $rel = $w.FullName.Substring($games.Length - "games".Length).TrimStart('\')
    $name = "smoke_" + (($rel -replace '[\\/]', '_') -replace '\.win$', '')
    & "$PSScriptRoot\xenia_test.ps1" -Boot $rel -Seconds $Seconds -Name $name -Presses $presses | Out-Null
    $log = Get-Content (Join-Path $root "build-xbox360-xdk\tests\$name.log") -ErrorAction SilentlyContinue
    $errors = @($log | Select-String $bad -CaseSensitive | ForEach-Object { ($_.Line -replace '^.*DbgPrint\) ', '').Trim() } | Select-Object -Unique)
    $rooms = @($log | Select-String "Room changed" | ForEach-Object { ($_.Line -replace '^.*-> ', '') -replace ' \(room \d+\)', '' })
    $last = $log | Select-String "BS perf" | Select-Object -Last 1
    $steps = if ($last -and $last.Line -match 'steps=(\d+)') { [int]$Matches[1] } else { 0 }
    # A chapter select passes by handing over to a chapter (game_change) instead of changing rooms.
    $switched = [bool]($log | Select-String "game_change\(" -CaseSensitive)
    $ok = $errors.Count -eq 0 -and $steps -gt 0 -and ($rooms.Count -ge 2 -or $switched)
    # Not a failure: a page that does not fit is skipped for ~0.5 s and retried compressed.
    $texMiss = @($log | Select-String "no room for texture" -CaseSensitive).Count
    [pscustomobject]@{ Game = $rel; Result = $(if ($ok) { "ok" } else { "FAIL" }); Steps = $steps; TexMiss = $texMiss
                       Rooms = $rooms.Count; LastRoom = $(if ($rooms) { $rooms[-1] } else { "-" }); Errors = ($errors | Select-Object -First 3) -join " | " }
}
$results | Format-Table -AutoSize -Wrap
if ($results | Where-Object Result -ne "ok") { exit 1 }
