// Nhúng biểu tượng, manifest (DPI, giao diện Windows mới) và thông tin phiên bản vào HomeGlass.exe.
// assets/app.rc là mẫu: điền số phiên bản (lấy từ Cargo.toml) + đường dẫn rồi mới biên dịch.
use std::path::PathBuf;

fn main() {
    println!("cargo:rerun-if-changed=assets");
    let v = env!("CARGO_PKG_VERSION");
    let mut parts: Vec<&str> = v.split('.').collect();
    while parts.len() < 4 {
        parts.push("0");
    }
    let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("assets");
    let dir = dir.to_string_lossy().replace('\\', "/");
    let rc = std::fs::read_to_string("assets/app.rc")
        .unwrap()
        .replace("@VER_COMMA@", &parts.join(","))
        .replace("@VER@", v)
        .replace("@DIR@", &dir);
    let out = PathBuf::from(std::env::var("OUT_DIR").unwrap()).join("app.rc");
    std::fs::write(&out, rc).unwrap();
    embed_resource::compile(&out, embed_resource::NONE).manifest_required().unwrap();
}
