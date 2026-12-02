# =============================================================
# NẠP ESP MỚI - cắm ESP vào USB, chạy 1 lệnh là xong
# -------------------------------------------------------------
#   1. Tự tìm cổng COM của ESP (nhiều cổng thì hỏi chọn).
#   2. Tự nhận loại chip: ESP32-C3 -> ESP phòng (env "node"), ESP32-S3 -> ESP trung tâm (env "master").
#   3. Nạp bằng PlatformIO (bản có secrets.h: WiFi, MQTT, khóa mạng được chép vào flash).
#   4. ESP phòng: gõ hộ lệnh "id <số>" qua cổng USB.
#   5. Đọc log tới khi ESP báo đã nối trung tâm (hoặc hết 90 giây), rồi chỉ bước tiếp theo trong app.
#
# Chạy:  powershell -ExecutionPolicy Bypass -File tools\nap-esp-moi.ps1 6
#        (6 = số ESP; 0 = ESP trung tâm). Hoặc bấm đúp tools\nap-esp-moi.bat
# Tùy chọn: -Cong COM7  (chỉ định cổng),  -KhongNap  (chỉ đặt số + xem log, không nạp lại)
# =============================================================
param(
    [Parameter(Position = 0)][int]$So = -1,
    [string]$Cong = '',
    [switch]$KhongNap
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$fw = Join-Path $root 'firmware'
$pio = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\pio.exe'
$py = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\python.exe'
$esptool = Join-Path $env:USERPROFILE '.platformio\packages\tool-esptoolpy\esptool.py'

function Write-Step($text) { Write-Host ''; Write-Host "==> $text" -ForegroundColor Cyan }
function Stop-Script($text) { Write-Host ''; Write-Host "[LỖI] $text" -ForegroundColor Red; exit 1 }

# ----- Kiểm tra trước -----
if (-not (Test-Path $pio)) { Stop-Script "Chưa cài PlatformIO (không thấy $pio). Xem docs/nap-code.md mục 1." }
if (-not (Test-Path (Join-Path $fw 'include\secrets.h'))) {
    Stop-Script "Thiếu firmware\include\secrets.h (mật khẩu WiFi, MQTT, khóa mạng). Chép secrets.example.h thành secrets.h rồi điền (docs/nap-code.md mục 2), hoặc chạy script trong thư mục HomeGlass gốc có sẵn file đó."
}
if ($So -lt 0) {
    $answer = Read-Host 'Số ESP muốn nạp (0 = ESP trung tâm, 1-250 = ESP phòng)'
    if ($answer -notmatch '^\d+$') { Stop-Script 'Số ESP phải là số.' }
    $So = [int]$answer
}
if ($So -gt 250) { Stop-Script 'Số ESP phải từ 0 đến 250.' }

# ----- 1. Tìm cổng COM -----
function Get-EspPorts {
    if (-not [System.IO.Ports.SerialPort]::GetPortNames()) { return }   # chưa có cổng nào: khỏi hỏi Windows (chậm)
    Get-CimInstance Win32_PnPEntity -Filter "Name LIKE '%(COM%'" | Where-Object { $_.Name -match '\((COM\d+)\)' } | ForEach-Object {
        $null = $_.Name -match '\((COM\d+)\)'
        $com = $Matches[1]
        $id = "$($_.PNPDeviceID)"
        $kind = if ($id -match 'VID_303A') { 'cổng USB của ESP' }
                elseif ($id -match 'VID_1A86') { 'chip USB CH340' }
                elseif ($id -match 'VID_10C4') { 'chip USB CP210x' }
                else { $null }
        if ($kind) { [pscustomobject]@{ Port = $com; Name = $_.Name; Kind = $kind } }
    }
}

Write-Step 'Tìm cổng COM của ESP'
$port = $Cong
if (-not $port) {
    $found = @()
    for ($i = 0; $i -lt 30; $i++) {
        $found = @(Get-EspPorts)
        if ($found.Count) { break }
        if ($i -eq 0) { Write-Host 'Chưa thấy ESP nào. Cắm ESP vào USB (cáp có dây dữ liệu, không phải cáp chỉ sạc)... chờ 30 giây' }
        Start-Sleep -Seconds 1
    }
    if (-not $found.Count) { Stop-Script 'Không thấy ESP. Thử cáp khác / cổng USB khác. Mạch C3 mới tinh: giữ nút BOOT, cắm USB, rồi thả nút.' }
    if ($found.Count -eq 1) {
        $port = $found[0].Port
    } else {
        Write-Host 'Thấy nhiều cổng:'
        for ($i = 0; $i -lt $found.Count; $i++) { Write-Host ("  [{0}] {1}  ({2})" -f ($i + 1), $found[$i].Name, $found[$i].Kind) }
        $pick = Read-Host 'Chọn số thứ tự'
        if ($pick -notmatch '^\d+$' -or [int]$pick -lt 1 -or [int]$pick -gt $found.Count) { Stop-Script 'Chọn sai.' }
        $port = $found[[int]$pick - 1].Port
    }
}
Write-Host "Dùng cổng $port"

# ----- 2. Nhận loại chip -----
Write-Step 'Hỏi loại chip'
$old = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$chipOut = (& $py $esptool --port $port chip_id 2>&1 | ForEach-Object { "$_" }) -join "`n"
$ErrorActionPreference = $old
$chip = ''
if ($chipOut -match 'Chip is (ESP32-[A-Z0-9]+)') { $chip = $Matches[1] }
elseif ($chipOut -match 'Detecting chip type\W*(ESP32-[A-Z0-9]+)') { $chip = $Matches[1] }
if (-not $chip) {
    Write-Host $chipOut
    Stop-Script "Không hỏi được chip ở $port. Đóng Serial Monitor / app khác đang mở cổng này. Nếu vẫn lỗi: giữ nút BOOT, bấm RESET (hoặc rút cắm lại USB), thả BOOT rồi chạy lại."
}
switch ($chip) {
    'ESP32-C3' { $envName = 'node'; $role = 'ESP phòng' }
    'ESP32-S3' { $envName = 'master'; $role = 'ESP trung tâm' }
    default { Stop-Script "Chip $chip không dùng trong HomeGlass (chỉ ESP32-C3 cho phòng, ESP32-S3 cho trung tâm)." }
}
Write-Host "Chip $chip -> $role (env $envName)"
if ($envName -eq 'master' -and $So -ne 0) { Stop-Script "Mạch S3 là ESP trung tâm: số luôn là 0. Bạn gõ số $So - cắm nhầm mạch?" }
if ($envName -eq 'node' -and $So -eq 0) { Stop-Script 'Số 0 dành cho ESP trung tâm (S3). ESP phòng (C3) dùng số 1-250.' }

# ----- 3. Nạp -----
if (-not $KhongNap) {
    Write-Step "Nạp firmware $envName vào $port (lần đầu mất 1-3 phút)"
    Push-Location $fw
    try {
        & $pio run -e $envName -t upload --upload-port $port
        $code = $LASTEXITCODE
    } finally { Pop-Location }
    if ($code -ne 0) { Stop-Script 'Nạp lỗi (xem chữ đỏ phía trên). Thử: đóng Serial Monitor, giữ BOOT + bấm RESET rồi chạy lại.' }
    Write-Host 'Nạp xong.' -ForegroundColor Green
}

# ----- 4 + 5. Đặt số ESP, đọc log -----
function Open-Port($name, $waitSec) {
    $until = (Get-Date).AddSeconds($waitSec)
    while ((Get-Date) -lt $until) {
        try {
            $sp = New-Object System.IO.Ports.SerialPort $name, 115200
            $sp.DtrEnable = $false   # không kéo chân reset / BOOT
            $sp.RtsEnable = $false
            $sp.Encoding = [Text.Encoding]::UTF8
            $sp.ReadTimeout = 200
            $sp.Open()
            return $sp
        } catch { Start-Sleep -Milliseconds 500 }
    }
    return $null
}

Write-Step "Đọc log của ESP (tối đa 90 giây; Ctrl+C để dừng)"
$start = Get-Date
$deadline = $start.AddSeconds(90)
$sendAt = $start.AddSeconds(6)    # chưa thấy dòng chào thì 6 giây sau vẫn gõ "id"
$idDone = ($envName -eq 'master')
$linked = $false
$buf = ''
$sp = Open-Port $port 20
if (-not $sp) { Stop-Script "Không mở được $port để đọc log (đang có chương trình khác dùng?)" }
try {
    while ((Get-Date) -lt $deadline -and -not $linked) {
        $chunk = ''
        try {
            $chunk = $sp.ReadExisting()
        } catch {
            # ESP khởi động lại -> cổng USB biến mất vài giây: mở lại
            try { $sp.Close() } catch {}
            $sp = Open-Port $port 20
            if (-not $sp) { Stop-Script "Mất cổng $port và không thấy lại." }
            continue
        }
        if ($chunk) {
            $buf += $chunk
            $lines = @($buf -split "`n")
            $buf = $lines[-1]
            $full = if ($lines.Count -gt 1) { $lines[0..($lines.Count - 2)] } else { @() }  # dòng cuối chưa xong: để dành
            foreach ($raw in $full) {
                $line = $raw.TrimEnd("`r")
                if (-not $line) { continue }
                Write-Host "  | $line" -ForegroundColor DarkGray
                if ($envName -eq 'node') {
                    if (-not $idDone -and $line -match '=== HomeGlass ESP phòng .*số ESP (\d+)') {
                        if ([int]$Matches[1] -eq $So) { $idDone = $true; Write-Host "ESP đã mang số $So sẵn." -ForegroundColor Green }
                        else { $sendAt = Get-Date }
                    }
                    if ($line -match 'Chưa đặt số ESP') { $sendAt = Get-Date }
                    if ($line -match 'Đã đặt số ESP = (\d+)' -and [int]$Matches[1] -eq $So) {
                        $idDone = $true
                        Write-Host "Đã lưu số ESP = $So. ESP đang khởi động lại..." -ForegroundColor Green
                    }
                    if ($idDone -and $line -match 'đã thấy ESP trung tâm|đã nối trung tâm') { $linked = $true }
                } else {
                    if ($line -match '\[mqtt\] đã kết nối') { $linked = $true }
                }
                if ($line -match 'HG_NET_KEY sai') { Write-Host '>> Khóa mạng sai / thiếu: kiểm tra HG_NET_KEY trong secrets.h giống hệt ESP trung tâm.' -ForegroundColor Yellow }
            }
        }
        if (-not $idDone -and (Get-Date) -ge $sendAt) {
            Write-Host ">> gõ: id $So" -ForegroundColor Yellow
            try { $sp.Write("id $So`n") } catch {}
            $sendAt = (Get-Date).AddSeconds(8)   # chưa thấy trả lời thì 8 giây sau gõ lại
        }
        Start-Sleep -Milliseconds 100
    }
} finally {
    if ($sp) { try { $sp.Close() } catch {} }
}

# ----- Bước tiếp theo -----
Write-Host ''
if ($envName -eq 'node') {
    if ($linked) {
        Write-Host "XONG: ESP số $So đã nối ESP trung tâm." -ForegroundColor Green
    } elseif ($idDone) {
        Write-Host "ESP số $So đã đặt số nhưng CHƯA thấy ESP trung tâm sau 90 giây." -ForegroundColor Yellow
        Write-Host '  - ESP trung tâm có đang chạy (đèn xanh) không? Đặt ESP mới gần trung tâm hơn rồi chờ thêm 1 phút.'
        Write-Host '  - Khóa mạng HG_NET_KEY trong secrets.h phải giống hệt lúc nạp ESP trung tâm.'
    } else {
        Write-Host "Chưa đặt được số ESP. Mở Serial Monitor (pio device monitor), gõ: id $So" -ForegroundColor Yellow
    }
    Write-Host ''
    Write-Host 'Bước tiếp trong app:'
    Write-Host "  1. Cài đặt -> Phòng & thiết bị -> Bộ điều khiển ESP -> Thêm ESP (số $So) nếu chưa có."
    Write-Host "  2. Gán phòng / thiết bị cho ESP $So, chọn kênh: app tự gửi bảng kênh xuống ESP."
    Write-Host '  3. Cắm dây đúng "Phiếu đấu dây" của ESP đó (bấm vào ESP trong app để xem).'
    Write-Host "  4. Cầu thang: thêm thiết bị loại Cầu thang, gán ESP $So, chọn số bậc + mạch (PCA9685 / MCP23017)."
    Write-Host '  Bấm nhanh nút BOOT trên ESP: đèn nháy đúng số ESP (để nhận ra con nào).'
} else {
    if ($linked) { Write-Host 'XONG: ESP trung tâm đã vào WiFi và nối máy chủ MQTT.' -ForegroundColor Green }
    else { Write-Host 'ESP trung tâm chưa nối được MQTT sau 90 giây: xem log phía trên (WiFi sai tên / mật khẩu?).' -ForegroundColor Yellow }
    Write-Host ''
    Write-Host 'Bước tiếp: mở app, thấy "ESP trung tâm" trực tuyến. Các ESP phòng tự tìm thấy trung tâm trong ~1 phút.'
}
