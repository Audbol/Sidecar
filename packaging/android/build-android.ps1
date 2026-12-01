# Builds Sidecar for Android tablets (experimental) and packages a signed APK.
#
#   powershell -File packaging/android/build-android.ps1 [-Version 0.3.2-test.3] [-Abi arm64-v8a,x86_64] [-OutDir dist]
#
# Writes <OutDir>/Sidecar-<Version>-Android.apk with a library for each ABI: arm64-v8a for
# tablets, x86_64 for the emulator on a PC.
#
# Needs, on Windows:
#   - Visual Studio with C++ (JUCE builds its juceaide tool for the PC while configuring);
#   - Rust with the Android targets: rustup target add aarch64-linux-android x86_64-linux-android;
#   - the Android SDK (ANDROID_HOME) with an NDK, a platform and build-tools;
#   - a JDK 17 or newer (JAVA_HOME).
# There's no Gradle: the SDK's own tools (javac, d8, aapt2, zipalign, apksigner) make the APK.
# It's signed with the Android debug key (made if missing), for installing with adb, not for
# a store.
param(
    [string] $Version = '',
    [string[]] $Abi = @('arm64-v8a', 'x86_64'),
    [string] $OutDir = 'dist',
    [string] $BuildRoot = 'build-android',
    [string] $Sdk = '',
    [string] $JuceDir = '',
    [int] $MinSdk = 29,
    [int] $TargetSdk = 34,
    [switch] $Lto,
    [switch] $SkipNative,
    # Lets `adb shell run-as` and debuggerd reach the app (for finding hangs); not for players.
    [switch] $Debuggable
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
function Resolve-FromRoot([string] $p) {
    if ([System.IO.Path]::IsPathRooted($p)) { return $p }
    return (Join-Path $root $p)
}
function Get-Newest([string] $dir, [string] $filter) {
    if (-not (Test-Path $dir)) { return $null }
    $d = Get-ChildItem $dir -Directory -Filter $filter |
        Sort-Object {
            $v = ($_.Name -replace '^android-', '') -replace '[^0-9.].*$', ''
            if ($v -notmatch '\.') { $v += '.0' }   # [version] wants at least two parts
            [version] $v
        } |
        Select-Object -Last 1
    if ($d) { return $d.FullName }
    return $null
}
function Invoke-Checked([string] $what, [scriptblock] $block) {
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" }
}

$BuildRoot = Resolve-FromRoot $BuildRoot
$OutDir = Resolve-FromRoot $OutDir

#-------------------------------------------------------------------------------
# Version: the release tag's form, or CMakeLists.txt's default.
#-------------------------------------------------------------------------------
if (-not $Version) {
    $m = Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'set\(LIVEDAW_DEFAULT_VERSION\s+([0-9.]+)\)'
    $Version = $m.Matches[0].Groups[1].Value
}
$Version = $Version -replace '^[vV]', ''
if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)(?:-[A-Za-z]+\.?(\d+))?') { throw "version '$Version' is not MAJOR.MINOR.PATCH[-suffix.N]" }
# Android's versionCode must grow: MMmmpp then the pre-release number (99 for a release).
$pre = 99
if ($Matches[4]) { $pre = [int] $Matches[4] }
$versionCode = (([int] $Matches[1] * 100 + [int] $Matches[2]) * 100 + [int] $Matches[3]) * 100 + $pre

