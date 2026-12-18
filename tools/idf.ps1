# Helper: runs idf.py, auto-activating ESP-IDF if not already in PATH.
# Usage:  powershell -NoProfile -ExecutionPolicy Bypass -File tools\idf.ps1 build
#         powershell -NoProfile -ExecutionPolicy Bypass -File tools\idf.ps1 -p COM3 flash
if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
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
Set-Location (Split-Path $PSScriptRoot -Parent)
& idf.py @args
exit $LASTEXITCODE
