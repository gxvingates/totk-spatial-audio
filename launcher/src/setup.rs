use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

const PATCH_100: &str = include_str!("../../mod/SpatialAudio/exefs/spatial-1.0.0.pchtxt");
const PATCH_110: &str = include_str!("../../mod/SpatialAudio/exefs/spatial-1.1.0.pchtxt");
const TOTK_TITLE_ID: &str = "0100F2C0115B6000";

#[derive(Debug, Clone, Default)]
pub struct SetupStatus {
    pub eden_found: bool,
    pub user_dir: Option<PathBuf>,
    pub is_portable: bool,
    pub mod_installed: bool,
    pub audio_configured: bool,
    pub eden_running: bool,
}

impl SetupStatus {
    pub fn ready_to_play(&self) -> bool {
        self.eden_found && self.mod_installed && self.audio_configured
    }
}

pub fn detect_eden_user_dir(eden_exe: &Path) -> (Option<PathBuf>, bool) {
    if let Some(dir) = eden_exe.parent() {
        let portable = dir.join("user");
        if portable.is_dir() {
            return (Some(portable), true);
        }
    }
    if let Ok(appdata) = std::env::var("APPDATA") {
        let roaming = PathBuf::from(appdata).join("eden");
        if roaming.is_dir() {
            return (Some(roaming), false);
        }
    }
    // Default to portable user/ next to eden.exe if neither exists yet.
    if let Some(dir) = eden_exe.parent() {
        return (Some(dir.join("user")), true);
    }
    (None, false)
}

pub fn is_eden_running() -> bool {
    let mut cmd = Command::new("tasklist");
    cmd.args(["/FI", "IMAGENAME eq eden.exe", "/NH"]);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x08000000); // CREATE_NO_WINDOW
    }
    if let Ok(out) = cmd.output() {
        let s = String::from_utf8_lossy(&out.stdout);
        return s.to_ascii_lowercase().contains("eden.exe");
    }
    false
}

pub fn check_setup_status(eden_exe_str: &str) -> SetupStatus {
    let eden_exe = Path::new(eden_exe_str);
    let eden_found = !eden_exe_str.is_empty() && eden_exe.is_file();
    if !eden_found {
        return SetupStatus {
            eden_running: is_eden_running(),
            ..Default::default()
        };
    }

    let (user_dir, is_portable) = detect_eden_user_dir(eden_exe);
    let mut mod_installed = false;
    let mut audio_configured = false;

    if let Some(ref ud) = user_dir {
        let exefs = ud
            .join("load")
            .join(TOTK_TITLE_ID)
            .join("SpatialAudio")
            .join("exefs");
        mod_installed = exefs.join("spatial-1.0.0.pchtxt").is_file()
            && exefs.join("spatial-1.1.0.pchtxt").is_file();

        let ini = ud.join("config").join("qt-config.ini");
        if let Ok(text) = fs::read_to_string(&ini) {
            let mut engine_spatial = false;
            for line in text.lines() {
                let t = line.trim();
                if t == "output_engine=4" {
                    engine_spatial = true;
                }
            }
            audio_configured = engine_spatial;
        }
    }

    SetupStatus {
        eden_found,
        user_dir,
        is_portable,
        mod_installed,
        audio_configured,
        eden_running: is_eden_running(),
    }
}

