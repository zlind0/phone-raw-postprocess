use std::path::PathBuf;

#[cfg(windows)]
fn find_cmake() {
    use std::env;
    if env::var_os("CMAKE").is_some()
        || env::split_paths(&env::var_os("PATH").unwrap_or_default())
            .any(|dir| dir.join("cmake.exe").is_file())
    {
        return;
    }
    let Some(local) = env::var_os("LOCALAPPDATA") else { return };
    let packages = PathBuf::from(local).join("Microsoft/WinGet/Packages");
    let exe = std::fs::read_dir(packages)
        .into_iter()
        .flatten()
        .flatten()
        .filter(|p| p.file_name().to_string_lossy().starts_with("Kitware.CMake_"))
        .flat_map(|p| std::fs::read_dir(p.path()).into_iter().flatten().flatten())
        .map(|dir| dir.path().join("bin/cmake.exe"))
        .filter(|path| path.is_file())
        .max_by_key(|path| path.metadata().and_then(|m| m.modified()).ok());
    if let Some(path) = exe {
        env::set_var("CMAKE", path);
    }
}

fn main() {
    #[cfg(windows)]
    find_cmake();
    let root = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .canonicalize()
        .unwrap();
    let root = match root.to_string_lossy().strip_prefix(r"\\?\") {
        Some(path) => PathBuf::from(path),
        None => root,
    };
    let windows = cfg!(target_os = "windows");
    let cv = root.join(if windows { ".deps/win" } else { ".deps/cv" });
    let brew = std::env::var("HOMEBREW_PREFIX").unwrap_or_else(|_| "/opt/homebrew".into());
    let mut config = cmake::Config::new(root.join("core"));
    config.profile("Release");
    if windows {
        let ort = root.join(".deps/onnxruntime-win-x64-1.22.0");
        config.define("STUDIO_ORT", &ort);
        println!("cargo:rustc-link-search=native={}/lib", ort.display());
        println!("cargo:rustc-link-lib=onnxruntime");
        let out = PathBuf::from(std::env::var_os("OUT_DIR").unwrap());
        let target = out.ancestors().nth(3).unwrap();
        for dir in [target.to_owned(), target.join("deps")] {
            std::fs::create_dir_all(&dir).unwrap();
            for (file, name) in [
                (ort.join("lib/onnxruntime.dll"), "onnxruntime.dll"),
                (root.join("core/models/ccmnet.onnx"), "ccmnet.onnx"),
                (root.join("core/models/zeroec.onnx"), "zeroec.onnx"),
                (root.join("core/models/ZeroEC-LICENSE.txt"), "ZeroEC-LICENSE.txt"),
                (ort.join("LICENSE"), "onnxruntime-LICENSE.txt"),
                (ort.join("ThirdPartyNotices.txt"), "ThirdPartyNotices.txt"),
                (root.join("core/models/README.md"), "models.md"),
            ] {
                let dest = dir.join(name);
                if std::fs::read(&dest).ok() != std::fs::read(&file).ok() || !dest.exists() {
                    std::fs::copy(&file, dest).unwrap_or_else(|err| {
                        panic!("Cannot stage {} ({err}). Run build-deps.ps1 first.", file.display())
                    });
                }
            }
        }
        config.define("CMAKE_PREFIX_PATH", cv.display().to_string());
    } else {
        config.define("CMAKE_PREFIX_PATH", format!("{};{}", cv.display(), brew));
    }
    let dst = config.build();
    println!("cargo:rerun-if-changed=../../core");
    println!("cargo:rustc-link-search=native={}/lib", dst.display());
    println!("cargo:rustc-link-search=native={}/lib", cv.display());
    if windows {
        for name in ["raw.lib", "turbojpeg.lib"] {
            println!("cargo:rerun-if-changed={}", cv.join("lib").join(name).display());
        }
        for lib in [
            "studio",
            "opencv_imgproc",
            "opencv_core",
            "turbojpeg",
            "raw",
            "z",
        ] {
            println!("cargo:rustc-link-lib=static={lib}");
        }
    } else {
        println!("cargo:rustc-link-search=native={brew}/lib");
        for lib in ["studio", "opencv_imgproc", "opencv_core", "turbojpeg"] {
            println!("cargo:rustc-link-lib=static={lib}");
        }
        for lib in ["raw", "c++", "z"] {
            println!("cargo:rustc-link-lib={lib}");
        }
    }
    tauri_build::build()
}
