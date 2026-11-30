use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum OutputPreset {
    Headphones,
    Speakers,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum CanopyProfile {
    HeadphonesLayered,
    SpeakersFullCeiling,
    EarLevelPure,
}

impl CanopyProfile {
    pub fn env_value(self) -> &'static str {
        match self {
            Self::HeadphonesLayered => "headphones",
            Self::SpeakersFullCeiling => "speakers",
            Self::EarLevelPure => "ear",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Self::HeadphonesLayered => "Layered (Balanced)",
            Self::SpeakersFullCeiling => "Full Ceiling (Speakers)",
            Self::EarLevelPure => "Ear-Level Pure (Headphones)",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum MusicMode {
    Off,
    Highlights,
    All,
}

impl MusicMode {
    pub fn env_value(self) -> &'static str {
        match self {
            Self::Off => "0",
            Self::Highlights => "1",
            Self::All => "2",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Self::Off => "Vanilla 5.1 Bed",
            Self::Highlights => "Stems & Highlights",
            Self::All => "All Music (1,009 tracks)",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum RenderMode {
    Hybrid,
    Objects,
    Bed,
}

impl RenderMode {
    pub fn env_value(self) -> &'static str {
        match self {
            Self::Hybrid => "hybrid",
            Self::Objects => "objects",
            Self::Bed => "bed",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Self::Hybrid => "Hybrid (Recommended)",
            Self::Objects => "All Dynamic Objects",
            Self::Bed => "7.1.4 Static Bed Only",
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct SpatialConfig {
    pub preset: OutputPreset,
    pub eden_exe: String,
    pub game_path: String,

    // Simple controls
    pub falloff_range: f32,
    pub music_mode: MusicMode,
    pub reverb_height: f32,
    pub canopy_enabled: bool,
    pub canopy_profile: CanopyProfile,

    // Advanced controls
    pub render_mode: RenderMode,
    pub height_crossover: f32,
    pub object_db: f32,
    pub decorrelation: f32,
    pub surround_back: f32,
    pub near_radius: f32,
    pub vanilla_spread: f32,
    pub object_distance: f32,
    pub rear_width: f32,
    pub rear_eq_db: f32,
    pub rear_spread: f32,
    pub level_listener: bool,
}

impl Default for SpatialConfig {
    fn default() -> Self {
        Self {
            preset: OutputPreset::Headphones,
            eden_exe: String::new(),
            game_path: String::new(),
            falloff_range: 1.75,
            music_mode: MusicMode::All,
            reverb_height: 0.45,
            canopy_enabled: true,
            canopy_profile: CanopyProfile::HeadphonesLayered,
            render_mode: RenderMode::Hybrid,
            height_crossover: 30.0,
            object_db: 0.0,
            decorrelation: 0.55,
            surround_back: 0.30,
            near_radius: 0.75,
            vanilla_spread: 1.0,
            object_distance: 1.0,
            rear_width: 0.0,
            rear_eq_db: 0.0,
            rear_spread: 0.0,
            level_listener: false,
        }
    }
}

impl SpatialConfig {
    pub fn apply_preset(&mut self, preset: OutputPreset) {
        self.preset = preset;
        self.render_mode = RenderMode::Hybrid;
        self.height_crossover = 30.0;
        self.object_db = 0.0;
        self.decorrelation = 0.55;
        self.surround_back = 0.30;
        self.near_radius = 0.75;
        self.vanilla_spread = 1.0;
        self.object_distance = 1.0;
        self.rear_width = 0.0;
        self.rear_eq_db = 0.0;
        self.rear_spread = 0.0;
        self.level_listener = false;
        self.canopy_enabled = true;
        self.reverb_height = 0.45;
        self.music_mode = MusicMode::All;
        self.falloff_range = 1.75;

        match preset {
            OutputPreset::Headphones => {
                self.canopy_profile = CanopyProfile::HeadphonesLayered;
            }
            OutputPreset::Speakers => {
                self.canopy_profile = CanopyProfile::SpeakersFullCeiling;
            }
        }
    }

    pub fn config_file_path() -> PathBuf {
        if let Ok(exe) = std::env::current_exe() {
            if let Some(dir) = exe.parent() {
                return dir.join("totk-spatial-config.json");
            }
        }
        PathBuf::from("totk-spatial-config.json")
    }

    pub fn load_or_init() -> Self {
        let path = Self::config_file_path();
        if let Ok(raw) = fs::read_to_string(&path) {
            if let Ok(mut cfg) = serde_json::from_str::<SpatialConfig>(&raw) {
                cfg.auto_fill_missing_paths();
                return cfg;
            }
        }
        let mut cfg = Self::default();
        cfg.auto_fill_missing_paths();
        cfg
    }

    pub fn save(&self) -> Result<(), String> {
        let path = Self::config_file_path();
        let json = serde_json::to_string_pretty(self)
            .map_err(|e| format!("Failed to serialize config: {e}"))?;
        fs::write(&path, json).map_err(|e| format!("Failed to save config: {e}"))
    }

    pub fn auto_fill_missing_paths(&mut self) {
        if self.eden_exe.is_empty() || !Path::new(&self.eden_exe).exists() {
            if let Some(found) = find_eden_exe() {
                self.eden_exe = found.to_string_lossy().into_owned();
            }
        }
        if self.game_path.is_empty() {
            if let Some(game) = import_game_path_from_legacy_bat(&self.eden_exe) {
                self.game_path = game;
            }
        }
    }

    pub fn apply_env(&self, cmd: &mut Command) {
        cmd.env("EDEN_SPATIAL_RENDER", self.render_mode.env_value());
        cmd.env("EDEN_SPATIAL_OBJECT_DB", format!("{:.1}", self.object_db));
        cmd.env(
            "EDEN_SPATIAL_HEIGHT_CROSSOVER",
            format!("{:.0}", self.height_crossover),
        );
        cmd.env(
            "EDEN_SPATIAL_DECORRELATION",
            format!("{:.2}", self.decorrelation),
        );
        cmd.env("EDEN_SPATIAL_REAR_WIDTH", format!("{:.2}", self.rear_width));
        cmd.env(
            "EDEN_SPATIAL_FALLOFF_RANGE",
            format!("{:.2}", self.falloff_range),
        );
        cmd.env(
            "EDEN_SPATIAL_VANILLA_SPREAD",
            format!("{:.2}", self.vanilla_spread),
        );
        cmd.env("EDEN_SPATIAL_NEAR", format!("{:.2}", self.near_radius));
        cmd.env("EDEN_SPATIAL_HANDBACK", "0");
        cmd.env(
            "EDEN_SPATIAL_REAR_SPREAD",
            format!("{:.2}", self.rear_spread),
        );
        cmd.env(
            "EDEN_SPATIAL_SURROUND_BACK",
            format!("{:.2}", self.surround_back),
        );
        cmd.env(
            "EDEN_SPATIAL_REVERB_HEIGHT",
            format!("{:.2}", self.reverb_height),
        );
        cmd.env(
            "EDEN_SPATIAL_CANOPY",
            if self.canopy_enabled { "1" } else { "0" },
        );
        cmd.env(
            "EDEN_SPATIAL_CANOPY_PROFILE",
            self.canopy_profile.env_value(),
        );
        cmd.env("EDEN_SPATIAL_MUSIC", self.music_mode.env_value());
        cmd.env(
            "EDEN_SPATIAL_OBJECT_DISTANCE",
            format!("{:.2}", self.object_distance),
        );
        cmd.env("EDEN_SPATIAL_REAR_EQ", format!("{:.1}", self.rear_eq_db));
        if self.level_listener {
            cmd.env("EDEN_SPATIAL_LEVEL_LISTENER", "1");
        } else {
            cmd.env_remove("EDEN_SPATIAL_LEVEL_LISTENER");
        }
    }
}

fn find_eden_exe() -> Option<PathBuf> {
    let mut candidates = Vec::new();
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            candidates.push(dir.join("eden.exe"));
            if let Some(parent) = dir.parent() {
                candidates.push(parent.join("eden.exe"));
            }
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        candidates.push(cwd.join("eden.exe"));
    }
    candidates.into_iter().find(|p| p.is_file())
}

fn import_game_path_from_legacy_bat(eden_exe: &str) -> Option<String> {
    let mut bat_candidates = Vec::new();
    if !eden_exe.is_empty() {
        if let Some(dir) = Path::new(eden_exe).parent() {
            bat_candidates.push(dir.join("play-totk-spatial.bat"));
        }
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            bat_candidates.push(dir.join("play-totk-spatial.bat"));
        }
    }
    for bat in bat_candidates {
        let Ok(content) = fs::read_to_string(&bat) else {
            continue;
        };
        for line in content.lines() {
            let trimmed = line.trim();
            if let Some(idx) = trimmed.find("TOTK_GAME=") {
                let val = trimmed[idx + "TOTK_GAME=".len()..]
                    .trim_matches('"')
                    .trim();
                if !val.is_empty() && !val.contains("path\\to") && Path::new(val).is_file() {
                    return Some(val.to_string());
                }
            }
        }
    }
    None
}