pub fn install_mod_and_configure(eden_exe_str: &str) -> Result<String, String> {
    let eden_exe = Path::new(eden_exe_str);
    if eden_exe_str.is_empty() || !eden_exe.is_file() {
        return Err("Please select your patched eden.exe first.".into());
    }
    if is_eden_running() {
        return Err(
            "Eden is currently running. Please close Eden first so settings aren't overwritten."
                .into(),
        );
    }

    let (user_dir_opt, _) = detect_eden_user_dir(eden_exe);
    let user_dir = user_dir_opt.ok_or_else(|| "Could not determine Eden's user folder.".to_string())?;

    // 1. Install TotK ExeFS IPSwitch patches (scoped strictly to TotK title ID 0100F2C0115B6000)
    let exefs = user_dir
        .join("load")
        .join(TOTK_TITLE_ID)
        .join("SpatialAudio")
        .join("exefs");
    fs::create_dir_all(&exefs).map_err(|e| format!("Could not create mod folder: {e}"))?;
    fs::write(exefs.join("spatial-1.0.0.pchtxt"), PATCH_100)
        .map_err(|e| format!("Failed writing 1.0.0 patch: {e}"))?;
    fs::write(exefs.join("spatial-1.1.0.pchtxt"), PATCH_110)
        .map_err(|e| format!("Failed writing 1.1.0 patch: {e}"))?;

    // 2. Configure qt-config.ini -> output_engine=4 (Spatial), output_device=auto
    let cfg_dir = user_dir.join("config");
    fs::create_dir_all(&cfg_dir).map_err(|e| format!("Could not create config folder: {e}"))?;
    let ini_path = cfg_dir.join("qt-config.ini");
    if ini_path.is_file() {
        let bak_path = cfg_dir.join("qt-config.ini.bak");
        if !bak_path.exists() {
            let _ = fs::copy(&ini_path, &bak_path);
        }
        let existing = fs::read_to_string(&ini_path)
            .map_err(|e| format!("Could not read qt-config.ini: {e}"))?;
        let updated = patch_audio_ini(&existing, true);
        fs::write(&ini_path, updated)
            .map_err(|e| format!("Could not write qt-config.ini: {e}"))?;
    } else {
        let fresh = "[Audio]\r\noutput_engine\\default=false\r\noutput_engine=4\r\noutput_device\\default=true\r\noutput_device=auto\r\n";
        fs::write(&ini_path, fresh).map_err(|e| format!("Could not create qt-config.ini: {e}"))?;
    }

    // 3. Ensure per-game TotK config inherits global audio engine/device if present
    let custom_ini = cfg_dir.join("custom").join(format!("{TOTK_TITLE_ID}.ini"));
    if custom_ini.is_file() {
        if let Ok(raw) = fs::read_to_string(&custom_ini) {
            let mut out = Vec::new();
            for line in raw.lines() {
                let t = line.trim();
                if t.starts_with("output_engine\\use_global=") {
                    out.push("output_engine\\use_global=true".to_string());
                } else if t.starts_with("output_device\\use_global=") {
                    out.push("output_device\\use_global=true".to_string());
                } else {
                    out.push(line.to_string());
                }
            }
            let _ = fs::write(&custom_ini, out.join("\r\n") + "\r\n");
        }
    }

    Ok("Installed TotK SpatialAudio mod (1.0.0 & 1.1.0) and configured Eden audio to Spatial (auto device).".into())
}

pub fn uninstall_mod(eden_exe_str: &str) -> Result<String, String> {
    let eden_exe = Path::new(eden_exe_str);
    if eden_exe_str.is_empty() || !eden_exe.is_file() {
        return Err("Please select your eden.exe first.".into());
    }
    if is_eden_running() {
        return Err("Please close Eden before uninstalling.".into());
    }
    let (Some(user_dir), _) = detect_eden_user_dir(eden_exe) else {
        return Err("Could not locate Eden's user folder.".into());
    };

    let mod_dir = user_dir.join("load").join(TOTK_TITLE_ID).join("SpatialAudio");
    if mod_dir.exists() {
        fs::remove_dir_all(&mod_dir).map_err(|e| format!("Failed to remove mod folder: {e}"))?;
    }

    let ini_path = user_dir.join("config").join("qt-config.ini");
    if ini_path.is_file() {
        if let Ok(existing) = fs::read_to_string(&ini_path) {
            let reverted = patch_audio_ini(&existing, false);
            let _ = fs::write(&ini_path, reverted);
        }
    }

    Ok("Removed TotK SpatialAudio mod and reset Eden audio engine to Auto.".into())
}

fn patch_audio_ini(content: &str, enable_spatial: bool) -> String {
    let mut lines: Vec<String> = Vec::new();
    let mut in_audio = false;
    let mut saw_audio = false;
    let mut wrote_keys = false;

    let emit_keys = |out: &mut Vec<String>| {
        if enable_spatial {
            out.push("output_engine\\default=false".into());
            out.push("output_engine=4".into());
            out.push("output_device\\default=true".into());
            out.push("output_device=auto".into());
        } else {
            out.push("output_engine\\default=true".into());
            out.push("output_engine=0".into());
        }
    };

    for line in content.lines() {
        let t = line.trim();
        if t.starts_with('[') && t.ends_with(']') {
            if in_audio && !wrote_keys {
                emit_keys(&mut lines);
                wrote_keys = true;
            }
            in_audio = t.eq_ignore_ascii_case("[Audio]");
            if in_audio {
                saw_audio = true;
            }
            lines.push(line.to_string());
            continue;
        }
        if in_audio {
            if t.starts_with("output_engine\\default=")
                || t.starts_with("output_engine=")
                || (enable_spatial
                    && (t.starts_with("output_device\\default=")
                        || t.starts_with("output_device=")))
            {
                if !wrote_keys {
                    emit_keys(&mut lines);
                    wrote_keys = true;
                }
                continue;
            }
        }
        lines.push(line.to_string());
    }

    if in_audio && !wrote_keys {
        emit_keys(&mut lines);
    } else if !saw_audio {
        lines.push(String::new());
        lines.push("[Audio]".into());
        emit_keys(&mut lines);
    }

    lines.join("\r\n") + "\r\n"
}
