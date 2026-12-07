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
    [string]$Config = 'Release',
    [double]$StallMinutes = 20   # a run whose log is silent this long is frozen: dumped and stopped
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
$p = Start-Process -FilePath $exe -ArgumentList $arguments -PassThru
$null = $p.Handle   # keeps the exit code readable once it ends

# A run whose log stops for StallMinutes is frozen (once, all four on the soak server hung in
# the system's Direct3D after a graphics driver event): it gets a small dump with every
# thread's stack (stall.dmp) and is stopped, so a soak loop goes on to its next round.
$log = Join-Path $home_ 'monkey.log'
$stalled = $false
while (-not $p.WaitForExit(60000)) {
    $last = if (Test-Path $log) { (Get-Item $log).LastWriteTime } else { $p.StartTime }
    if (((Get-Date) - $last).TotalMinutes -lt $StallMinutes) { continue }
    $stalled = $true
    try {
        Add-Type -ErrorAction Stop -TypeDefinition @'
using System; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class SoakDump {
    [DllImport("dbghelp.dll", SetLastError = true)]
    public static extern bool MiniDumpWriteDump(IntPtr process, uint pid, SafeFileHandle file, uint type, IntPtr e, IntPtr u, IntPtr c);
}
'@
        $fs = [IO.File]::Create((Join-Path $home_ 'stall.dmp'))
        $null = [SoakDump]::MiniDumpWriteDump($p.Handle, [uint32]$p.Id, $fs.SafeFileHandle, 0x1024, [IntPtr]::Zero, [IntPtr]::Zero, [IntPtr]::Zero)
        $fs.Close()
    } catch { }
    Get-CimInstance Win32_Process -Filter "ParentProcessId = $($p.Id)" | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    $p.WaitForExit()
    "$(Get-Date -Format 'HH:mm:ss') SOAK STALLED: the log stopped at $($last.ToString('HH:mm:ss')); stopped after $StallMinutes min (stall.dmp)" |
        Add-Content -Encoding utf8 $log
    break
}

$report = Join-Path $home_ 'soak-report.txt'
Write-Host ""
if (Test-Path $report) { Get-Content $report | Write-Host }
else { Write-Host "No report: the run ended early. The end of its log:"; Get-Content (Join-Path $home_ 'monkey.log') -Tail 40 | Write-Host }
Write-Host ""
$verdict = if ($stalled) { "STALLED (no log for $StallMinutes min; stall.dmp has the stacks)" } else { switch ($p.ExitCode) { 0 { 'PASSED' } 1 { 'FAULTS FOUND (see the report)' } 3 { 'CRASHED (the log has the stack)' } default { "ENDED WITH CODE $($p.ExitCode)" } } }
Write-Host "Soak test $verdict. Folder: $home_"
exit $(if ($stalled) { 4 } else { $p.ExitCode })
