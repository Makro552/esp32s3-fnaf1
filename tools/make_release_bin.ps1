if (-not (Get-Command esptool.py -ErrorAction SilentlyContinue)) {
    $preferred = "C:\Espressif\tools\Microsoft.v5.4.2.PowerShell_profile.ps1"
    if (Test-Path $preferred) {
        . $preferred | Out-Null
    } else {
        $profiles = Get-ChildItem "C:\Espressif\tools\Microsoft.v5.*.PowerShell_profile.ps1" -ErrorAction SilentlyContinue | Sort-Object Name -Descending
        if ($profiles) {
            . $profiles[0].FullName | Out-Null
        } else {
            Write-Error "ESP-IDF environment not active and no C:\Espressif\tools\Microsoft.v5.*.PowerShell_profile.ps1 found."
            exit 1
        }
    }
}

$root = Split-Path $PSScriptRoot -Parent
$buildDir = Join-Path $root "build"
$relDir = Join-Path $root "release"
New-Item -ItemType Directory -Force -Path $relDir | Out-Null

$boot = Join-Path $buildDir "bootloader\bootloader.bin"
$part = Join-Path $buildDir "partition_table\partition-table.bin"
$app  = Join-Path $buildDir "fnaf1_esp32s3.bin"
$out  = Join-Path $relDir "fnaf1_esp32s3_firmware_merged.bin"

foreach ($f in @($boot, $part, $app)) {
    if (-not (Test-Path $f)) {
        Write-Error "Missing $f - run tools\idf.ps1 build first!"
        exit 1
    }
}

Write-Host "Merging firmware binary -> $out"
& esptool.py --chip esp32s3 merge_bin --flash_mode dio --flash_freq 80m --flash_size 16MB -o $out `
    0x0 $boot `
    0x8000 $part `
    0x10000 $app

if ($LASTEXITCODE -eq 0) {
    $sz = (Get-Item $out).Length
    Write-Host "Done: $out ($sz bytes)"
}
exit $LASTEXITCODE
