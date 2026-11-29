use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

fn project_root() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .canonicalize()
        .unwrap_or_else(|_| Path::new(env!("CARGO_MANIFEST_DIR")).join("../.."))
}

fn find_sidecar() -> Result<PathBuf, String> {
    if let Ok(path) = std::env::var("UC_SIDECAR") {
        let candidate = PathBuf::from(path);
        if candidate.exists() {
            return Ok(candidate);
        }
    }
    let root = project_root();
    let candidates = [
        root.join("build/uc_sidecar.exe"),
        root.join("build/uc_sidecar"),
        root.join("web/src-tauri/binaries/uc_sidecar.exe"),
    ];
    for candidate in candidates {
        if candidate.exists() {
            return Ok(candidate);
        }
    }
    Err("uc_sidecar executable not found; build it with tools/build.bat".to_string())
}

fn extract_scene(line: &str) -> Option<String> {
    let value: serde_json::Value = serde_json::from_str(line).ok()?;
    if value.get("ok")?.as_bool()? != true {
        return None;
    }
    Some(value.get("scene")?.to_string())
}

#[tauri::command]
fn load_scene(map_path: String, lines_path: String) -> Result<String, String> {
    let sidecar = find_sidecar()?;
    let root = project_root();
    let mut child = Command::new(sidecar)
        .current_dir(&root)
        .arg("--map")
        .arg(&map_path)
        .arg("--lines")
        .arg(&lines_path)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|error| format!("failed to start sidecar: {error}"))?;

    if let Some(mut stdin) = child.stdin.take() {
        let _ = stdin.write_all(b"scene\nquit\n");
    }

    let output = child
        .wait_with_output()
        .map_err(|error| format!("sidecar failed: {error}"))?;
    if !output.status.success() {
        return Err("sidecar exited with an error".to_string());
    }
    let stdout = String::from_utf8(output.stdout)
        .map_err(|error| format!("sidecar output is not UTF-8: {error}"))?;
    for line in stdout.lines() {
        if let Some(scene) = extract_scene(line) {
            return Ok(scene);
        }
    }
    Err("sidecar did not return a scene".to_string())
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .invoke_handler(tauri::generate_handler![load_scene])
        .run(tauri::generate_context!())
        .expect("error while running Concept UrbanChain");
}
