// =============================================================
// SYS - các việc nói chuyện trực tiếp với Windows
// (chỉ 1 cửa sổ, registry, lối tắt, mở link, tải file, hộp thoại)
// =============================================================

use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

use windows::Win32::Foundation::{CloseHandle, ERROR_ALREADY_EXISTS, ERROR_SUCCESS, GetLastError, HANDLE};
use windows::Win32::System::Com::{
    CLSCTX_INPROC_SERVER, COINIT_APARTMENTTHREADED, COINIT_MULTITHREADED, CoCreateInstance, CoInitializeEx, CoTaskMemFree, IPersistFile,
};
use windows::Win32::System::Com::Urlmon::URLDownloadToFileW;
use windows::Win32::System::Registry::{HKEY_CURRENT_USER, REG_SZ, RRF_RT_REG_SZ, RegDeleteKeyValueW, RegGetValueW, RegSetKeyValueW};
use windows::Win32::System::Threading::{
    CreateEventW, CreateMutexW, EVENT_MODIFY_STATE, INFINITE, OpenEventW, SetEvent, WaitForSingleObject,
};
use windows::Win32::UI::Shell::{
    FOLDERID_Desktop, FOLDERID_Programs, IShellLinkW, KNOWN_FOLDER_FLAG, SHGetKnownFolderPath, ShellExecuteW, ShellLink,
};
use windows::Win32::UI::WindowsAndMessaging::{
    ASFW_ANY, AllowSetForegroundWindow, MB_ICONERROR, MB_OK, MessageBoxW, SW_SHOWNORMAL,
};
use windows::core::{HSTRING, Interface, PCWSTR, w};

const MUTEX: PCWSTR = w!("Local\\HomeGlass.Desktop");
const SHOW_EVENT: PCWSTR = w!("Local\\HomeGlass.Desktop.Show");

// ---------------- Chỉ chạy 1 bản ----------------

/// Giữ quyền "bản duy nhất". wait = true: chờ bản cũ thoát (sau khi cập nhật / cài đặt).
pub fn acquire_single(wait: bool) -> bool {
    let deadline = Instant::now() + Duration::from_secs(20);
    loop {
        unsafe {
            if let Ok(h) = CreateMutexW(None, false, MUTEX) {
                if GetLastError() != ERROR_ALREADY_EXISTS {
                    return true; // giữ handle tới khi thoát app
                }
                let _ = CloseHandle(h);
            }
        }
        if !wait || Instant::now() > deadline {
            return false;
        }
        std::thread::sleep(Duration::from_millis(300));
    }
}

/// Mở lần 2: nhờ bản đang chạy hiện cửa sổ lên rồi thoát.
pub fn signal_other() {
    unsafe {
        let _ = AllowSetForegroundWindow(ASFW_ANY);
        if let Ok(h) = OpenEventW(EVENT_MODIFY_STATE, false, SHOW_EVENT) {
            let _ = SetEvent(h);
            let _ = CloseHandle(h);
        }
    }
}

/// Bản đang chạy: chờ tín hiệu "hiện cửa sổ" từ lần mở sau.
pub fn listen_show(f: impl Fn() + Send + 'static) {
    let Ok(h) = (unsafe { CreateEventW(None, false, false, SHOW_EVENT) }) else { return };
    let raw = h.0 as isize;
    std::thread::spawn(move || {
        let h = HANDLE(raw as _);
        loop {
            unsafe { WaitForSingleObject(h, INFINITE) };
            f();
        }
    });
}

// ---------------- Registry (HKCU) ----------------

pub fn reg_set(sub: &str, name: &str, value: &str) -> bool {
    let data: Vec<u16> = value.encode_utf16().chain(std::iter::once(0)).collect();
    unsafe {
        RegSetKeyValueW(
            HKEY_CURRENT_USER,
            &HSTRING::from(sub),
            &HSTRING::from(name),
            REG_SZ.0,
            Some(data.as_ptr() as _),
            (data.len() * 2) as u32,
        ) == ERROR_SUCCESS
    }
}

