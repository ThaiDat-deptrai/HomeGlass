// =============================================================
// HomeGlass cho Windows - khung cửa sổ mở app web HomeGlass
// -------------------------------------------------------------
// Giống bản Android: giao diện + tính năng lấy từ GitHub Pages,
// sửa web là app tự có bản mới. Phần vỏ này chỉ lo những thứ trình duyệt
// không làm được:
//   - Cửa sổ riêng, nhớ vị trí + kích thước (kể cả phóng to)
//   - Bấm X = thu xuống khay (cạnh đồng hồ), app vẫn nhận cảnh báo
//   - Tự mở khi bật máy (chạy ẩn dưới khay)
//   - Thông báo Windows khi nhà có cảnh báo (kênh hg/notify)
//   - Tự cập nhật chính file exe (update.rs)
//   - Ẩn / thu nhỏ: báo WebView2 ngừng vẽ + giảm RAM
//
// Tham số dòng lệnh:
//   --tray      mở ẩn dưới khay (dùng khi tự mở lúc bật máy)
//   --devtools  bật công cụ gỡ lỗi (chuột phải -> Inspect; cổng 127.0.0.1:9229) để sửa lỗi
//   --portable  chạy tại chỗ, không tự cài vào máy
//   --wait      chờ bản cũ thoát hẳn (dùng nội bộ khi cài / cập nhật)
//   --url=...   mở trang khác (thử web trên máy: --url=http://localhost:5501/app/)
// =============================================================
#![windows_subsystem = "windows"]

mod store;
mod sys;
mod toast;
mod update;

use std::collections::VecDeque;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{Duration, Instant};

use tao::dpi::{LogicalSize, PhysicalPosition, PhysicalSize};
use tao::event::{Event, StartCause, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoop, EventLoopBuilder, EventLoopProxy};
use tao::platform::windows::IconExtWindows;
use tao::platform::windows::WindowBuilderExtWindows;
use tao::window::{Icon, ResizeDirection, Window, WindowBuilder};
use tray_icon::menu::{CheckMenuItem, Menu, MenuEvent, MenuItem, PredefinedMenuItem};
use tray_icon::{MouseButton, MouseButtonState, TrayIcon, TrayIconBuilder, TrayIconEvent};
use windows::UI::Notifications::ToastNotification;
use wry::{
    MemoryUsageLevel, NewWindowResponse, WebContext, WebView, WebViewBuilder, WebViewBuilderExtWindows,
    WebViewExtWindows,
};

use store::WinState;
use toast::Level;

const HOME: &str = "https://thaidat-deptrai.github.io/HomeGlass/app/";

/// Trang mở trong app. Mặc định HOME; "--url=http://localhost:5501/app/" để thử web trên máy trước khi phát hành.
static START_URL: std::sync::OnceLock<String> = std::sync::OnceLock::new();
fn start_url() -> &'static str {
    START_URL.get().map(|s| s.as_str()).unwrap_or(HOME)
}
/// Gốc trang được tin (mở trong app + được gửi thông báo).
fn trusted(url: &str) -> bool {
    url.starts_with(update::SITE) || START_URL.get().is_some_and(|s| url.starts_with(s.as_str()))
}
const VERSION: &str = env!("CARGO_PKG_VERSION");
const ICON_PNG: &[u8] = include_bytes!("../assets/icon-256.png");

/// Tham số cho WebView2. 3 mục đầu là mặc định của wry (đặt lại vì ghi đè).
/// IntensiveWakeUpThrottling: khi ẩn dưới khay, Chromium mặc định chỉ cho hẹn giờ chạy
/// 1 lần/phút -> giữ kết nối MQTT có thể bị rớt, mất cảnh báo. Tắt riêng mục này;
/// các kiểu tiết kiệm khác (ngừng vẽ, giảm ưu tiên) vẫn giữ.
const BROWSER_ARGS: &str =
    "--disable-features=msWebOOUI,msPdfOOUI,msSmartScreenProtection,IntensiveWakeUpThrottling";

