# 📲 Thêm HomeGlass vào màn hình chính

Sau khi thêm, HomeGlass có **biểu tượng riêng** trên màn hình như app thật. Mở lên là **toàn màn hình**, không có thanh địa chỉ của trình duyệt. **Mất mạng vẫn mở được app** (nhưng không bật tắt đèn được cho tới khi có mạng lại).

Địa chỉ app: **https://thaidat-deptrai.github.io/HomeGlass/app/**

## 🤖 Điện thoại Android (Chrome)

1. Mở **Chrome**, vào địa chỉ app ở trên.
2. Bấm nút **⋮** (3 chấm) ở góc trên bên phải.
3. Chọn **"Thêm vào màn hình chính"** hoặc **"Cài đặt ứng dụng"**.
4. Bấm **Cài đặt** / **Thêm**.

Có khi Chrome tự hiện thông báo "Cài đặt HomeGlass" ở cuối màn hình, bấm vào đó cũng được.

## 🍎 iPhone / iPad (Safari)

1. Mở **Safari** (bắt buộc dùng Safari, Chrome trên iPhone có thể không có mục này).
2. Vào địa chỉ app ở trên.
3. Bấm nút **Chia sẻ** (hình vuông có mũi tên chỉ lên ⬆️) ở thanh dưới cùng.
4. Kéo xuống, chọn **"Thêm vào MH chính"** (Add to Home Screen).
5. Bấm **Thêm** ở góc trên bên phải.

## 🪟 Máy tính Windows: app riêng (khuyên dùng)

Tải **https://thaidat-deptrai.github.io/HomeGlass/desktop/bin/HomeGlass.exe** rồi mở lên. App tự cài, tự mở khi bật máy, thu xuống khay khi bấm ✕, hiện **thông báo Windows** khi nhà có cảnh báo, và tự cập nhật. Chi tiết: [desktop/README.md](../desktop/README.md).

Windows có thể báo "đã bảo vệ PC của bạn" (app chưa có chữ ký số). Bấm **Thông tin thêm → Vẫn chạy**.

## 💻 Máy tính (Chrome / Edge)

Vào địa chỉ app, bấm biểu tượng **cài đặt** (màn hình có mũi tên ⬇️) ở cuối thanh địa chỉ, rồi chọn **Cài đặt**.

## ❓ Hỏi đáp

**Đã đăng nhập trong trình duyệt rồi, thêm vào màn hình chính có phải đăng nhập lại không?**
- Android: thường **không** cần.
- iPhone: **có thể phải đăng nhập lại 1 lần**, vì iPhone giữ dữ liệu của app riêng với Safari.

**Có bản mới thì làm sao cập nhật?**
- Không phải làm gì cả. Mỗi lần mở, app tự hỏi mạng xem có bản mới không. Có thì dùng bản mới luôn.
- Nếu mạng quá chậm (trên 4 giây), app mở bản cũ đã lưu trước cho nhanh. Lần mở sau sẽ là bản mới.
- Xem số phiên bản ở cuối trang **Cài đặt**.

**Muốn gỡ app?**
- Nhấn giữ biểu tượng HomeGlass, rồi chọn **Gỡ** hoặc **Xóa**, giống gỡ app bình thường.

---

## 🛠️ Ghi chú cho người sửa code

- `app/manifest.webmanifest`: tên app, màu, icon. Icon nằm ở `app/icons/`.
- `app/sw.js` (service worker) lưu sẵn file để mở được khi mất mạng:
  - **Trang chính** (`index.html`): luôn hỏi mạng trước, mất mạng mới dùng bản lưu. Vì vậy **cập nhật app chỉ cần tăng `HG_VERSION`** trong `index.html`, không phải sửa `sw.js`.
  - **File có `?v=<phiên bản>`** (CSS/JS): lấy trong máy trước. Khi đổi phiên bản, tên file đổi nên tự lấy file mới; file bản cũ bị xóa.
  - **Font và icon từ CDN**: lấy trong máy trước.
  - **Kết nối MQTT** (WebSocket): service worker không đụng tới.
- Trên máy đang sửa code (`localhost`), service worker luôn hỏi mạng trước, nên sửa CSS/JS là thấy ngay, không cần tăng phiên bản.
- Thêm file JS mới thì vẫn phải thêm vào `JS_FILES` (danh sách này cũng dùng để lưu sẵn file cho lúc mất mạng).
