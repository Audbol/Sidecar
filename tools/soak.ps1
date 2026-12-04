# The soak test: Sidecar running a show for hours on the virtual audio device, with an
# engineer adjusting the mix, while it watches for crashes, dropouts, leaks, slowdowns and
# state that drifts (tests/MonkeySoak.h). Build SidecarMonkey first (Release):
#
#   cmake --build build --config Release --target SidecarMonkey
#
# then, for example:
#
#   powershell -File tools\soak.ps1 -Hours 8
#   powershell -File tools\soak.ps1 -Hours 2 -Console x32 -UiActionsPerMinute 6
#
# It opens Sidecar's window (leave it be; minimising is fine) and keeps the PC from sleeping
# while it runs. The report, the log and soak.csv (memory, handles and block times every
# 30 s) go to a new folder under %TEMP%\SidecarSoak, which the script prints at the end.
param(
    [double]$Hours = 8,
    [ValidateSet('wing', 'universal', 'x32', 'promix', '02r', 'sq5', '01v', 'dlive', 'dm2000', 'pro2', 'xenyx1202')]
    [string]$Console = 'wing',
    [double]$ReferenceMinutes = 20,
    [int]$UiActionsPerMinute = 0,
    [int]$Seed = 0,
    [int]$Buffer = 128,
    [double]$Pace = 1,       # 10: scenes, saves and input events ten times as often (a quick try)
    [switch]$SelfTest,       # one input's reference tone turned down: every reference check must report it
    [switch]$NoSwitch,       # stays on -Console (it switches to other consoles now and then otherwise)
    [switch]$NoRecording,    # doesn't record (it records every channel now and then otherwise)
    [ValidateSet('switch', 'record', 'playback', 'fx', 'routing', 'device')]
    [string[]]$Without = @(), # leaves these out: -Without device,fx
    [string]$Config = 'Release'
)

$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "build\SidecarMonkey_artefacts\$Config\SidecarMonkey.exe"
if (-not (Test-Path $exe)) {
    Write-Error "SidecarMonkey isn't built ($exe). Build it first: cmake --build build --config $Config --target SidecarMonkey"
    exit 2
}
if ($Seed -eq 0) { $Seed = Get-Random -Minimum 1 -Maximum 1000000 }
$home_ = Join-Path $env:TEMP ("SidecarSoak\" + (Get-Date -Format 'yyyy-MM-dd_HHmm') + "-$Console-$Seed")
New-Item -ItemType Directory -Force $home_ | Out-Null

$arguments = @('--soak', '--hours', "$Hours", '--interface', $Console, '--reference-minutes', "$ReferenceMinutes",
               '--seed', "$Seed", '--buffer', "$Buffer", '--home', "`"$home_`"")
if ($UiActionsPerMinute -gt 0) { $arguments += @('--soak-ui', "$UiActionsPerMinute") }
if ($Pace -gt 1) { $arguments += @('--soak-pace', "$Pace") }
if ($SelfTest) { $arguments += '--soak-selftest' }
if ($NoSwitch) { $arguments += '--soak-no-switch' }
if ($NoRecording) { $arguments += '--soak-no-record' }
foreach ($w in $Without) { $arguments += "--soak-no-$w" }

Write-Host "Soak test: $Hours h on the $Console, seed $Seed. Results: $home_"
Write-Host "(Started $(Get-Date -Format 'HH:mm'); it ends about $((Get-Date).AddHours($Hours).ToString('HH:mm ddd')).)"
$p = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru

$report = Join-Path $home_ 'soak-report.txt'
Write-Host ""
if (Test-Path $report) { Get-Content $report | Write-Host }
else { Write-Host "No report: the run ended early. The end of its log:"; Get-Content (Join-Path $home_ 'monkey.log') -Tail 40 | Write-Host }
Write-Host ""
$verdict = switch ($p.ExitCode) { 0 { 'PASSED' } 1 { 'FAULTS FOUND (see the report)' } 3 { 'CRASHED (the log has the stack)' } default { "ENDED WITH CODE $($p.ExitCode)" } }
Write-Host "Soak test $verdict. Folder: $home_"
exit $p.ExitCode