/// Chạy trước mọi script của trang: cho web biết đang ở trong app Windows.
fn init_script() -> String {
    format!(
        r#"(() => {{
    if (window.HGDesktop) return;
    const send = m => {{ try {{ window.ipc.postMessage(JSON.stringify(m)); }} catch (e) {{}} }};
    const str = (v, d) => (v === undefined || v === null) ? d : String(v);
    Object.defineProperty(window, 'HGDesktop', {{ value: Object.freeze({{
        version: '{VERSION}',
        platform: 'windows',
        notify: n => send({{ t: 'notify', level: str(n && n.level, 'info'), title: str(n && n.title, ''), text: str(n && n.text, '') }})
    }}) }});
}})();
{CHROME}"#,
        CHROME = include_str!("chrome.js")
    )
}

/// Trang của HomeGlass thì mở trong app; link khác mở bằng trình duyệt.
fn ours(url: &str) -> bool {
    trusted(url) || url.starts_with("about:") || url.starts_with("blob:") || url.starts_with("data:")
}

enum UserEvent {
    Show,
    TrayClick,
    Menu(MenuEvent),
    Notify { level: Level, title: String, text: String },
    ToastClick(String),
    Update(update::Outcome, bool),
    /// Lệnh khung cửa sổ từ chrome.js: drag | max | min | close | resize(hướng) | ready
    Win(String, String),
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let has = |f: &str| args.iter().any(|a| a == f);
    let start_hidden = has("--tray");
    if let Some(u) = args.iter().find_map(|a| a.strip_prefix("--url=")) {
        let _ = START_URL.set(u.to_string());
    }

    // Chỉ 1 bản chạy. Mở thêm lần nữa = hiện cửa sổ của bản đang chạy.
    if !sys::acquire_single(has("--wait")) {
        if !start_hidden {
            sys::signal_other();
        }
        return;
    }
    sys::init_com();

    let exe = std::env::current_exe().unwrap_or_else(|_| store::installed_exe());
    if !has("--portable") && install(&exe, start_hidden) {
        return; // đã chuyển sang chạy bản vừa cài
    }
    update::cleanup(&exe);
    if sys::autostart_enabled() {
        sys::set_autostart(true, &exe); // sửa đường dẫn nếu exe đã đổi chỗ
    }

    let icon_path = store::data_dir().join("icon.png");
    if std::fs::metadata(&icon_path).map(|m| m.len() != ICON_PNG.len() as u64).unwrap_or(true) {
        let _ = std::fs::write(&icon_path, ICON_PNG);
    }
    toast::register(&icon_path);

    if let Err(e) = run(exe, start_hidden, has("--devtools")) {
        store::log(&format!("không mở được: {e}"));
        sys::error_box(&format!(
            "HomeGlass không mở được:\n{e}\n\nNếu lỗi nói thiếu WebView2: tải \"Microsoft Edge WebView2 Runtime\" rồi mở lại."
        ));
    }
}

fn same_file(a: &Path, b: &Path) -> bool {
    match (a.canonicalize(), b.canonicalize()) {
        (Ok(x), Ok(y)) => x.to_string_lossy().eq_ignore_ascii_case(&y.to_string_lossy()),
        _ => false,
    }
}

/// Mở file exe vừa tải (ở Downloads...): chép vào chỗ cài cố định, tạo lối tắt
/// (menu Start + màn hình nền), bật tự mở khi bật máy (lần đầu), rồi chạy bản đã cài.
/// Chỗ cài cố định giúp tự cập nhật + tự mở luôn đúng file. Trả về true nếu đã chuyển.
fn install(exe: &Path, start_hidden: bool) -> bool {
    let target = store::installed_exe();
    if same_file(exe, &target) {
        return false;
    }
    let first = !target.exists();
    if let Err(e) = std::fs::create_dir_all(store::install_dir()).and_then(|_| std::fs::copy(exe, &target)) {
        store::log(&format!("không cài được vào {}: {e} -> chạy tại chỗ", target.display()));
        return false;
    }
    if let Some(dir) = sys::start_menu_dir() {
        let _ = sys::make_shortcut(&dir.join("HomeGlass.lnk"), &target, "Nhà thông minh HomeGlass");
    }
    if first {
        if let Some(dir) = sys::desktop_dir() {
            let _ = sys::make_shortcut(&dir.join("HomeGlass.lnk"), &target, "Nhà thông minh HomeGlass");
        }
        sys::set_autostart(true, &target);
    }
    store::log(&format!("đã cài vào {}", target.display()));
    let mut cmd = Command::new(&target);
    cmd.arg("--wait");
    if start_hidden {
        cmd.arg("--tray");
    }
    cmd.spawn().is_ok()
}

