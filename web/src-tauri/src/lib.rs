use serde::Serialize;
use std::io::{BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};
use std::sync::Mutex;

fn strip_verbatim(path: PathBuf) -> PathBuf {
    let text = path.to_string_lossy();
    if let Some(rest) = text.strip_prefix(r"\\?\") {
        PathBuf::from(rest)
    } else {
        path
    }
}

fn project_root() -> PathBuf {
    let joined = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    strip_verbatim(joined.canonicalize().unwrap_or(joined))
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

struct Sidecar {
    child: Child,
    stdin: ChildStdin,
    stdout: BufReader<ChildStdout>,
}

#[derive(Default)]
struct AppState {
    sidecar: Mutex<Option<Sidecar>>,
}

fn spawn_sidecar() -> Result<Sidecar, String> {
    let executable = find_sidecar()?;
    let root = project_root();
    let mut child = Command::new(executable)
        .current_dir(&root)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|error| format!("failed to start sidecar: {error}"))?;
    let stdin = child.stdin.take().ok_or("sidecar stdin unavailable")?;
    let stdout = child.stdout.take().ok_or("sidecar stdout unavailable")?;
    let mut reader = BufReader::new(stdout);
    let mut ready = String::new();
    reader
        .read_line(&mut ready)
        .map_err(|error| format!("sidecar handshake failed: {error}"))?;
    if !ready.contains("\"ready\":true") {
        let _ = child.kill();
        return Err(format!("sidecar not ready: {}", ready.trim()));
    }
    Ok(Sidecar {
        child,
        stdin,
        stdout: reader,
    })
}

fn send_payload(state: &AppState, payload: &str) -> Result<String, String> {
    let mut guard = state
        .sidecar
        .lock()
        .map_err(|_| "sidecar state is poisoned".to_string())?;
    if guard.is_none() {
        *guard = Some(spawn_sidecar()?);
    }
    let sidecar = guard.as_mut().ok_or("sidecar unavailable")?;
    let wrote = sidecar
        .stdin
        .write_all(payload.as_bytes())
        .and_then(|_| sidecar.stdin.write_all(b"\n"))
        .and_then(|_| sidecar.stdin.flush());
    if let Err(error) = wrote {
        *guard = None;
        return Err(format!("failed to send command: {error}"));
    }
    let mut response = String::new();
    let read = sidecar.stdout.read_line(&mut response);
    match read {
        Ok(0) => {
            *guard = None;
            Err("sidecar exited unexpectedly".to_string())
        }
        Ok(_) => Ok(response),
        Err(error) => {
            *guard = None;
            Err(format!("failed to read response: {error}"))
        }
    }
}

#[tauri::command]
async fn uc_request(
    state: tauri::State<'_, AppState>,
    payload: String,
) -> Result<String, String> {
    send_payload(&state, &payload)
}

