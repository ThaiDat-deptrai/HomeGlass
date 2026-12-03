# HomeGlass cho Windows

App Windows nhỏ (~0,8 MB, viết bằng Rust) mở app web HomeGlass trong cửa sổ riêng, giống bản Android.

**Tải:** https://thaidat-deptrai.github.io/HomeGlass/desktop/bin/HomeGlass.exe

## Dùng

- Mở file vừa tải là xong. Lần đầu app tự làm mấy việc sau:
  - cài vào `%LOCALAPPDATA%\Programs\HomeGlass\`;
  - tạo lối tắt ở menu Start và màn hình nền;
  - bật **tự mở khi bật máy** (chạy ẩn dưới khay).
- Windows có thể hiện cảnh báo **"Windows đã bảo vệ PC của bạn"**, vì app chưa mua chữ ký số. Bấm **Thông tin thêm → Vẫn chạy**. Việc này chỉ cần làm 1 lần.
- **Cửa sổ tràn viền:**
  - Kéo **mép trên cùng** để di chuyển cửa sổ, bấm đúp để phóng to.
  - Ba nút ─ ☐ ✕ chỉ hiện khi rê chuột lên mép trên hoặc góc phải.
  - Kéo 4 cạnh để đổi cỡ.
- **Bấm ✕ = thu xuống khay** (biểu tượng ngôi nhà cạnh đồng hồ). App vẫn nhận cảnh báo nhà. Tắt hẳn: chuột phải biểu tượng khay → **Thoát**.
- **Menu khay:**
  - Mở HomeGlass;
  - Tự mở khi bật máy (bật / tắt);
  - Kiểm tra bản mới;
  - Thoát.

## Tự cập nhật

| Phần | Cập nhật thế nào |
|---|---|
| Giao diện + tính năng (web) | Tự động. Mở lại cửa sổ, hoặc để yên hơn 10 phút, thấy web có `HG_VERSION` mới là tự tải lại |
| Phần vỏ (`HomeGlass.exe`) | App đọc `desktop/latest.json` 1 phút sau khi mở, rồi 6 tiếng / lần. Có bản mới thì tải về, kiểm tra SHA-256 rồi thay. Đang ẩn dưới khay: tự khởi động lại luôn. Đang mở: hiện thông báo, bấm để khởi động lại |

Phát hành bản vỏ mới:
1. Tăng `version` trong `Cargo.toml`.
2. Chạy `tools\phat-hanh-desktop.ps1`.
3. Commit + push.

## Thông báo Windows

Trung tâm nhà gửi cảnh báo lên kênh MQTT `hg/notify` (ESP mất kết nối, quá nóng, lỗi…). Trang web trong app nghe kênh này (chỉ khi chạy trong app Windows), rồi nhờ app hiện thông báo Windows:

| Mức | Cách hiện |
|---|---|
| `info` | Im lặng |
| `warn` | Có tiếng |
| `alarm` | Ở lại tới khi bấm, chuông báo động lặp |

Nếu dồn dập: tối đa 6 tin / phút (riêng báo động luôn hiện).

## RAM / CPU

Số đo trên máy dev, cửa sổ 1600×1025:
- **Đang mở:** khoảng 250–650 MB working set. Phần lớn là tiến trình đồ họa của WebView2, do hiệu ứng kính mờ.
- **Thu xuống khay:** khoảng 60 MB, CPU gần 0%. Lúc ẩn, app báo WebView2 ngừng vẽ và giảm RAM, nhưng vẫn giữ kết nối MQTT để không mất cảnh báo.
- **Thu nhỏ xuống thanh tác vụ:** cũng ngừng vẽ.

## Tham số dòng lệnh (để sửa lỗi)

| Tham số | Tác dụng |
|---|---|
| `--tray` | Mở ẩn dưới khay |
| `--devtools` | Bật Inspect (chuột phải) + cổng gỡ lỗi `127.0.0.1:9229` |
| `--portable` | Chạy tại chỗ, không tự cài |
| `--url=http://localhost:5501/app/` | Thử web trên máy trước khi phát hành |

## File trên máy

| Đường dẫn | Là gì |
|---|---|
| `%LOCALAPPDATA%\Programs\HomeGlass\HomeGlass.exe` | App |
| `%LOCALAPPDATA%\HomeGlass\WebView2\` | Dữ liệu trang (đăng nhập, cài đặt) |
| `%LOCALAPPDATA%\HomeGlass\window.txt` | Vị trí + cỡ cửa sổ |
| `%LOCALAPPDATA%\HomeGlass\log.txt` | **Nhật ký lỗi, xem đầu tiên khi có sự cố** |
| Registry `HKCU\...\Run\HomeGlass` | Tự mở khi bật máy |
| Registry `HKCU\Software\Classes\AppUserModelId\HomeGlass.Desktop` | Tên + biểu tượng cho thông báo |

**Gỡ app:**
1. Chuột phải biểu tượng khay → Thoát.
2. Xóa 2 thư mục ở trên.
3. Xóa 2 lối tắt `HomeGlass.lnk` (menu Start, màn hình nền).
4. Xóa 2 khóa registry ở trên.

## Code

| File | Việc |
|---|---|
| `src/main.rs` | Cửa sổ, WebView2, khay, sự kiện |
| `src/chrome.js` | Thanh tiêu đề ẩn + viền kéo cỡ (chèn vào trang, nằm trong shadow DOM) |
| `src/toast.rs` | Thông báo Windows |
| `src/update.rs` | Tự cập nhật exe |
| `src/sys.rs` | Registry, lối tắt, chống mở trùng, tải file |
| `src/store.rs` | Đường dẫn, nhật ký, nhớ cửa sổ |
| `assets/` | Biểu tượng, manifest, thông tin phiên bản |

Build: `cargo build --release`. Cần Rust (MSVC) và Windows SDK (lấy `rc.exe`). Máy nào có Windows 10/11 cũng đã có sẵn WebView2.