/// Vị trí đã lưu còn nằm trên 1 màn hình đang cắm không (rút màn hình phụ ra thì bỏ).
fn on_screen(el: &EventLoop<UserEvent>, s: &WinState) -> bool {
    let (x, y) = (s.x + 80, s.y + 40);
    el.available_monitors().any(|m| {
        let (p, z) = (m.position(), m.size());
        x >= p.x && y >= p.y && x < p.x + z.width as i32 && y < p.y + z.height as i32
    })
}

struct App {
    window: Window,
    webview: WebView,
    exe: PathBuf,
    proxy: EventLoopProxy<UserEvent>,
    visible: bool,
    web_active: bool,
    normal: Option<WinState>,
    pending: Option<String>,
    toasts: VecDeque<ToastNotification>,
    notified: VecDeque<Instant>,
    update_item: MenuItem,
    last_max: Option<bool>,
}

impl App {
    /// WebView đang được nhìn thấy -> vẽ bình thường; không -> ngừng vẽ + giảm RAM.
    fn set_web_active(&mut self, active: bool) {
        if self.web_active == active {
            return;
        }
        self.web_active = active;
        let _ = self.webview.set_visible(active);
        let level = if active { MemoryUsageLevel::Normal } else { MemoryUsageLevel::Low };
        let _ = self.webview.set_memory_usage_level(level);
    }

    fn show(&mut self) {
        self.window.set_visible(true);
        if self.window.is_minimized() {
            self.window.set_minimized(false);
        }
        self.visible = true;
        self.set_web_active(true);
        self.window.set_focus();
    }

    fn hide(&mut self) {
        self.save_window();
        self.window.set_visible(false);
        self.visible = false;
        self.set_web_active(false);
        if !store::flag("hinted") {
            store::set_flag("hinted");
            self.toast(
                Level::Info,
                "HomeGlass vẫn chạy dưới khay",
                "Bấm biểu tượng ngôi nhà cạnh đồng hồ để mở lại. Tắt hẳn: chuột phải vào biểu tượng → Thoát.",
                "show",
            );
        }
    }

    /// Báo cho chrome.js biết đang phóng to (đổi biểu tượng nút giữa).
    fn push_max(&mut self, force: bool) {
        let max = self.window.is_maximized();
        if force || self.last_max != Some(max) {
            self.last_max = Some(max);
            let _ = self.webview.evaluate_script(&format!("window.__hgWindowState && window.__hgWindowState({max})"));
        }
    }

    /// Lệnh từ khung cửa sổ tự vẽ (chrome.js).
    fn win_action(&mut self, a: &str, d: &str) -> bool {
        match a {
            "drag" => {
                let _ = self.window.drag_window();
            }
            "max" => self.window.set_maximized(!self.window.is_maximized()),
            "min" => self.window.set_minimized(true),
            "close" => return true,
            "ready" => self.push_max(true),
            "resize" => {
                let dir = match d {
                    "n" => ResizeDirection::North,
                    "s" => ResizeDirection::South,
                    "e" => ResizeDirection::East,
                    "w" => ResizeDirection::West,
                    "ne" => ResizeDirection::NorthEast,
                    "nw" => ResizeDirection::NorthWest,
                    "se" => ResizeDirection::SouthEast,
                    "sw" => ResizeDirection::SouthWest,
                    _ => return false,
                };
                if !self.window.is_maximized() {
                    let _ = self.window.drag_resize_window(dir);
                }
            }
            _ => {}
        }
        false
    }

    /// Cửa sổ di chuyển / đổi cỡ / thu nhỏ.
    fn track(&mut self) {
        if self.window.is_minimized() {
            self.set_web_active(false);
            return;
        }
        self.push_max(false);
        if self.visible {
            self.set_web_active(true);
        }
        if !self.window.is_maximized() {
            if let Ok(p) = self.window.outer_position() {
                let s = self.window.inner_size();
                self.normal = Some(WinState { x: p.x, y: p.y, w: s.width, h: s.height, max: false });
            }
        }
    }

