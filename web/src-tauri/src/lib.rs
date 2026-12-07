mod paths;

use paths::RuntimePaths;
use serde::{Deserialize, Serialize};
use tauri::Manager;
use std::io::{BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};
use std::sync::Mutex;

struct Sidecar {
    child: Child,
    stdin: ChildStdin,
    stdout: BufReader<ChildStdout>,
}

struct AppState {
    paths: RuntimePaths,
    draft_directory: PathBuf,
    sidecar: Mutex<Option<Sidecar>>,
    preview_sidecar: Mutex<Option<Sidecar>>,
}

impl Drop for AppState {
    fn drop(&mut self) {
        for slot in [&self.sidecar, &self.preview_sidecar] {
            if let Ok(mut guard) = slot.lock() {
                if let Some(mut sidecar) = guard.take() {
                    let _ = sidecar.child.kill();
                }
            }
        }
    }
}

fn spawn_sidecar(paths: &RuntimePaths, low_priority: bool, drafts: Option<&Path>) -> Result<Sidecar, String> {
    let mut command = Command::new(paths.sidecar()?);
    if let Some(directory) = drafts {
        command.env("UC_DRAFT_DIRECTORY", directory);
    } else {
        command.env_remove("UC_DRAFT_DIRECTORY");
    }
    command
        .current_dir(&paths.working_directory)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        const CREATE_NO_WINDOW: u32 = 0x08000000;
        const BELOW_NORMAL_PRIORITY_CLASS: u32 = 0x00004000;
        // 核心是控制台子系统程序；隐藏窗口，避免启动应用时额外弹出一个终端。
        let mut flags = CREATE_NO_WINDOW;
        if low_priority {
            // 预览计算让位于编辑与绘制，避免抢占界面交互资源。
            flags |= BELOW_NORMAL_PRIORITY_CLASS;
        }
        command.creation_flags(flags);
    }
    let _ = low_priority;
    let mut child = command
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

fn exchange(sidecar: &mut Sidecar, payload: &str) -> Result<String, String> {
    sidecar
        .stdin
        .write_all(payload.as_bytes())
        .and_then(|_| sidecar.stdin.write_all(b"\n"))
        .and_then(|_| sidecar.stdin.flush())
        .map_err(|error| format!("failed to send command: {error}"))?;
    let mut response = String::new();
    let read = sidecar
        .stdout
        .read_line(&mut response)
        .map_err(|error| format!("failed to read response: {error}"))?;
    if read == 0 {
        return Err("sidecar exited unexpectedly".to_string());
    }
    Ok(response)
}