#-------------------------------------------------------------------------------
# Tools
#-------------------------------------------------------------------------------
if (-not $Sdk) {
    foreach ($c in $env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "$env:LOCALAPPDATA\Android\Sdk", "$env:USERPROFILE\Android\Sdk") {
        if ($c -and (Test-Path $c)) { $Sdk = $c; break }
    }
}
if (-not $Sdk) { throw 'no Android SDK: set ANDROID_HOME or pass -Sdk' }
$ndk = Get-Newest (Join-Path $Sdk 'ndk') '*'
$platform = Get-Newest (Join-Path $Sdk 'platforms') 'android-*'
$buildTools = Get-Newest (Join-Path $Sdk 'build-tools') '*'
if (-not $ndk) { throw "no NDK in $Sdk\ndk (sdkmanager `"ndk;<version>`")" }
if (-not $platform) { throw "no platform in $Sdk\platforms (sdkmanager `"platforms;android-36`")" }
if (-not $buildTools) { throw "no build-tools in $Sdk\build-tools (sdkmanager `"build-tools;36.1.0`")" }
$androidJar = Join-Path $platform 'android.jar'
$strip = Join-Path $ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe'
if (-not (Test-Path $strip)) { throw "no llvm-strip in $ndk" }

$jdk = $env:JAVA_HOME
if (-not $jdk -or -not (Test-Path (Join-Path $jdk 'bin\javac.exe'))) {
    $jdk = $null
    foreach ($c in (Get-ChildItem "$env:USERPROFILE\Android\jdk" -Directory -ErrorAction SilentlyContinue), (Get-Item 'C:\Program Files\Android\Android Studio\jbr' -ErrorAction SilentlyContinue)) {
        if ($c -and (Test-Path (Join-Path $c.FullName 'bin\javac.exe'))) { $jdk = $c.FullName; break }
    }
}
if (-not $jdk) { throw 'no JDK: set JAVA_HOME to a JDK 17 or newer' }
# d8 and apksigner start "java" from PATH.
$env:JAVA_HOME = $jdk
$env:PATH = "$jdk\bin;$env:PATH"

Write-Host "Sidecar $Version (versionCode $versionCode) for $($Abi -join ', ')"
Write-Host "NDK $ndk; $(Split-Path -Leaf $platform); build-tools $(Split-Path -Leaf $buildTools); JDK $jdk"

#-------------------------------------------------------------------------------
# The native library for each ABI (CMake + the NDK; Corrosion builds the Rust engine)
#-------------------------------------------------------------------------------
function Get-BuildDir([string] $a) { return (Join-Path $BuildRoot $a) }

if (-not $SkipNative) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw 'no Visual Studio (vswhere.exe): JUCE needs a PC compiler for juceaide' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path $vcvars)) { throw "no vcvars64.bat in $vs" }
    $cargoBin = Join-Path $env:USERPROFILE '.cargo\bin'
    if (Test-Path $cargoBin) { $env:PATH = "$cargoBin;$env:PATH" }

    foreach ($a in $Abi) {
        $bdir = Get-BuildDir $a
        $ltoSetting = 'OFF'   # (PowerShell names ignore case: not $lto, which is -Lto)
        if ($Lto) { $ltoSetting = 'ON' }
        $cmakeArgs = @('-S', $root, '-B', $bdir, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                       "-DCMAKE_TOOLCHAIN_FILE=$ndk\build\cmake\android.toolchain.cmake",
                       "-DANDROID_ABI=$a", "-DANDROID_PLATFORM=android-$MinSdk",
                       '-DLIVEDAW_BUILD_TESTS=OFF', "-DLIVEDAW_LTO=$ltoSetting", "-DLIVEDAW_VERSION=$Version")
        if ($JuceDir) { $cmakeArgs += "-DLIVEDAW_JUCE_DIR=$(Resolve-FromRoot $JuceDir)" }
        $quoted = ($cmakeArgs | ForEach-Object { '"' + $_ + '"' }) -join ' '
        Write-Host "== ${a}: configure and build"
        Invoke-Checked "building for $a" {
            # One cmd line, so no %PATH% in it: cmd would expand that before vcvars runs.
            cmd /c "call `"$vcvars`" >nul 2>nul && cmake $quoted && cmake --build `"$bdir`" --target LiveDAW"
        }
    }
}

#-------------------------------------------------------------------------------
# The APK
#-------------------------------------------------------------------------------
$libs = @{}
foreach ($a in $Abi) {
    $so = Get-ChildItem (Get-BuildDir $a) -Recurse -Filter 'libjuce_jni.so' -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $so) { throw "no libjuce_jni.so for $a in $(Get-BuildDir $a)" }
    $libs[$a] = $so.FullName
}

if (-not $JuceDir) { $JuceDir = Join-Path (Get-BuildDir $Abi[0]) '_deps/juce-src' }
$modules = Join-Path (Resolve-FromRoot $JuceDir) 'modules'
if (-not (Test-Path $modules)) { throw "no JUCE modules at $modules (pass -JuceDir)" }

