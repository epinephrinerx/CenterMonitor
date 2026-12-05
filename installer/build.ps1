param()
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 7) { throw 'PowerShell 7 or newer is required.' }

function Invoke-Step([string]$Name, [scriptblock]$Action) {
    Write-Host "==> $Name"
    try { & $Action }
    catch { throw "Build failed during '$Name': $($_.Exception.Message)" }
}

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with code $LASTEXITCODE" }
}

$repo = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid installer/VERSION: $version" }
$missingTools = [System.Collections.Generic.List[string]]::new()
$pioCommand = Get-Command pio -CommandType Application -ErrorAction SilentlyContinue |
    Where-Object { $_.Source -notlike '*\WindowsApps\*' } | Select-Object -First 1
$pio = if ($pioCommand) { $pioCommand.Source } else { $null }
if (-not $pio) {
    $pioRoots = @($env:PLATFORMIO_CORE_DIR, (Join-Path $HOME '.platformio'))
    foreach ($root in $pioRoots) {
        if (-not $root) { continue }
        $candidate = Join-Path $root 'penv\Scripts\pio.exe'
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $pio = $candidate
            break
        }
    }
}
if (-not $pio) {
    $missingTools.Add('PlatformIO (pio): not on PATH or in PLATFORMIO_CORE_DIR / HOME\.platformio\penv\Scripts.')
}

$pythonCommand = Get-Command python -CommandType Application -ErrorAction SilentlyContinue |
    Where-Object { $_.Source -notlike '*\WindowsApps\*' } | Select-Object -First 1
$python = if ($pythonCommand) { $pythonCommand.Source } else { $null }
if ($python) {
    try { $null = Invoke-Checked $python @('--version') }
    catch { $python = $null }
}
if (-not $python) {
    $missingTools.Add('Python (python): no working interpreter on PATH.')
    $missingTools.Add('PyInstaller: cannot check the module without a working Python interpreter.')
} else {
    try { $null = Invoke-Checked $python @('-m', 'PyInstaller', '--version') }
    catch {
        $missingTools.Add('PyInstaller: module unavailable in the selected Python; run python -m pip install pyinstaller.')
    }
    try { $null = Invoke-Checked $python @('-c', 'import esptool, serial, pystray, PIL, PyInstaller') }
    catch {
        $missingTools.Add('Python bridge dependencies: import esptool, serial, pystray, PIL, PyInstaller failed; install tools/bridge/requirements.txt in the selected Python.')
    }
}

$isccCommand = Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue |
    Where-Object { $_.Source -notlike '*\WindowsApps\*' } | Select-Object -First 1
