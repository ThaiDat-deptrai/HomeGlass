# =============================================================
# Phát hành HomeGlass cho Windows (phần vỏ desktop/)
# -------------------------------------------------------------
# Chỉ cần khi sửa code Rust trong desktop/. Sửa web thì app tự có bản mới, KHÔNG cần chạy file này.
#   1. Tăng "version" trong desktop/Cargo.toml (vd 1.0.0 -> 1.0.1)
#   2. Chạy:  powershell -ExecutionPolicy Bypass -File tools\phat-hanh-desktop.ps1
#   3. Commit + push. Các máy đang chạy app tự tải bản mới trong vòng 6 tiếng
#      (hoặc chuột phải biểu tượng khay -> "Kiểm tra bản mới").
# Kết quả: desktop/bin/HomeGlass.exe + desktop/latest.json {version, url, sha256, size}
# =============================================================
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path $root 'desktop'
$ver = (Select-String -Path (Join-Path $dir 'Cargo.toml') -Pattern '^version = "([^"]+)"').Matches[0].Groups[1].Value
Write-Host "Build HomeGlass $ver ..." -ForegroundColor Cyan

Push-Location $dir
try {
    cargo build --release
    if ($LASTEXITCODE -ne 0) { throw 'Build lỗi, xem thông báo phía trên.' }
} finally { Pop-Location }

$bin = Join-Path $dir 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null
$exe = Join-Path $bin 'HomeGlass.exe'
Copy-Item (Join-Path $dir 'target\release\HomeGlass.exe') $exe -Force

# Kiểm tra: số phiên bản nhúng trong exe phải khớp Cargo.toml
$fileVer = (Get-Item $exe).VersionInfo.ProductVersion
if ($fileVer -ne $ver) { throw "Phiên bản trong exe ($fileVer) khác Cargo.toml ($ver)" }

$f = Get-Item $exe
$info = [ordered]@{
    version = $ver
    url     = 'https://thaidat-deptrai.github.io/HomeGlass/desktop/bin/HomeGlass.exe'
    sha256  = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
    size    = $f.Length
}
[IO.File]::WriteAllText((Join-Path $dir 'latest.json'), ($info | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))

Write-Host ("Xong: HomeGlass {0}, {1:N0} KB" -f $ver, ($f.Length / 1KB)) -ForegroundColor Green
Write-Host 'Giờ commit + push desktop/bin/HomeGlass.exe và desktop/latest.json.'
