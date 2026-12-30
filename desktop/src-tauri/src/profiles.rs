use serde_json::{Map, Value};
use std::{fs, io::Write, path::Path, sync::Mutex};
use tauri::Manager;

type Profiles = Map<String, Value>;

// Refit from the saved sampling geometry. Keep the old result if the source
// is offline, replaced by a different camera mode, or fails validation.
fn refit(key: &str, previous: &Value) -> Option<Profiles> {
    let path = previous.get("path")?.as_str()?;
    let quad: Vec<f32> = serde_json::from_value(previous.get("quad")?.clone()).ok()?;
    if quad.len() != 8 {
        return None;
    }
    let meta = String::from_utf8(super::process(0, path, &[]).ok()?).ok()?;
    let mut fields: Vec<_> = meta.split('\t').collect();
    if fields.len() != 7 {
        return None;
    }
    fields[4..6].sort();
    if [fields[0], fields[1], fields[2], fields[4], fields[5]].join("|") != key {
        return None;
    }
    serde_json::from_slice(&super::process(5, path, &quad).ok()?).ok()
}

// Mirror lensKey in profiles.ts. Unknown lenses keep the actual focal length.
fn lens_key(key: &str) -> &str {
    let Some(source) = key.rsplitn(3, '|').nth(2) else {
        return key;
    };
    let Some((camera, focal)) = source.rsplit_once('|') else {
        return key;
    };
    let Some((model, lens)) = camera.split_once('|') else {
        return key;
    };
    if model.is_empty() {
        return key;
    }
    if !lens.is_empty() {
        return camera;
    }
    if focal.parse::<f64>().unwrap_or_default() > 0.0 {
        return source;
    }
    key
}

fn update(
    path: &Path,
    legacy: Profiles,
    key: Option<String>,
    profile: Option<Value>,
) -> Result<Profiles, String> {
    let mut entries: Profiles = match fs::read(path) {
        Ok(bytes) => serde_json::from_slice(&bytes)
            .map_err(|e| format!("无法读取校准档，原文件已保留 · {e}"))?,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => legacy,
        Err(e) => return Err(e.to_string()),
    };
    let mut changed = key.is_some();
    if !changed {
        for (id, value) in entries.iter_mut() {
            if value.get("version").and_then(Value::as_u64).unwrap_or(0) >= 5 {
                continue;
            }
            if let Some(fit) = refit(id, value) {
                let entry = value.as_object_mut().unwrap();
                entry.remove("training");
                entry.remove("residual");
                entry.remove("hue");
                entry.extend(fit);
                changed = true;
            }
        }
    }
    if let Some(key) = key {
        if let Some(profile) = profile {
            entries.retain(|id, _| lens_key(id) != lens_key(&key));
            entries.insert(key, profile);
        } else {
            entries.remove(&key);
        }
    }
    // An empty file after deleting the last profile is authoritative too.
    if changed || (!entries.is_empty() && !path.exists()) {
        let write = || -> std::io::Result<()> {
            fs::create_dir_all(path.parent().unwrap())?;
            let tmp = path.with_extension("tmp");
            let mut file = fs::File::create(&tmp)?;
            file.write_all(&serde_json::to_vec_pretty(&entries)?)?;
            file.sync_all()?;
            drop(file);
            fs::rename(tmp, path)
        };
        write().map_err(|e| format!("保存校准档失败 · {e}"))?;
    }
    Ok(entries)
}

#[tauri::command]
pub async fn lens_profiles(
    app: tauri::AppHandle,
    legacy: Profiles,
    key: Option<String>,
    profile: Option<Value>,
) -> Result<Profiles, String> {
    tauri::async_runtime::spawn_blocking(move || {
        static LOCK: Mutex<()> = Mutex::new(());
        let _guard = LOCK.lock().map_err(|e| e.to_string())?;
        let path = app
            .path()
            .app_data_dir()
            .map_err(|e| e.to_string())?
            .join("profiles-v1.json");
        update(&path, legacy, key, profile)
    })
    .await
    .map_err(|e| e.to_string())?
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn migrate_replace_delete_reopen() {
        let dir = std::env::temp_dir().join(format!("raw-profile-test-{}", std::process::id()));
        let path = dir.join("profiles.json");
        let mut legacy = Profiles::new();
        legacy.insert("65".into(), Value::from(1));
        assert_eq!(update(&path, legacy.clone(), None, None).unwrap(), legacy);
        update(
            &path,
            Profiles::new(),
            Some("65".into()),
            Some(Value::from(2)),
        )
        .unwrap();
        assert_eq!(update(&path, legacy.clone(), None, None).unwrap()["65"], 2);
        update(&path, Profiles::new(), Some("65".into()), None).unwrap();
        assert!(update(&path, legacy, None, None).unwrap().is_empty());
        fs::remove_file(path).unwrap();
        fs::remove_dir(dir).unwrap();
    }
}
