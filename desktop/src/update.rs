// =============================================================
// UPDATE - tự cập nhật PHẦN VỎ (HomeGlass.exe)
// -------------------------------------------------------------
// Giao diện + tính năng là trang web -> tự mới, không cần file này.
// File này chỉ lo khi chính HomeGlass.exe có bản mới:
//   1. Đọc  https://.../HomeGlass/desktop/latest.json  {version, url, sha256, size}
//   2. Mới hơn bản đang chạy -> tải exe về "HomeGlass.exe.new",
//      kiểm tra kích thước + SHA-256 (sai 1 byte là bỏ, không dùng).
//   3. Đổi tên: exe đang chạy -> ".old" (Windows cho phép), ".new" -> exe.
//      Lần mở sau chạy bản mới; ".old" bị xóa lúc khởi động.
//   Lỗi ở bất kỳ bước nào: giữ nguyên bản cũ, ghi nhật ký, lần sau thử lại.
// =============================================================

use std::fs;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};

use sha2::{Digest, Sha256};

use crate::{store, sys};

pub const SITE: &str = "https://thaidat-deptrai.github.io/HomeGlass/";
const VERSION: &str = env!("CARGO_PKG_VERSION");

static BUSY: AtomicBool = AtomicBool::new(false);

#[derive(Debug, Clone)]
pub enum Outcome {
    /// Đã tải + thay xong bản mới, chờ khởi động lại
    Ready(String),
    /// Đang là bản mới nhất
    Latest,
    /// Lỗi (đã ghi vào log.txt)
    Failed,
    /// Đang kiểm tra dở / chạy ngoài chỗ cài -> không làm gì
    Skipped,
}

fn parse_ver(v: &str) -> Vec<u32> {
    v.trim().trim_start_matches('v').split('.').map(|p| p.parse().unwrap_or(0)).collect()
}

pub fn newer(a: &str, b: &str) -> bool {
    parse_ver(a) > parse_ver(b)
}

pub fn old_path(exe: &Path) -> std::path::PathBuf {
    exe.with_extension("exe.old")
}

/// Xóa bản cũ còn sót sau lần cập nhật trước.
pub fn cleanup(exe: &Path) {
    let _ = fs::remove_file(old_path(exe));
    let _ = fs::remove_file(exe.with_extension("exe.new"));
}

pub fn check(exe: &Path) -> Outcome {
    if BUSY.swap(true, Ordering::SeqCst) {
        return Outcome::Skipped;
    }
    let r = run(exe);
    BUSY.store(false, Ordering::SeqCst);
    match r {
        Ok(o) => o,
        Err(e) => {
            store::log(&format!("cập nhật lỗi: {e}"));
            Outcome::Failed
        }
    }
}

fn run(exe: &Path) -> Result<Outcome, String> {
    let t = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0);
    let info_path = store::data_dir().join("latest.json");
    sys::download(&format!("{SITE}desktop/latest.json?t={t}"), &info_path)?;
    let text = fs::read_to_string(&info_path).map_err(|e| e.to_string())?;
    let _ = fs::remove_file(&info_path);
    let j: serde_json::Value = serde_json::from_str(text.trim_start_matches('\u{feff}')).map_err(|e| format!("latest.json hỏng: {e}"))?;
    let ver = j["version"].as_str().ok_or("latest.json thiếu version")?;
    if !newer(ver, VERSION) {
        return Ok(Outcome::Latest);
    }
    let url = j["url"].as_str().ok_or("latest.json thiếu url")?;
    let sha = j["sha256"].as_str().ok_or("latest.json thiếu sha256")?.to_ascii_lowercase();
    let size = j["size"].as_u64().ok_or("latest.json thiếu size")?;
    // Chỉ tải từ đúng trang HomeGlass
    if !url.starts_with(SITE) {
        return Err(format!("địa chỉ tải lạ: {url}"));
    }

    let new_path = exe.with_extension("exe.new");
    sys::download(&format!("{url}?t={t}"), &new_path)?;
    let bytes = fs::read(&new_path).map_err(|e| e.to_string())?;
    let got: String = Sha256::digest(&bytes).iter().map(|b| format!("{b:02x}")).collect();
    if bytes.len() as u64 != size || got != sha {
        let _ = fs::remove_file(&new_path);
        return Err(format!("file tải về không khớp (size {} / {size}, sha {got})", bytes.len()));
    }
    drop(bytes);

    // Thay file: exe -> .old, .new -> exe. Hỏng giữa chừng thì trả lại như cũ.
    let old = old_path(exe);
    let _ = fs::remove_file(&old);
    fs::rename(exe, &old).map_err(|e| format!("không đổi tên được exe đang chạy: {e}"))?;
    if let Err(e) = fs::rename(&new_path, exe) {
        let _ = fs::rename(&old, exe);
        return Err(format!("không thay được exe: {e}"));
    }
    store::log(&format!("đã tải bản {ver}, chờ khởi động lại"));
    Ok(Outcome::Ready(ver.to_string()))
}