    fn save_window(&self) {
        if let Some(mut s) = self.normal {
            s.max = self.window.is_maximized();
            store::save_window(s);
        }
    }

    fn toast(&mut self, level: Level, title: &str, text: &str, launch: &str) {
        let p = self.proxy.clone();
        match toast::show(level, title, text, launch, move |arg| {
            let _ = p.send_event(UserEvent::ToastClick(arg));
        }) {
            Ok(t) => {
                self.toasts.push_back(t);
                while self.toasts.len() > 20 {
                    self.toasts.pop_front();
                }
            }
            Err(e) => store::log(&format!("thông báo lỗi: {e}")),
        }
    }

    /// Cảnh báo từ nhà. Chặn dội tin: tối đa 6 tin / phút (báo động luôn hiện).
    fn notify(&mut self, level: Level, title: &str, text: &str) {
        let now = Instant::now();
        while self.notified.front().is_some_and(|t| now.duration_since(*t) > Duration::from_secs(60)) {
            self.notified.pop_front();
        }
        if level != Level::Alarm && self.notified.len() >= 6 {
            return;
        }
        self.notified.push_back(now);
        let title = if title.is_empty() { "HomeGlass" } else { title };
        self.toast(level, title, text, "show");
    }

    /// Mở lại bằng exe (bản mới nếu vừa cập nhật) rồi thoát bản này.
    fn restart(&mut self, show: bool, cf: &mut ControlFlow) {
        self.save_window();
        let mut c = Command::new(&self.exe);
        c.arg("--wait");
        if !show {
            c.arg("--tray");
        }
        match c.spawn() {
            Ok(_) => *cf = ControlFlow::Exit,
            Err(e) => store::log(&format!("không khởi động lại được: {e}")),
        }
    }
}

/// Bấm X: thu xuống khay. Có bản mới đang chờ thì lặng lẽ chuyển sang bản mới luôn.
fn close_to_tray(app: &mut App, cf: &mut ControlFlow) {
    app.hide();
    if app.pending.is_some() {
        app.restart(false, cf);
    }
}

fn check_update_async(exe: &Path, proxy: &EventLoopProxy<UserEvent>, manual: bool) {
    let (exe, p) = (exe.to_path_buf(), proxy.clone());
    std::thread::spawn(move || {
        let _ = p.send_event(UserEvent::Update(update::check(&exe), manual));
    });
}