$iscc = if ($isccCommand) { $isccCommand.Source } else { $null }
$programFilesX86 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
$isccCandidates = @(
    "$programFilesX86\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
if (-not $iscc) {
    foreach ($candidate in $isccCandidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { $iscc = $candidate; break }
    }
}
if (-not $iscc) {
    # Read known registrations only; cover per-user and both machine registry views.
    foreach ($registryBase in @('HKCU:\Software', 'HKLM:\Software', 'HKLM:\Software\WOW6432Node')) {
        $appPath = Get-ItemProperty -LiteralPath "$registryBase\Microsoft\Windows\CurrentVersion\App Paths\ISCC.exe" -ErrorAction SilentlyContinue
        $uninstall = Get-ItemProperty -LiteralPath "$registryBase\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1" -ErrorAction SilentlyContinue
        $registeredCandidates = @()
        if ($appPath.'(default)') { $registeredCandidates += $appPath.'(default)'.Trim('"') }
        if ($uninstall.InstallLocation) {
            $registeredCandidates += Join-Path $uninstall.InstallLocation 'ISCC.exe'
        }
        foreach ($candidate in $registeredCandidates) {
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { $iscc = $candidate; break }
        }
        if ($iscc) { break }
    }
}
if (-not $iscc) {
    $missingTools.Add('Inno Setup 6 (ISCC.exe): not on PATH, in standard/per-user install folders, or registered App Paths/uninstall locations.')
}
if ($missingTools.Count) {
    throw ("Missing required tools:" + [Environment]::NewLine + ' - ' + ($missingTools -join ([Environment]::NewLine + ' - ')))
}
$jobs = [Math]::Max(1, [Math]::Floor([Environment]::ProcessorCount * 3 / 4))
$fw = Join-Path $repo 'dist\firmware'
$vendor = Join-Path $PSScriptRoot 'vendor'
$zip = Join-Path $vendor 'com0com-3.0.0.0-i386-and-x64-signed.zip'
# SHA256 published on the SourceForge download page for this exact signed archive.
$Com0comZipSha256 = '6e5d4359865277430d4ae88c73fb7e648a0ed8e81aea5002478179cfcb0bb0e1'
if ($Com0comZipSha256 -notmatch '^[0-9a-fA-F]{64}$') { throw 'Set $Com0comZipSha256 to the verified com0com archive SHA256.' }
New-Item -ItemType Directory -Force -Path $fw, $vendor | Out-Null

Invoke-Step 'PlatformIO firmware build' {
    Push-Location $repo
    try { Invoke-Checked $pio @('run', '-e', 'cyd2usb', '-j', "$jobs") } finally { Pop-Location }
}
Invoke-Step 'Firmware staging and manifest' {
    $pioHome = if ($env:PLATFORMIO_CORE_DIR) { $env:PLATFORMIO_CORE_DIR } else { Join-Path $HOME '.platformio' }
    $src = Join-Path $repo '.pio\build\cyd2usb'
    $files = @{ 'bootloader.bin' = (Join-Path $src 'bootloader.bin'); 'partitions.bin' = (Join-Path $src 'partitions.bin'); 'firmware.bin' = (Join-Path $src 'firmware.bin'); 'boot_app0.bin' = (Join-Path $pioHome 'packages\framework-arduinoespressif32\tools\partitions\boot_app0.bin') }
    foreach ($name in $files.Keys) { if (-not (Test-Path -LiteralPath $files[$name])) { throw "Missing firmware artifact: $($files[$name])" }; Copy-Item -LiteralPath $files[$name] -Destination (Join-Path $fw $name) -Force }
    $offset = @{ 'bootloader.bin'='0x1000'; 'partitions.bin'='0x8000'; 'boot_app0.bin'='0xe000'; 'firmware.bin'='0x10000' }
    $parts = foreach ($name in @('bootloader.bin','partitions.bin','boot_app0.bin','firmware.bin')) { @{ offset=$offset[$name]; file=$name; sha256=(Get-FileHash (Join-Path $fw $name) -Algorithm SHA256).Hash.ToLowerInvariant() } }
    @{ version=$version; chip='esp32'; flash_mode='dio'; flash_freq='40m'; flash_size='4MB'; parts=@($parts) } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $fw 'manifest.json') -Encoding utf8
}
Invoke-Step 'PyInstaller bridge bundle' {
    $icon = Join-Path $repo 'assets\centermonitor.ico'
    if (-not (Test-Path -LiteralPath $icon)) { $icon = Join-Path $repo 'assets\sysmonitor.ico' }
    Push-Location $repo
    try {
        Invoke-Checked $python @(
            '-m', 'PyInstaller',
            '--noconfirm', '--clean', '--onedir', '--windowed', '--name', 'CenterMonitorBridge',
            '--paths', $repo, '--icon', $icon, '--contents-directory', '.',
            '--collect-data', 'esptool', '--hidden-import', 'pystray._win32',
            '--add-data', "$fw;firmware", '--specpath', 'installer',
            '--workpath', 'installer/build', 'installer/bridge_entry.py'
        )
    } finally { Pop-Location }
}
Invoke-Step 'Download and verify com0com' {
    if (-not (Test-Path -LiteralPath $zip)) {
        $downloadPath = Join-Path $vendor ('com0com-' + [Guid]::NewGuid().ToString('N') + '.download')
        try {
            Invoke-WebRequest -Uri 'https://downloads.sourceforge.net/project/com0com/com0com/3.0.0.0/com0com-3.0.0.0-i386-and-x64-signed.zip' -UserAgent 'Wget/1.21' -OutFile $downloadPath
            if ((Get-FileHash -LiteralPath $downloadPath -Algorithm SHA256).Hash -ne $Com0comZipSha256) {
                throw 'Downloaded com0com SHA256 mismatch'
            }
            Move-Item -LiteralPath $downloadPath -Destination $zip -Force
        } finally {
            if (Test-Path -LiteralPath $downloadPath) { Remove-Item -LiteralPath $downloadPath -Force }
        }
    }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $Com0comZipSha256) {
        Remove-Item -LiteralPath $zip -Force
        throw 'Cached com0com SHA256 mismatch; invalid archive removed'
    }
    Expand-Archive -LiteralPath $zip -DestinationPath (Join-Path $vendor 'com0com-extracted') -Force
}
Invoke-Step 'Inno Setup compile' {
    Push-Location $repo
    try { Invoke-Checked $iscc @("/DAppVersion=$version", (Join-Path $PSScriptRoot 'CenterMonitor.iss')) }
    finally { Pop-Location }
}
Write-Host "Created installer/Output/CenterMonitor-Setup-$version.exe"
