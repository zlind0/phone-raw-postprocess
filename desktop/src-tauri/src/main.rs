mod profiles;
use std::{
    ffi::{c_char, c_void, CString},
    fs,
    io::Write,
    path::{Path, PathBuf},
    sync::{
        atomic::{AtomicUsize, Ordering},
        Mutex,
    },
};
use tauri::ipc::Response;

extern "C" {
    fn studio(
        op: i32,
        path: *const c_char,
        args: *const f32,
        n: usize,
        send: extern "C" fn(*mut c_void, *const u8, usize),
        ctx: *mut c_void,
    ) -> i32;
}
extern "C" fn collect(ctx: *mut c_void, data: *const u8, n: usize) {
    // studio calls this synchronously with a live buffer owned by the C++ stack.
    unsafe {
        (*(ctx as *mut Vec<u8>)).extend_from_slice(std::slice::from_raw_parts(data, n));
    }
}
const RAW_EXTENSIONS: &[&str] = &["dng", "cr3"];

fn supported_extension(path: &Path) -> bool {
    path.extension()
        .is_some_and(|s| RAW_EXTENSIONS.iter().any(|ext| s.eq_ignore_ascii_case(ext)))
}
fn process(op: i32, path: &str, args: &[f32]) -> Result<Vec<u8>, String> {
    if !supported_extension(Path::new(path))
        || !Path::new(path).is_file()
        || !(0..=9).contains(&op)
        || args.iter().any(|v| !v.is_finite() || v.abs() > 100.)
    {
        return Err("RAW 路径或编辑参数无效".into());
    }
    let name = CString::new(path).map_err(|e| e.to_string())?;
    let mut bytes = Vec::<u8>::new();
    let status = unsafe {
        studio(
            op,
            name.as_ptr(),
            args.as_ptr(),
            args.len(),
            collect,
            (&mut bytes as *mut Vec<u8>).cast(),
        )
    };
    if status == 0 {
        Ok(bytes)
    } else {
        Err(String::from_utf8_lossy(&bytes).into_owned())
    }
}
#[tauri::command]
async fn engine(op: i32, path: String, args: Vec<f32>) -> Result<Response, String> {
    tauri::async_runtime::spawn_blocking(move || process(op, &path, &args).map(Response::new))
        .await
        .map_err(|e| e.to_string())?
}
fn list(dir: PathBuf) -> Result<Vec<PathBuf>, String> {
    let dir = dir.canonicalize().map_err(|e| e.to_string())?;
    let dir = match dir.to_string_lossy().strip_prefix(r"\\?\") {
        Some(path) => PathBuf::from(path),
        None => dir,
    };
    let mut paths: Vec<_> = fs::read_dir(dir)
        .map_err(|e| e.to_string())?
        .flatten()
        .map(|f| f.path())
        .filter(|p| supported_extension(p) && p.is_file())
        .collect();
    paths.sort();
    Ok(paths)
}
#[tauri::command]
async fn choose(mode: String) -> Result<Vec<PathBuf>, String> {
    let dialog = rfd::AsyncFileDialog::new().add_filter("RAW (DNG, CR3)", RAW_EXTENSIONS);
    Ok(match mode.as_str() {
        "start" => {
            let cwd = std::env::current_dir().map_err(|e| e.to_string())?;
            let exe = std::env::current_exe().map_err(|e| e.to_string())?;
            let dir = if let Some(project) = exe
                .ancestors()
                .find(|p| p.join("core/studio.h").is_file() && p.join("desktop/src-tauri").is_dir())
            {
                project.to_path_buf()
            } else if cwd.ends_with("desktop/src-tauri") {
                cwd.join("../..")
            } else if cwd.ends_with("desktop") {
                cwd.join("..")
            } else {
                cwd
            };
            if dir == Path::new("/") {
                vec![]
            } else {
                list(dir)?
            }
        }
        "folder" => match dialog.pick_folder().await {
            Some(f) => list(f.path().to_owned())?,
            None => vec![],
        },
        "cards" => dialog
            .pick_files()
            .await
            .unwrap_or_default()
            .iter()
            .map(|f| f.path().to_owned())
            .collect(),
        _ => dialog
            .pick_file()
            .await
            .into_iter()
            .map(|f| f.path().to_owned())
            .collect(),
    })
}
#[tauri::command]
async fn scan(paths: Vec<String>) -> Result<Vec<serde_json::Value>, String> {
    tauri::async_runtime::spawn_blocking(move || {
        let count = paths.len();
        if count == 0 {
            return Ok(Vec::new());
        }
        let threads = std::thread::available_parallelism()
            .map(|n| n.get())
            .unwrap_or(4)
            .clamp(1, 8)
            .min(count);
        let output: Vec<Mutex<Option<Result<String, String>>>> =
            (0..count).map(|_| Mutex::new(None)).collect();
        let next = AtomicUsize::new(0);
        std::thread::scope(|scope| {
            for _ in 0..threads {
                scope.spawn(|| loop {
                    let index = next.fetch_add(1, Ordering::Relaxed);
                    if index >= count {
                        break;
                    }
                    let result = process(0, &paths[index], &[])
                        .map(|bytes| String::from_utf8_lossy(&bytes).into_owned());
                    *output[index].lock().unwrap() = Some(result);
                });
            }
        });
        let values = output
            .into_iter()
            .enumerate()
            .map(|(i, slot)| {
                let path = &paths[i];
                match slot.into_inner().unwrap() {
                    Some(Ok(meta)) => serde_json::json!({ "path": path, "meta": meta }),
                    Some(Err(error)) => serde_json::json!({ "path": path, "error": error }),
                    None => serde_json::json!({ "path": path, "error": "元数据读取失败" }),
                }
            })
            .collect();
        Ok(values)
    })
    .await
    .map_err(|e| e.to_string())?
}

