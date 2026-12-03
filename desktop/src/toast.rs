// =============================================================
// TOAST - thông báo Windows (góc phải màn hình + Trung tâm thông báo)
// App không cần cài kiểu "Store": đăng ký tên app (AUMID) trong registry
// của người dùng là Windows hiện thông báo đúng tên + biểu tượng HomeGlass.
// =============================================================

use std::path::Path;

use windows::Data::Xml::Dom::XmlDocument;
use windows::Foundation::TypedEventHandler;
use windows::UI::Notifications::{ToastActivatedEventArgs, ToastNotification, ToastNotificationManager};
use windows::Win32::UI::Shell::SetCurrentProcessExplicitAppUserModelID;
use windows::core::{HSTRING, IInspectable, Interface};

use crate::sys;

pub const AUMID: &str = "HomeGlass.Desktop";

pub fn register(icon_png: &Path) {
    let key = format!("Software\\Classes\\AppUserModelId\\{AUMID}");
    sys::reg_set(&key, "DisplayName", "HomeGlass");
    sys::reg_set(&key, "IconUri", &icon_png.display().to_string());
    sys::reg_set(&key, "IconBackgroundColor", "FF2C6BFF");
    unsafe {
        let _ = SetCurrentProcessExplicitAppUserModelID(&HSTRING::from(AUMID));
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Level {
    Info,
    Warn,
    Alarm,
}

impl Level {
    pub fn parse(s: &str) -> Self {
        match s {
            "alarm" => Level::Alarm,
            "warn" => Level::Warn,
            _ => Level::Info,
        }
    }
}

fn esc(s: &str) -> String {
    s.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
        .replace('\'', "&apos;")
}

/// Hiện 1 thông báo. on_click(tham số) chạy khi người dùng bấm vào thông báo / nút.
/// launch: tham số khi bấm vào thân thông báo ("show", "restart"...).
/// Trả về đối tượng thông báo: giữ lại thì sự kiện bấm mới chắc chắn tới.
pub fn show(
    level: Level,
    title: &str,
    text: &str,
    launch: &str,
    on_click: impl Fn(String) + Send + 'static,
) -> windows::core::Result<ToastNotification> {
    let (scenario, extra) = match level {
        // Báo động (khói, rò nước...): ở lại tới khi bấm, chuông báo động lặp lại
        Level::Alarm => (
            r#" scenario="alarm""#,
            r#"<actions><action content="Mở HomeGlass" arguments="show"/><action content="Đã biết" arguments="dismiss" activationType="system"/></actions><audio src="ms-winsoundevent:Notification.Looping.Alarm" loop="true"/>"#,
        ),
        Level::Warn => ("", r#"<audio src="ms-winsoundevent:Notification.Default"/>"#),
        Level::Info => ("", r#"<audio silent="true"/>"#),
    };
    let xml = format!(
        r#"<toast launch="{}"{scenario}><visual><binding template="ToastGeneric"><text>{}</text><text>{}</text></binding></visual>{extra}</toast>"#,
        esc(launch),
        esc(title),
        esc(text)
    );
    let doc = XmlDocument::new()?;
    doc.LoadXml(&HSTRING::from(xml))?;
    let toast = ToastNotification::CreateToastNotification(&doc)?;
    toast.Activated(&TypedEventHandler::<ToastNotification, IInspectable>::new(move |_, args| {
        let arg = args
            .as_ref()
            .and_then(|a| a.cast::<ToastActivatedEventArgs>().ok())
            .and_then(|a| a.Arguments().ok())
            .map(|h| h.to_string())
            .unwrap_or_default();
        on_click(arg);
        Ok(())
    }))?;
    ToastNotificationManager::CreateToastNotifierWithId(&HSTRING::from(AUMID))?.Show(&toast)?;
    Ok(toast)
}