#[tauri::command]
async fn uc_restart(state: tauri::State<'_, AppState>) -> Result<(), String> {
    let mut guard = state
        .sidecar
        .lock()
        .map_err(|_| "sidecar state is poisoned".to_string())?;
    if let Some(mut sidecar) = guard.take() {
        let _ = sidecar.stdin.write_all(b"{\"type\":\"quit\"}\n");
        let _ = sidecar.child.wait();
    }
    Ok(())
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct CitySummary {
    id: String,
    name: String,
    station_count: u32,
    line_count: u32,
    nearest_x: u32,
    thumbnail: String,
    created_at: String,
    path: String,
}

fn read_summary(directory: &Path) -> Option<CitySummary> {
    let text = std::fs::read_to_string(directory.join("manifest.json")).ok()?;
    let manifest: serde_json::Value = serde_json::from_str(&text).ok()?;
    let id = manifest
        .get("id")
        .and_then(|value| value.as_str())
        .unwrap_or("city")
        .to_string();
    let name = manifest
        .get("name")
        .and_then(|value| value.as_str())
        .unwrap_or(&id)
        .to_string();
    Some(CitySummary {
        id,
        name,
        station_count: manifest
            .get("stationCount")
            .and_then(|value| value.as_u64())
            .unwrap_or(0) as u32,
        line_count: manifest
            .get("lineCount")
            .and_then(|value| value.as_u64())
            .unwrap_or(0) as u32,
        nearest_x: manifest
            .get("nearestX")
            .and_then(|value| value.as_u64())
            .unwrap_or(0) as u32,
        thumbnail: manifest
            .get("thumbnail")
            .and_then(|value| value.as_str())
            .unwrap_or("")
            .to_string(),
        created_at: manifest
            .get("createdAt")
            .and_then(|value| value.as_str())
            .unwrap_or("")
            .to_string(),
        path: directory.to_string_lossy().to_string(),
    })
}

#[tauri::command]
async fn list_cities(directory: Option<String>) -> Result<Vec<CitySummary>, String> {
    let root = match directory {
        Some(value) if !value.trim().is_empty() => PathBuf::from(value),
        _ => project_root().join("data/cities"),
    };
    let entries = std::fs::read_dir(&root)
        .map_err(|error| format!("cannot read city directory {}: {error}", root.display()))?;
    let mut cities = Vec::new();
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            if let Some(summary) = read_summary(&path) {
                cities.push(summary);
            }
        }
    }
    cities.sort_by(|left, right| left.id.cmp(&right.id));
    Ok(cities)
}

#[tauri::command]
fn city_root() -> String {
    project_root().join("data/cities").to_string_lossy().to_string()
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct PackageFile {
    name: String,
    path: String,
    size: u64,
}

fn collect_packages(directory: &Path, depth: u32, output: &mut Vec<PackageFile>) {
    if depth == 0 {
        return;
    }
    let Ok(entries) = std::fs::read_dir(directory) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            collect_packages(&path, depth - 1, output);
            continue;
        }
        if path.extension().and_then(|value| value.to_str()) == Some("cuc5") {
            let name = path
                .file_stem()
                .and_then(|value| value.to_str())
                .unwrap_or("city")
                .to_string();
            let size = std::fs::metadata(&path).map(|meta| meta.len()).unwrap_or(0);
            output.push(PackageFile {
                name,
                path: path.to_string_lossy().to_string(),
                size,
            });
        }
    }
}

#[tauri::command]
async fn list_package_files() -> Result<Vec<PackageFile>, String> {
    let root = project_root().join("data");
    let mut packages = Vec::new();
    collect_packages(&root, 4, &mut packages);
    packages.sort_by(|left, right| left.name.cmp(&right.name));
    Ok(packages)
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct LegacyFile {
    name: String,
    map_path: String,
    lines_path: String,
}

fn collect_legacy(directory: &Path, depth: u32, output: &mut Vec<LegacyFile>) {
    if depth == 0 {
        return;
    }
    let Ok(entries) = std::fs::read_dir(directory) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            collect_legacy(&path, depth - 1, output);
            continue;
        }
        let extension = path.extension().and_then(|value| value.to_str());
        if extension != Some("cuc4m") && extension != Some("cuc3m3") {
            continue;
        }
        let lines = path.with_extension("cuc3l");
        if !lines.exists() {
            continue;
        }
        let name = path
            .file_stem()
            .and_then(|value| value.to_str())
            .unwrap_or("legacy")
            .to_string();
        output.push(LegacyFile {
            name,
            map_path: path.to_string_lossy().to_string(),
            lines_path: lines.to_string_lossy().to_string(),
        });
    }
}

#[tauri::command]
async fn list_legacy_files() -> Result<Vec<LegacyFile>, String> {
    let root = project_root().join("data");
    let mut files = Vec::new();
    collect_legacy(&root, 4, &mut files);
    files.sort_by(|left, right| left.name.cmp(&right.name));
    Ok(files)
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .manage(AppState::default())
        .invoke_handler(tauri::generate_handler![
            uc_request,
            uc_restart,
            list_cities,
            city_root,
            list_package_files,
            list_legacy_files
        ])
        .run(tauri::generate_context!())
        .expect("error while running Concept UrbanChain");
}