#[tauri::command]
async fn export(
    path: String,
    args: Vec<f32>,
    recipe: serde_json::Value,
) -> Result<Option<PathBuf>, String> {
    let src = Path::new(&path);
    let name = format!(
        "{}-edited.jpg",
        src.file_stem().unwrap_or_default().to_string_lossy()
    );
    let file = rfd::AsyncFileDialog::new()
        .set_file_name(name)
        .add_filter("JPEG", &["jpg", "jpeg"])
        .save_file()
        .await;
    let Some(file) = file else { return Ok(None) };
    let mut dest = file.path().to_owned();
    if !["jpg", "jpeg"].iter().any(|ext| {
        dest.extension()
            .is_some_and(|e| e.eq_ignore_ascii_case(ext))
    }) {
        dest.set_extension("jpg");
    }
    tauri::async_runtime::spawn_blocking(move || {
        let sidecar = dest.with_extension("jpg.json");
        if dest.exists() || sidecar.exists() {
            return Err("文件已存在，请使用新文件名".to_string());
        }
        let bytes = process(3, &path, &args)?;
        let write = |p: &Path, data: &[u8]| -> Result<(), String> {
            let mut f = fs::File::create_new(p).map_err(|e| e.to_string())?;
            if let Err(e) = f.write_all(data).and_then(|_| f.sync_all()) {
                let _ = fs::remove_file(p);
                return Err(e.to_string());
            }
            Ok(())
        };
        write(
            &sidecar,
            serde_json::to_string_pretty(&recipe)
                .map_err(|e| e.to_string())?
                .as_bytes(),
        )?;
        if let Err(e) = write(&dest, &bytes) {
            let _ = fs::remove_file(sidecar);
            return Err(e);
        }
        Ok(Some(dest))
    })
    .await
    .map_err(|e| e.to_string())?
}
fn main() {
    tauri::Builder::default()
        .invoke_handler(tauri::generate_handler![
            engine,
            choose,
            scan,
            export,
            profiles::lens_profiles
        ])
        .run(tauri::generate_context!())
        .expect("Tauri failed");
}

#[cfg(test)]
mod test;