pub fn reg_get(sub: &str, name: &str) -> Option<String> {
    let (sub, name) = (HSTRING::from(sub), HSTRING::from(name));
    let mut size = 0u32;
    unsafe {
        if RegGetValueW(HKEY_CURRENT_USER, &sub, &name, RRF_RT_REG_SZ, None, None, Some(&mut size)) != ERROR_SUCCESS {
            return None;
        }
        let mut buf = vec![0u16; (size as usize).div_ceil(2) + 1];
        if RegGetValueW(HKEY_CURRENT_USER, &sub, &name, RRF_RT_REG_SZ, None, Some(buf.as_mut_ptr() as _), Some(&mut size))
            != ERROR_SUCCESS
        {
            return None;
        }
        let end = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
        Some(String::from_utf16_lossy(&buf[..end]))
    }
}

pub fn reg_delete(sub: &str, name: &str) {
    unsafe {
        let _ = RegDeleteKeyValueW(HKEY_CURRENT_USER, &HSTRING::from(sub), &HSTRING::from(name));
    }
}

// ---------------- Tự mở khi bật máy ----------------

const RUN: &str = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const RUN_NAME: &str = "HomeGlass";

pub fn autostart_enabled() -> bool {
    reg_get(RUN, RUN_NAME).is_some()
}

pub fn set_autostart(on: bool, exe: &Path) {
    if on {
        reg_set(RUN, RUN_NAME, &format!("\"{}\" --tray", exe.display()));
    } else {
        reg_delete(RUN, RUN_NAME);
    }
}

// ---------------- Lối tắt (Start, màn hình nền) ----------------

pub fn init_com() {
    unsafe {
        let _ = CoInitializeEx(None, COINIT_APARTMENTTHREADED);
    }
}

fn known_folder(id: &windows::core::GUID) -> Option<PathBuf> {
    unsafe {
        let p = SHGetKnownFolderPath(id, KNOWN_FOLDER_FLAG(0), None).ok()?;
        let s = p.to_string().ok();
        CoTaskMemFree(Some(p.0 as _));
        s.map(PathBuf::from)
    }
}

pub fn start_menu_dir() -> Option<PathBuf> {
    known_folder(&FOLDERID_Programs)
}

pub fn desktop_dir() -> Option<PathBuf> {
    known_folder(&FOLDERID_Desktop)
}

pub fn make_shortcut(lnk: &Path, target: &Path, description: &str) -> windows::core::Result<()> {
    unsafe {
        let link: IShellLinkW = CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER)?;
        link.SetPath(&HSTRING::from(target.as_os_str()))?;
        if let Some(dir) = target.parent() {
            link.SetWorkingDirectory(&HSTRING::from(dir.as_os_str()))?;
        }
        link.SetDescription(&HSTRING::from(description))?;
        link.SetIconLocation(&HSTRING::from(target.as_os_str()), 0)?;
        let file: IPersistFile = link.cast()?;
        file.Save(&HSTRING::from(lnk.as_os_str()), true)
    }
}

// ---------------- Mở link ngoài, tải file, báo lỗi ----------------

/// Mở link bằng trình duyệt / app mặc định. Chỉ cho các kiểu link an toàn.
pub fn open_external(url: &str) {
    let ok = ["https://", "http://", "mailto:", "tel:"].iter().any(|p| url.starts_with(p));
    if !ok {
        return;
    }
    unsafe {
        ShellExecuteW(None, w!("open"), &HSTRING::from(url), PCWSTR::null(), PCWSTR::null(), SW_SHOWNORMAL);
    }
}

/// Tải 1 file về máy (dùng bộ tải có sẵn của Windows, không cần thêm thư viện).
pub fn download(url: &str, to: &Path) -> Result<(), String> {
    let _ = std::fs::remove_file(to);
    unsafe {
        // Luồng chạy nền: cần khởi tạo COM trước khi dùng bộ tải của Windows
        let _ = CoInitializeEx(None, COINIT_MULTITHREADED);
        URLDownloadToFileW(None, &HSTRING::from(url), &HSTRING::from(to.as_os_str()), 0, None)
            .map_err(|e| format!("tải {url}: {e}"))
    }
}

pub fn error_box(text: &str) {
    unsafe {
        MessageBoxW(None, &HSTRING::from(text), w!("HomeGlass"), MB_OK | MB_ICONERROR);
    }
}