fn send_payload(state: &AppState, payload: &str) -> Result<String, String> {
    let mut guard = state
        .sidecar
        .lock()
        .map_err(|_| "sidecar state is poisoned".to_string())?;
    if guard.is_none() {
        *guard = Some(spawn_sidecar(&state.paths, false, Some(&state.draft_directory))?);
    }
    let sidecar = guard.as_mut().ok_or("sidecar unavailable")?;
    match exchange(sidecar, payload) {
        Ok(line) => Ok(line),
        Err(reason) => {
            *guard = None;
            Err(format!("workspace session ended: {reason}"))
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

// 预览使用独立的低优先级 sidecar：先向主进程取当前城市快照，
// 再在预览进程中运行规划。主进程编辑与绘制不会被规划阻塞。
#[tauri::command]
async fn preview_plan(
    state: tauri::State<'_, AppState>,
    payload: String,
) -> Result<String, String> {
    let snapshot_line = send_payload(&state, "{\"id\":0,\"type\":\"snapshot\"}")?;
    let snapshot_value: serde_json::Value = serde_json::from_str(&snapshot_line)
        .map_err(|error| format!("invalid snapshot response: {error}"))?;
    if snapshot_value
        .get("ok")
        .and_then(|value| value.as_bool())
        != Some(true)
    {
        return Err("snapshot unavailable".to_string());
    }
    let snapshot = snapshot_value
        .get("snapshot")
        .cloned()
        .ok_or("snapshot missing")?;

    let mut guard = state
        .preview_sidecar
        .lock()
        .map_err(|_| "preview sidecar state is poisoned".to_string())?;
    if guard.is_none() {
        *guard = Some(spawn_sidecar(&state.paths, true, None)?);
    }
    let sidecar = guard.as_mut().ok_or("preview sidecar unavailable")?;
    let load_payload = serde_json::json!({
        "id": 1,
        "type": "loadSnapshot",
        "snapshot": snapshot
    })
    .to_string();
    let response = match exchange(sidecar, &load_payload) {
        Ok(line) => {
            let loaded: serde_json::Value = serde_json::from_str(&line).unwrap_or_default();
            if loaded.get("ok").and_then(|value| value.as_bool()) == Some(true) {
                exchange(sidecar, &payload)
            } else {
                Err("preview snapshot load failed".to_string())
            }
        }
        Err(error) => Err(error),
    };
    if response.is_err() {
        *guard = None;
    }
    response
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
async fn list_cities(state: tauri::State<'_, AppState>, directory: Option<String>) -> Result<Vec<CitySummary>, String> {
    let root = match directory {
        Some(value) if !value.trim().is_empty() => PathBuf::from(value),
        _ => state.paths.cities()?,
    };
    if root.join("manifest.json").is_file() && root.join("network.cuc5n").is_file() {
        return Err("选中了单个城市，请选择包含城市文件夹的目录".to_owned());
    }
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
fn city_root(state: tauri::State<'_, AppState>, directory: Option<PathBuf>, path_only: Option<bool>) -> Result<String, String> {
    let root = if let Some(selected) = directory {
        std::fs::read_dir(&selected)
            .map_err(|error| format!("cannot open city library {}: {error}", selected.display()))?;
        selected
    } else if path_only == Some(true) {
        state.paths.data.join("cities")
    } else {
        state.paths.cities()?
    };
    Ok(root.to_string_lossy().into_owned())
}

#[tauri::command]
async fn choose_library_directory(window: tauri::Window, title: String, directory: Option<PathBuf>) -> Result<Option<String>, String> {
    let mut dialog = rfd::AsyncFileDialog::new().set_parent(&window).set_title(title);
    if let Some(path) = directory.filter(|p| p.is_dir()) {
        dialog = dialog.set_directory(path);
    }
    let Some(folder) = dialog.pick_folder().await else { return Ok(None) };
    folder.path().to_str().map(|path| Some(path.to_owned()))
        .ok_or_else(|| "该路径无法表示为 UTF-8".to_owned())
}

#[derive(Deserialize)]
#[serde(rename_all = "lowercase")]
enum PackageDialogMode {
    Open,
    Save,
}

#[tauri::command]
async fn choose_package_path(
    window: tauri::Window,
    mode: PackageDialogMode,
    title: String,
    suggested_name: Option<String>,
) -> Result<Option<String>, String> {
    choose_document_path(window, mode, title, suggested_name, "cuc5", "UrbanChain (.cuc5)").await
}

#[tauri::command]
async fn choose_commute_report_path(
    window: tauri::Window, title: String, suggested_name: String,
) -> Result<Option<String>, String> {
    choose_document_path(window, PackageDialogMode::Save, title, Some(suggested_name), "csv", "CSV (.csv)").await
}

async fn choose_document_path(
    window: tauri::Window, mode: PackageDialogMode, title: String, suggested_name: Option<String>,
    extension: &str, filter: &str,
) -> Result<Option<String>, String> {
    let fallback = format!("city.{extension}");
    let mut name = suggested_name
        .as_deref()
        .and_then(|value| Path::new(value).file_name())
        .and_then(|file| file.to_str())
        .unwrap_or(&fallback)
        .to_owned();
    let mut directory: Option<PathBuf> = None;
    loop {
        let mut dialog = rfd::AsyncFileDialog::new()
            .set_parent(&window)
            .set_title(&title)
            .add_filter(filter, &[extension, &extension.to_ascii_uppercase()]);
        if let Some(parent) = &directory {
            dialog = dialog.set_directory(parent);
        }
        let selected = match mode {
            PackageDialogMode::Open => dialog.pick_file().await,
            PackageDialogMode::Save => dialog.set_file_name(&name).save_file().await,
        };
        let Some(file) = selected else { return Ok(None) };
        let path = file.path();
        if path.extension().and_then(|ext| ext.to_str())
            .is_some_and(|ext| ext.eq_ignore_ascii_case(extension)) {
            return path.to_str().map(|text| Some(text.to_owned()))
                .ok_or_else(|| "该路径无法表示为 UTF-8".to_owned());
        }
        if matches!(mode, PackageDialogMode::Open) {
            return Err("请选择 .cuc5 城市包".to_owned());
        }
        // Some system dialogs do not append extensions. Present the completed name
        // in the dialog so its overwrite prompt applies to the exact output path.
        let stem = path.file_name().and_then(|file| file.to_str())
            .ok_or_else(|| "该路径无法表示为 UTF-8".to_owned())?;
        name = format!("{stem}.{extension}");
        directory = path.parent().map(Path::to_owned);
    }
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
async fn list_package_files(state: tauri::State<'_, AppState>, directory: Option<PathBuf>) -> Result<Vec<PackageFile>, String> {
    let mut packages = Vec::new();
    for root in state.paths.import_roots(directory.as_deref()) {
        collect_packages(root, 4, &mut packages);
    }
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
async fn list_legacy_files(state: tauri::State<'_, AppState>, directory: Option<PathBuf>) -> Result<Vec<LegacyFile>, String> {
    let mut files = Vec::new();
    for root in state.paths.import_roots(directory.as_deref()) {
        collect_legacy(root, 4, &mut files);
    }
    files.sort_by(|left, right| left.name.cmp(&right.name));
    Ok(files)
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .setup(|app| {
            let user_data = app.path().app_local_data_dir()?;
            app.manage(AppState {
                paths: RuntimePaths::discover(&user_data)?,
                draft_directory: user_data.join("recovery"),
                sidecar: Mutex::new(None),
                preview_sidecar: Mutex::new(None),
            });
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            uc_request,
            uc_restart,
            preview_plan,
            list_cities,
            city_root,
            choose_library_directory,
            choose_package_path,
            choose_commute_report_path,
            list_package_files,
            list_legacy_files
        ])
        .run(tauri::generate_context!())
        .expect("error while running Concept UrbanChain");
}