fn run(exe: PathBuf, start_hidden: bool, devtools: bool) -> Result<(), String> {
    let event_loop = EventLoopBuilder::<UserEvent>::with_user_event().build();
    let proxy = event_loop.create_proxy();

    let p = proxy.clone();
    sys::listen_show(move || {
        let _ = p.send_event(UserEvent::Show);
    });
    let p = proxy.clone();
    MenuEvent::set_event_handler(Some(std::sync::Arc::new(move |e| {
        let _ = p.send_event(UserEvent::Menu(e));
    })));
    // Chỉ báo khi bấm (bỏ qua rê chuột) -> không đánh thức app vô ích
    let p = proxy.clone();
    TrayIconEvent::set_event_handler(Some(move |e| {
        let click = matches!(
            e,
            TrayIconEvent::Click { button: MouseButton::Left, button_state: MouseButtonState::Up, .. }
                | TrayIconEvent::DoubleClick { .. }
        );
        if click {
            let _ = p.send_event(UserEvent::TrayClick);
        }
    }));

    // ---------- Cửa sổ: lấy lại vị trí cũ, không có thì 1280x820 giữa màn hình ----------
    let saved = store::load_window().filter(|s| on_screen(&event_loop, s));
    let mut wb = WindowBuilder::new()
        .with_title("HomeGlass")
        .with_decorations(false) // tràn viền: thanh tiêu đề do chrome.js vẽ
        .with_undecorated_shadow(true)
        .with_visible(false)
        .with_min_inner_size(LogicalSize::new(360.0, 520.0))
        .with_window_icon(Icon::from_resource(1, None).ok());
    if let Some(s) = saved {
        wb = wb
            .with_position(PhysicalPosition::new(s.x, s.y))
            .with_inner_size(PhysicalSize::new(s.w, s.h))
            .with_maximized(s.max);
    } else if let Some(m) = event_loop.primary_monitor() {
        let (sf, size, pos) = (m.scale_factor(), m.size(), m.position());
        let w = (1280.0 * sf).min(size.width as f64 * 0.9);
        let h = (820.0 * sf).min(size.height as f64 * 0.88);
        wb = wb.with_inner_size(PhysicalSize::new(w, h)).with_position(PhysicalPosition::new(
            pos.x + ((size.width as f64 - w) / 2.0) as i32,
            pos.y + ((size.height as f64 - h) / 2.0) as i32,
        ));
    }
    let window = wb.build(&event_loop).map_err(|e| e.to_string())?;

    // ---------- WebView2 ----------
    let mut ctx = WebContext::new(Some(store::data_dir().join("WebView2")));
    let ipc = proxy.clone();
    let webview = WebViewBuilder::new_with_web_context(&mut ctx)
        .with_url(start_url())
        .with_visible(!start_hidden)
        .with_background_color((10, 15, 32, 255))
        .with_initialization_script(init_script())
        .with_devtools(devtools)
        .with_general_autofill_enabled(false)
        .with_scroll_bar_style(wry::ScrollBarStyle::FluentOverlay) // thanh cuộn mảnh kiểu Windows 11
        .with_additional_browser_args(if devtools { format!("{BROWSER_ARGS} --remote-debugging-port=9229") } else { BROWSER_ARGS.to_string() })
        .with_navigation_handler(|url| {
            if ours(&url) {
                true
            } else {
                sys::open_external(&url);
                false
            }
        })
        .with_new_window_req_handler(|url, _| {
            sys::open_external(&url);
            NewWindowResponse::Deny
        })
        .with_ipc_handler(move |req| on_ipc(&ipc, &req.uri().to_string(), req.body()))
        .build(&window)
        .map_err(|e| e.to_string())?;
    if start_hidden {
        let _ = webview.set_memory_usage_level(MemoryUsageLevel::Low);
    }

    // ---------- Menu khay ----------
    let menu = Menu::new();
    let ver_item = MenuItem::new(format!("HomeGlass {VERSION}"), false, None);
    let open_item = MenuItem::new("Mở HomeGlass", true, None);
    let auto_item = CheckMenuItem::new("Tự mở khi bật máy", true, sys::autostart_enabled(), None);
    let update_item = MenuItem::new("Kiểm tra bản mới", true, None);
    let quit_item = MenuItem::new("Thoát", true, None);
    let sep1 = PredefinedMenuItem::separator();
    let sep2 = PredefinedMenuItem::separator();
    menu.append_items(&[&ver_item, &open_item, &sep1, &auto_item, &update_item, &sep2, &quit_item])
        .map_err(|e| e.to_string())?;

    let normal = window
        .outer_position()
        .ok()
        .map(|p| WinState { x: p.x, y: p.y, w: window.inner_size().width, h: window.inner_size().height, max: false });
    let mut app = App {
        window,
        webview,
        exe,
        proxy: proxy.clone(),
        visible: false,
        web_active: !start_hidden,
        normal: saved.map(|s| WinState { max: false, ..s }).or(normal),
        pending: None,
        toasts: VecDeque::new(),
        notified: VecDeque::new(),
        update_item,
        last_max: None,
    };
    let mut tray: Option<TrayIcon> = None;

    event_loop.run(move |event, _, control_flow| {
        *control_flow = ControlFlow::Wait;
        let _keep = (&ctx, &ver_item, &sep1, &sep2); // giữ sống tới khi thoát
        match event {
            Event::NewEvents(StartCause::Init) => {
                tray = TrayIconBuilder::new()
                    .with_tooltip("HomeGlass")
                    .with_icon(tray_icon::Icon::from_resource(1, None).expect("biểu tượng"))
                    .with_menu(Box::new(menu.clone()))
                    .with_menu_on_left_click(false)
                    .build()
                    .map_err(|e| store::log(&format!("khay lỗi: {e}")))
                    .ok();
                if !start_hidden {
                    app.show();
                }
                // Kiểm tra bản vỏ mới: 1 phút sau khi mở, rồi 6 tiếng / lần
                let (exe, p) = (app.exe.clone(), proxy.clone());
                std::thread::spawn(move || {
                    std::thread::sleep(Duration::from_secs(60));
                    loop {
                        let o = update::check(&exe);
                        let ready = matches!(o, update::Outcome::Ready(_));
                        let _ = p.send_event(UserEvent::Update(o, false));
                        if ready {
                            break;
                        }
                        std::thread::sleep(Duration::from_secs(6 * 3600));
                    }
                });
            }
            Event::WindowEvent { event, .. } => match event {
                WindowEvent::CloseRequested => close_to_tray(&mut app, control_flow),
                WindowEvent::Moved(_) | WindowEvent::Resized(_) => app.track(),
                _ => {}
            },
            Event::UserEvent(ev) => match ev {
                UserEvent::Show | UserEvent::TrayClick => app.show(),
                UserEvent::Menu(e) => {
                    if e.id == *open_item.id() {
                        app.show();
                    } else if e.id == *auto_item.id() {
                        sys::set_autostart(auto_item.is_checked(), &app.exe);
                        auto_item.set_checked(sys::autostart_enabled());
                    } else if e.id == *app.update_item.id() {
                        if app.pending.is_some() {
                            let show = app.visible;
                            app.restart(show, control_flow);
                        } else {
                            check_update_async(&app.exe, &proxy, true);
                        }
                    } else if e.id == *quit_item.id() {
                        app.save_window();
                        tray.take();
                        *control_flow = ControlFlow::Exit;
                    }
                }
                UserEvent::Notify { level, title, text } => app.notify(level, &title, &text),
                UserEvent::Win(a, d) => {
                    if app.win_action(&a, &d) {
                        close_to_tray(&mut app, control_flow);
                    }
                }
                UserEvent::ToastClick(arg) => match arg.as_str() {
                    "restart" => app.restart(true, control_flow),
                    "dismiss" => {}
                    _ => app.show(),
                },
                UserEvent::Update(outcome, manual) => match outcome {
                    update::Outcome::Ready(v) => {
                        app.update_item.set_text(format!("Khởi động lại để dùng bản {v}"));
                        app.pending = Some(v.clone());
                        if app.visible {
                            app.toast(
                                Level::Info,
                                &format!("Đã có HomeGlass {v}"),
                                "Bấm vào đây để khởi động lại (vài giây). Hoặc để đó, lần mở sau sẽ dùng bản mới.",
                                "restart",
                            );
                        } else {
                            app.restart(false, control_flow);
                        }
                    }
                    update::Outcome::Latest if manual => app.toast(
                        Level::Info,
                        "HomeGlass đang là bản mới nhất",
                        &format!("Bản {VERSION}. Giao diện luôn tự cập nhật theo web."),
                        "show",
                    ),
                    update::Outcome::Failed if manual => app.toast(
                        Level::Info,
                        "Chưa kiểm tra được bản mới",
                        "Kiểm tra mạng rồi thử lại sau nhé.",
                        "show",
                    ),
                    _ => {}
                },
            },
            _ => {}
        }
    });
}

/// Tin từ trang web (window.HGDesktop.notify). Chỉ nhận từ trang HomeGlass.
fn on_ipc(p: &EventLoopProxy<UserEvent>, url: &str, body: &str) {
    if !trusted(url) {
        return;
    }
    let Ok(j) = serde_json::from_str::<serde_json::Value>(body) else { return };
    let s = |k: &str, max: usize| j[k].as_str().unwrap_or("").chars().take(max).collect::<String>();
    if j["t"] == "win" {
        let _ = p.send_event(UserEvent::Win(s("a", 10), s("d", 4)));
    } else if j["t"] == "notify" {
        let _ = p.send_event(UserEvent::Notify { level: Level::parse(&s("level", 10)), title: s("title", 80), text: s("text", 400) });
    }
}
