// =============================================================
// STORE - đường dẫn, nhật ký, nhớ vị trí cửa sổ
//   %LOCALAPPDATA%\Programs\HomeGlass\HomeGlass.exe   (chỗ cài)
//   %LOCALAPPDATA%\HomeGlass\                         (dữ liệu)
//       WebView2\     dữ liệu trang web (đăng nhập, cài đặt app)
//       window.txt    vị trí + kích thước cửa sổ
//       log.txt       nhật ký (cập nhật, lỗi) - để sửa lỗi sau này
// =============================================================

use std::fs;
use std::io::Write;
use std::path::PathBuf;
use std::time::{SystemTime, UNIX_EPOCH};

fn local_appdata() -> PathBuf {
    std::env::var_os("LOCALAPPDATA").map(PathBuf::from).unwrap_or_else(std::env::temp_dir)
}

pub fn data_dir() -> PathBuf {
    let d = local_appdata().join("HomeGlass");
    let _ = fs::create_dir_all(&d);
    d
}

pub fn install_dir() -> PathBuf {
    local_appdata().join("Programs").join("HomeGlass")
}

pub fn installed_exe() -> PathBuf {
    install_dir().join("HomeGlass.exe")
}

/// Ghi 1 dòng nhật ký. File lớn quá 256 KB thì bắt đầu lại.
pub fn log(msg: &str) {
    let path = data_dir().join("log.txt");
    if fs::metadata(&path).map(|m| m.len() > 256 * 1024).unwrap_or(false) {
        let _ = fs::remove_file(&path);
    }
    let secs = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0);
    if let Ok(mut f) = fs::OpenOptions::new().create(true).append(true).open(path) {
        let _ = writeln!(f, "[{secs}] v{} {msg}", env!("CARGO_PKG_VERSION"));
    }
}

/// Cờ nhỏ dạng file (vd: đã nhắc "app vẫn chạy dưới khay" chưa).
pub fn flag(name: &str) -> bool {
    data_dir().join(name).exists()
}

pub fn set_flag(name: &str) {
    let _ = fs::write(data_dir().join(name), b"1");
}

#[derive(Clone, Copy, Debug)]
pub struct WinState {
    pub x: i32,
    pub y: i32,
    pub w: u32,
    pub h: u32,
    pub max: bool,
}

pub fn load_window() -> Option<WinState> {
    let text = fs::read_to_string(data_dir().join("window.txt")).ok()?;
    let n: Vec<i64> = text.split_whitespace().filter_map(|s| s.parse().ok()).collect();
    if n.len() < 5 || n[2] < 200 || n[3] < 200 {
        return None;
    }
    Some(WinState { x: n[0] as i32, y: n[1] as i32, w: n[2] as u32, h: n[3] as u32, max: n[4] != 0 })
}

pub fn save_window(s: WinState) {
    let _ = fs::write(data_dir().join("window.txt"), format!("{} {} {} {} {}", s.x, s.y, s.w, s.h, s.max as u8));
}