New-Item -ItemType Directory -Force $OutDir | Out-Null
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("sidecar-apk-" + [guid]::NewGuid())
New-Item -ItemType Directory -Force $stage | Out-Null
try {
    # JUCE's Java classes: the application, the activity and the bridge that loads the library;
    # then Sidecar's own (the USB audio driver's Android side).
    $javaDirs = @('juce_core/native/javacore/init', 'juce_core/native/javacore/app', 'juce_gui_basics/native/javaopt/app' |
        ForEach-Object { Join-Path $modules $_ }) + (Join-Path $PSScriptRoot 'java')
    $javaFiles = Get-ChildItem $javaDirs -Recurse -Filter '*.java' | ForEach-Object { $_.FullName }
    $classes = Join-Path $stage 'classes'
    New-Item -ItemType Directory -Force $classes | Out-Null
    Invoke-Checked 'javac' { & "$jdk\bin\javac.exe" --release 11 -nowarn -classpath $androidJar -d $classes $javaFiles }
    $classesJar = Join-Path $stage 'classes.jar'
    Invoke-Checked 'jar' { & "$jdk\bin\jar.exe" cf $classesJar -C $classes . }
    $dex = Join-Path $stage 'dex'
    New-Item -ItemType Directory -Force $dex | Out-Null
    Invoke-Checked 'd8' { & "$buildTools\d8.bat" --release --min-api $MinSdk --lib $androidJar --output $dex $classesJar }

    # Resources: the launcher icon. Assets: the licences.
    $mipmap = Join-Path $stage 'res/mipmap-xxxhdpi'
    New-Item -ItemType Directory -Force $mipmap | Out-Null
    Copy-Item (Join-Path $root 'resources/icon/sidecar-256.png') (Join-Path $mipmap 'ic_launcher.png')
    $assets = Join-Path $stage 'assets'
    New-Item -ItemType Directory -Force $assets | Out-Null
    foreach ($f in 'LICENSE', 'THIRD_PARTY_NOTICES.md') {
        $src = Join-Path $root $f
        if (Test-Path $src) { Copy-Item $src $assets }
    }
    Copy-Item (Join-Path $root 'resources/fonts/OFL.txt') (Join-Path $assets 'FONT-LICENSE.txt')

    $resZip = Join-Path $stage 'res.zip'
    Invoke-Checked 'aapt2 compile' { & "$buildTools\aapt2.exe" compile --dir (Join-Path $stage 'res') -o $resZip }
    $unsigned = Join-Path $stage 'unsigned.apk'
    $debugFlag = @()
    if ($Debuggable) { $debugFlag = @('--debug-mode') }
    Invoke-Checked 'aapt2 link' {
        & "$buildTools\aapt2.exe" link -o $unsigned -I $androidJar --manifest (Join-Path $PSScriptRoot 'AndroidManifest.xml') `
            --min-sdk-version $MinSdk --target-sdk-version $TargetSdk `
            --version-code $versionCode --version-name $Version -A $assets $resZip @debugFlag
    }

    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::Open($unsigned, 'Update')
    try {
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $dex 'classes.dex'), 'classes.dex', 'Optimal') | Out-Null
        foreach ($a in $Abi) {
            # Without its debug information (the build keeps it for crash reports).
            $stripped = Join-Path $stage "libjuce_jni-$a.so"
            Invoke-Checked "llvm-strip ($a)" { & $strip --strip-unneeded -o $stripped $libs[$a] }
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $stripped, "lib/$a/libjuce_jni.so", 'Optimal') | Out-Null
        }
    } finally { $zip.Dispose() }

    $aligned = Join-Path $stage 'aligned.apk'
    Invoke-Checked 'zipalign' { & "$buildTools\zipalign.exe" -f 4 $unsigned $aligned }

    $keystore = Join-Path $env:USERPROFILE '.android\debug.keystore'
    if (-not (Test-Path $keystore)) {
        New-Item -ItemType Directory -Force (Split-Path $keystore) | Out-Null
        # Android's standard debug key (the same one Android Studio makes).
        Invoke-Checked 'keytool' {
            & "$jdk\bin\keytool.exe" -genkeypair -keystore $keystore -storepass android -keypass android `
                -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=Android Debug,O=Android,C=US'
        }
    }
    $apk = Join-Path $OutDir "Sidecar-$Version-Android.apk"
    Invoke-Checked 'apksigner' {
        # No v4 signature: it's a separate .idsig file, only for incremental installs.
        & "$buildTools\apksigner.bat" sign --ks $keystore --ks-pass pass:android --key-pass pass:android `
            --v4-signing-enabled false --out $apk $aligned
    }
    Write-Host "Wrote $apk ($([math]::Round((Get-Item $apk).Length / 1MB, 1)) MB)"
}
finally {
    Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
}
