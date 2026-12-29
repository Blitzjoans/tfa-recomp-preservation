// build.rs - the Windows resources of tfa-setup.exe: its version information (the Details tab of
// the file's Properties: who made it, what it is, its version, its licence) and its application
// manifest (runs as the invoking user, the Windows versions it supports, DPI and long-path aware).
// The version is the repository's EDITION file (one level up: this edition's own number). Nothing here
// downloads anything; the resource compiler (rc.exe) comes with the Visual Studio C++ tools.
use std::path::PathBuf;

fn main() {
    let version_file = PathBuf::from("..").join("EDITION");
    println!("cargo:rerun-if-changed={}", version_file.display());
    println!("cargo:rerun-if-changed=tfa-setup.rc.in");
    println!("cargo:rerun-if-changed=tfa-setup.manifest");
    println!("cargo:rerun-if-env-changed=TFA_REPO_URL");
    println!("cargo:rerun-if-env-changed=TFA_REPO_BRANCH");
    // (Linux: no resources - a program there has no version tab or manifest)
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() != Ok("windows") {
        return;
    }

    // "0.20" -> 0,20,0,0, "0.2.3" -> 0,2,3,0 (one that does not read as two or three numbers counts as 0.0.0)
    let text = std::fs::read_to_string(&version_file).unwrap_or_default();
    let parts: Vec<u16> = text.trim().split('.').map(|p| p.parse().unwrap_or(0)).collect();
    let (major, minor, patch) = match parts[..] {
        [a, b] => (a, b, 0),
        [a, b, c] => (a, b, c),
        _ => (0, 0, 0),
    };
    let dotted = text.trim().to_string();

    // (the same address main.rs takes: TFA_REPO_URL at build time, else the public repository)
    let repo = std::env::var("TFA_REPO_URL").unwrap_or_else(|_| "https://github.com/Blitzjoans/tfa-recomp-preservation".into());
    let manifest = std::fs::canonicalize("tfa-setup.manifest").expect("tfa-setup.manifest");
    let rc = std::fs::read_to_string("tfa-setup.rc.in")
        .expect("tfa-setup.rc.in")
        .replace("@VERSION_COMMAS@", &format!("{major},{minor},{patch},0"))
        .replace("@VERSION@", &dotted)
        .replace("@REPO@", &repo)
        // (rc.exe reads the manifest at build time and embeds its contents, not its path)
        .replace("@MANIFEST@", &manifest.to_string_lossy().replace('\\', "/").trim_start_matches("//?/").to_string());
    let out = PathBuf::from(std::env::var("OUT_DIR").unwrap()).join("tfa-setup.rc");
    std::fs::write(&out, rc).unwrap();
    embed_resource::compile(&out, embed_resource::NONE).manifest_required().unwrap();
}
