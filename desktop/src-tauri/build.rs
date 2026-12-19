use std::path::PathBuf;
fn main() {
    let root = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .canonicalize()
        .unwrap();
    let cv = root.join(".deps/cv");
    let brew = std::env::var("HOMEBREW_PREFIX").unwrap_or_else(|_| "/opt/homebrew".into());
    let dst = cmake::Config::new(root.join("core"))
        .profile("Release")
        .define("CMAKE_PREFIX_PATH", format!("{};{}", cv.display(), brew))
        .build();
    println!("cargo:rerun-if-changed=../../core");
    println!("cargo:rustc-link-search=native={}/lib", dst.display());
    println!("cargo:rustc-link-search=native={}/lib", cv.display());
    println!("cargo:rustc-link-search=native={brew}/lib");
    for lib in ["studio", "opencv_imgproc", "opencv_core", "turbojpeg"] {
        println!("cargo:rustc-link-lib=static={lib}");
    }
    for lib in ["raw", "c++", "z"] {
        println!("cargo:rustc-link-lib={lib}");
    }
    tauri_build::build()
}
