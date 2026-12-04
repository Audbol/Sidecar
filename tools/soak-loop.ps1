# Soak tests back to back, all day (tools/soak.ps1 does one). Each round runs -Parallel soak
# tests at once for -Hours, rotating through the consoles (each run also switches consoles and
# records now and then; the last of a round clicks the screens too), then adds a line per run
# to soak-history.txt in %TEMP%\SidecarSoak and deletes results older than -KeepDays.
#
#   powershell -File tools\soak-loop.ps1                 # the build that is there
#   powershell -File tools\soak-loop.ps1 -Update         # git pull and build before each round
#
# Sidecar's windows need the logged-in user's desktop: on a server, start this from a scheduled
# task set to run only when that user is logged on (at logon, to carry on after a restart). To
# stop after the round that is running, create %TEMP%\SidecarSoak\STOP.
param(
    [int]$Parallel = 4,
    [double]$Hours = 8,
    [switch]$Update,
    [string]$Branch = '',
    [int]$KeepDays = 14,
    [int]$UiActionsPerMinute = 6,
    [string]$Config = 'Release'
)

$root = Split-Path -Parent $PSScriptRoot
$results = Join-Path $env:TEMP 'SidecarSoak'
New-Item -ItemType Directory -Force $results | Out-Null
$history = Join-Path $results 'soak-history.txt'
$stopFile = Join-Path $results 'STOP'
$roundFile = Join-Path $results 'round.txt'
$consoles = @('wing', 'x32', 'dlive', 'universal', 'sq5', '01v', 'promix', '02r', 'dm2000', 'pro2', 'xenyx1202')

function Write-History([string]$line) { "$(Get-Date -Format 'yyyy-MM-dd HH:mm') $line" | Add-Content -Encoding utf8 $history }

function Update-Build {
    $log = Join-Path $results 'build.log'
    "=== $(Get-Date -Format s)" | Set-Content -Encoding utf8 $log
    $pull = if ($Branch) { git -C $root pull --ff-only origin $Branch 2>&1 } else { git -C $root pull --ff-only 2>&1 }
    $pull | Out-File -Append -Encoding utf8 $log
    if ($LASTEXITCODE -ne 0) { return "git pull failed (build.log)" }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -property installationPath
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    & $cmake --build (Join-Path $root 'build') --config $Config --target SidecarMonkey --parallel 2>&1 | Out-File -Append -Encoding utf8 $log
    if ($LASTEXITCODE -ne 0) { return "build failed (build.log)" }
    return $null
}

$round = 0
if (Test-Path $roundFile) { $round = [int](Get-Content $roundFile) }
Write-History "loop started: $Parallel at a time, $Hours h each$(if ($Update) { ', building before each round' })"

while (-not (Test-Path $stopFile)) {
    $commit = ''
    if ($Update) {
        $failed = Update-Build
        if ($failed) { Write-History "round $round not run: $failed; trying again in an hour"; Start-Sleep -Seconds 3600; continue }
        $commit = ' at ' + (git -C $root rev-parse --short HEAD)
    }

    $runs = @()
    for ($i = 0; $i -lt $Parallel; $i++) {
        $console = $consoles[($round * $Parallel + $i) % $consoles.Count]
        $ui = if ($i -eq $Parallel - 1) { $UiActionsPerMinute } else { 0 }
        $out = Join-Path $results "round-$round-$i.txt"
        $p = Start-Process powershell -PassThru -RedirectStandardOutput $out -ArgumentList @(
            '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$root\tools\soak.ps1`"",
            '-Hours', "$Hours", '-Console', $console, '-UiActionsPerMinute', "$ui", '-Config', $Config)
        $runs += [pscustomobject]@{ Process = $p; Console = $console; Ui = $ui; Out = $out }
        Start-Sleep -Seconds 5   # a seed and a folder of its own
    }
    Write-History "round $round started$commit`: $(($runs | ForEach-Object { $_.Console + $(if ($_.Ui) { ' (clicks)' } else { '' }) }) -join ', ')"
    $runs | ForEach-Object { $_.Process.WaitForExit() }

    foreach ($r in $runs) {
        $text = Get-Content $r.Out -ErrorAction SilentlyContinue
        $folder = ($text | Select-String 'Results: (.+)$' | Select-Object -First 1).Matches.Groups[1].Value
        $verdict = ($text | Select-String '^Soak test (.+)\. Folder' | Select-Object -First 1).Matches.Groups[1].Value
        $faults = @()
        $report = if ($folder) { Join-Path $folder 'soak-report.txt' } else { '' }
        if ($report -and (Test-Path $report)) {
            $faults = Get-Content $report | Where-Object { $_ -match '^\s+\d\d:\d\d:\d\d ' } | ForEach-Object { $_.Trim() }
        }
        $line = "  $($r.Console): $(if ($verdict) { $verdict } else { 'NO RESULT' })"
        if ($faults.Count -gt 0) { $line += " - " + (($faults | Select-Object -First 3) -join ' | ') + $(if ($faults.Count -gt 3) { " (+$($faults.Count - 3) more)" } else { '' }) }
        Write-History "$line [$(Split-Path -Leaf $folder)]"
        Remove-Item $r.Out -ErrorAction SilentlyContinue
    }

    $round++
    $round | Set-Content $roundFile
    Get-ChildItem $results -Directory | Where-Object { $_.LastWriteTime -lt (Get-Date).AddDays(-$KeepDays) } | Remove-Item -Recurse -Force
}
Remove-Item $stopFile -ErrorAction SilentlyContinue
Write-History "loop stopped (STOP file)"
