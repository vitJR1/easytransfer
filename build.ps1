# Сборка dist\EasyTransfer.exe: тесты -> PyInstaller (в .venv).
# коды возврата проверяются явно: unittest и PyInstaller пишут прогресс в stderr
$ErrorActionPreference = "Continue"
Set-Location $PSScriptRoot

if (-not (Test-Path .venv)) {
    python -m venv .venv
}
.\.venv\Scripts\python -m pip install -q --disable-pip-version-check pyinstaller

$env:PYTHONIOENCODING = "utf-8"
.\.venv\Scripts\python -m unittest discover -s tests -t .
if ($LASTEXITCODE -ne 0) { throw "Тесты не прошли — сборка остановлена" }

.\.venv\Scripts\pyinstaller main.py --name EasyTransfer --onefile --windowed --clean --noconfirm `
    --workpath build --specpath build
if ($LASTEXITCODE -ne 0) { throw "Сборка не удалась" }

Remove-Item -Recurse -Force build
Write-Host "Готово: dist\EasyTransfer.exe"
