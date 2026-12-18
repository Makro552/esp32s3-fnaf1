param(
    [string]$Port = "COM3"
)

if (-not (Get-Command esptool.py -ErrorAction SilentlyContinue)) {
    $preferred = "C:\Espressif\tools\Microsoft.v5.4.2.PowerShell_profile.ps1"
    if (Test-Path $preferred) {
        . $preferred | Out-Null
    } else {
        $profiles = Get-ChildItem "C:\Espressif\tools\Microsoft.v5.*.PowerShell_profile.ps1" -ErrorAction SilentlyContinue | Sort-Object Name -Descending
        if ($profiles) {
            . $profiles[0].FullName | Out-Null
        } else {
            Write-Error "ESP-IDF environment not active and no C:\Espressif\tools\Microsoft.v5.*.PowerShell_profile.ps1 found. Run inside an ESP-IDF terminal."
            exit 1
        }
    }
}

$binPath = Join-Path (Split-Path $PSScriptRoot -Parent) "build\assets.bin"
if (-not (Test-Path $binPath)) {
    Write-Error "Missing $binPath - run pack_assets.py first!"
    exit 1
}
Write-Host "Flashing FNF1 assets ($binPath) to 0x210000 on $Port..."
& esptool.py --chip esp32s3 -p $Port -b 460800 --before=default_reset --after=hard_reset write_flash 0x210000 $binPath
exit $LASTEXITCODE
