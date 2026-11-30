#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod config;
mod setup;

use config::{CanopyProfile, MusicMode, OutputPreset, RenderMode, SpatialConfig};
use eframe::egui::{self, Color32, CornerRadius, Frame, Margin, RichText, Stroke, Vec2};
use setup::SetupStatus;
use std::path::Path;
use std::process::Command;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Tab {
    Simple,
    Advanced,
    Setup,
}

struct SpatialApp {
    cfg: SpatialConfig,
    tab: Tab,
    setup_status: SetupStatus,
    banner: Option<(bool, String)>, // (is_error, message)
    dirty: bool,
}

impl SpatialApp {
    fn new(cc: &eframe::CreationContext<'_>) -> Self {
        apply_theme(&cc.egui_ctx);
        let cfg = SpatialConfig::load_or_init();
        let setup_status = setup::check_setup_status(&cfg.eden_exe);
        // Open directly on Setup only if Eden isn't ready yet AND no game is configured.
        let tab = if !setup_status.ready_to_play() && cfg.game_path.is_empty() {
            Tab::Setup
        } else {
            Tab::Simple
        };
        Self {
            cfg,
            tab,
            setup_status,
            banner: None,
            dirty: false,
        }
    }

    fn refresh_status(&mut self) {
        self.setup_status = setup::check_setup_status(&self.cfg.eden_exe);
    }

    fn save_quietly(&mut self) {
        if let Err(e) = self.cfg.save() {
            self.banner = Some((true, e));
        } else {
            self.dirty = false;
        }
    }

    fn launch_game(&mut self) {
        self.save_quietly();
        let eden = Path::new(&self.cfg.eden_exe);
        if self.cfg.eden_exe.is_empty() || !eden.is_file() {
            self.banner = Some((true, "Please select your patched eden.exe first.".into()));
            return;
        }
        let game = Path::new(&self.cfg.game_path);
        if self.cfg.game_path.is_empty() || !game.is_file() {
            self.banner = Some((
                true,
                "Please select your Tears of the Kingdom (.xci / .nsp) file first.".into(),
            ));
            return;
        }

        let mut cmd = Command::new(eden);
        if let Some(dir) = eden.parent() {
            cmd.current_dir(dir);
        }
        cmd.arg("-g").arg(game);
        self.cfg.apply_env(&mut cmd);

        match cmd.spawn() {
            Ok(_) => {
                self.banner = Some((
                    false,
                    "Launched Tears of the Kingdom! Use F3 (Spatial/Vanilla) and F7 (Spatial Only) in game."
                        .into(),
                ));
            }
            Err(e) => {
                self.banner = Some((true, format!("Failed to launch Eden: {e}")));
            }
        }
    }
}

const BG_CANVAS: Color32 = Color32::from_rgb(24, 24, 27);
const BG_HEADER: Color32 = Color32::from_rgb(30, 30, 34);
const BG_CARD: Color32 = Color32::from_rgb(34, 35, 40);
const BG_CARD_ALT: Color32 = Color32::from_rgb(46, 48, 56);
const BORDER_SUBTLE: Color32 = Color32::from_rgb(63, 66, 76);
const ACCENT_BLUE: Color32 = Color32::from_rgb(37, 99, 235);
const ACCENT_BLUE_BRIGHT: Color32 = Color32::from_rgb(96, 165, 250);
const TEXT_PRIMARY: Color32 = Color32::from_rgb(244, 244, 246);
const TEXT_MUTED: Color32 = Color32::from_rgb(172, 177, 188);
const STATUS_OK: Color32 = Color32::from_rgb(74, 222, 128);
const STATUS_WARN: Color32 = Color32::from_rgb(250, 204, 21);
const STATUS_ERR: Color32 = Color32::from_rgb(248, 113, 113);

fn apply_theme(ctx: &egui::Context) {
    let mut visuals = egui::Visuals::dark();
    visuals.panel_fill = BG_CANVAS;
    visuals.window_fill = BG_CANVAS;
    visuals.faint_bg_color = BG_CARD;
    visuals.extreme_bg_color = Color32::from_rgb(20, 21, 24);
    visuals.override_text_color = Some(TEXT_PRIMARY);
    visuals.widgets.noninteractive.bg_fill = BG_CARD;
    visuals.widgets.noninteractive.fg_stroke = Stroke::new(1.0, TEXT_PRIMARY);
    visuals.widgets.inactive.bg_fill = BG_CARD_ALT;
    visuals.widgets.inactive.weak_bg_fill = BG_CARD_ALT;
    visuals.widgets.inactive.fg_stroke = Stroke::new(1.0, TEXT_PRIMARY);
    visuals.widgets.inactive.corner_radius = CornerRadius::same(6);
    visuals.widgets.hovered.bg_fill = Color32::from_rgb(60, 63, 74);
    visuals.widgets.hovered.weak_bg_fill = Color32::from_rgb(60, 63, 74);
    visuals.widgets.hovered.fg_stroke = Stroke::new(1.0, Color32::WHITE);
    visuals.widgets.hovered.corner_radius = CornerRadius::same(6);
    // Keep active fg_stroke bright white because egui uses it for RichText::strong()!
    visuals.widgets.active.bg_fill = ACCENT_BLUE;
    visuals.widgets.active.fg_stroke = Stroke::new(1.0, Color32::WHITE);
    visuals.widgets.active.corner_radius = CornerRadius::same(6);
    visuals.selection.bg_fill = ACCENT_BLUE;
    visuals.selection.stroke = Stroke::new(1.0, Color32::WHITE);
    ctx.set_visuals(visuals);

    let mut style = (*ctx.style()).clone();
    style.spacing.item_spacing = Vec2::new(10.0, 9.0);
    style.spacing.slider_width = 210.0;
    style.spacing.button_padding = Vec2::new(12.0, 6.0);
    ctx.set_style(style);
}

fn card_frame() -> Frame {
    Frame::NONE
        .fill(BG_CARD)
        .stroke(Stroke::new(1.0, BORDER_SUBTLE))
        .corner_radius(CornerRadius::same(10))
        .inner_margin(Margin::same(14))
}

impl eframe::App for SpatialApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        // Sticky top header
        egui::TopBottomPanel::top("header")
            .frame(
                Frame::NONE
                    .fill(BG_HEADER)
                    .stroke(Stroke::new(1.0, BORDER_SUBTLE))
                    .inner_margin(Margin::symmetric(18, 12)),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.label(
                            RichText::new("TotK Spatial Audio")
                                .size(20.0)
                                .strong()
                                .color(Color32::WHITE),
                        );
                        ui.label(
                            RichText::new("Genuine 3D Dolby Atmos & DTS:X for Tears of the Kingdom")
                                .size(12.0)
                                .color(TEXT_MUTED),
                        );
                    });

                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let setup_badge = if self.setup_status.ready_to_play() {
                            "Setup"
                        } else {
                            "Setup (!)"
                        };
                        self.tab_button(ui, Tab::Setup, setup_badge);
                        self.tab_button(ui, Tab::Advanced, "Advanced");
                        self.tab_button(ui, Tab::Simple, "Simple");
                    });
                });
            });

        // Sticky bottom launch bar
        egui::TopBottomPanel::bottom("footer")
            .frame(
                Frame::NONE
                    .fill(BG_HEADER)
                    .stroke(Stroke::new(1.0, BORDER_SUBTLE))
                    .inner_margin(Margin::symmetric(18, 12)),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.label(
                            RichText::new("In-Game Hotkeys")
                                .size(11.0)
                                .strong()
                                .color(TEXT_MUTED),
                        );
                        ui.label(
                            RichText::new("F3: Spatial <-> Vanilla    |    F7: Spatial Only <-> Full Mix")
                                .size(12.0)
                                .color(TEXT_PRIMARY),
                        );
                    });

                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let launch_btn = egui::Button::new(
                            RichText::new("  Launch Tears of the Kingdom  ")
                                .size(14.5)
                                .strong()
                                .color(Color32::WHITE),
                        )
                        .fill(ACCENT_BLUE)
                        .corner_radius(CornerRadius::same(7))
                        .min_size(Vec2::new(220.0, 38.0));

                        if ui.add(launch_btn).clicked() {
                            self.launch_game();
                        }

                        if self.dirty {
                            if ui.button("Save").clicked() {
                                self.save_quietly();
                                self.banner = Some((false, "Settings saved.".into()));
                            }
                        }
                    });
                });
            });

        // Main scrollable content
        egui::CentralPanel::default()
            .frame(Frame::NONE.fill(BG_CANVAS).inner_margin(Margin::symmetric(18, 14)))
            .show(ctx, |ui| {
                if let Some((is_err, ref msg)) = self.banner.clone() {
                    let (bg, border, fg) = if is_err {
                        (
                            Color32::from_rgb(54, 24, 28),
                            STATUS_ERR,
                            Color32::from_rgb(255, 210, 210),
                        )
                    } else {
                        (
                            Color32::from_rgb(20, 48, 38),
                            STATUS_OK,
                            Color32::from_rgb(210, 255, 232),
                        )
                    };
                    Frame::NONE
                        .fill(bg)
                        .stroke(Stroke::new(1.0, border))
                        .corner_radius(CornerRadius::same(8))
                        .inner_margin(Margin::symmetric(12, 8))
                        .show(ui, |ui| {
                            ui.horizontal(|ui| {
                                ui.label(RichText::new(msg).color(fg).size(12.5));
                                ui.with_layout(
                                    egui::Layout::right_to_left(egui::Align::Center),
                                    |ui| {
                                        if ui.small_button("Dismiss").clicked() {
                                            self.banner = None;
                                        }
                                    },
                                );
                            });
                        });
                    ui.add_space(6.0);
                }

                egui::ScrollArea::vertical().show(ui, |ui| {
                    match self.tab {
                        Tab::Simple => self.ui_simple(ui),
                        Tab::Advanced => self.ui_advanced(ui),
                        Tab::Setup => self.ui_setup(ui),
                    }
                });
            });
    }
}

impl SpatialApp {
    fn tab_button(&mut self, ui: &mut egui::Ui, tab: Tab, label: &str) {
        let selected = self.tab == tab;
        let btn = egui::Button::new(
            RichText::new(label)
                .size(13.0)
                .strong()
                .color(if selected { Color32::WHITE } else { TEXT_PRIMARY }),
        )
        .fill(if selected { ACCENT_BLUE } else { BG_CARD_ALT })
        .corner_radius(CornerRadius::same(6))
        .min_size(Vec2::new(82.0, 30.0));
        if ui.add(btn).clicked() {
            self.tab = tab;
            if tab == Tab::Setup {
                self.refresh_status();
            }
        }
    }

    fn ui_preset_cards(&mut self, ui: &mut egui::Ui) {
        ui.label(
            RichText::new("Output Preset")
                .size(13.5)
                .strong()
                .color(TEXT_PRIMARY),
        );
        ui.columns(2, |cols| {
            self.preset_card(
                &mut cols[0],
                OutputPreset::Headphones,
                "Headphones",
                "Dolby Atmos for Headphones / DTS Headphone:X",
                "Layered broadband rain & trees to reduce headphone HRTF coloration.",
            );
            self.preset_card(
                &mut cols[1],
                OutputPreset::Speakers,
                "Home Theater / Speakers",
                "Dolby Atmos / DTS:X AVR (5.1.2 / 7.1.4)",
                "Full physical ceiling rain & trees with exact 360-deg rear speaker angles.",
            );
        });
    }

    fn preset_card(
        &mut self,
        ui: &mut egui::Ui,
        preset: OutputPreset,
        title: &str,
        subtitle: &str,
        detail: &str,
    ) {
        let active = self.cfg.preset == preset;
        let stroke = if active {
            Stroke::new(2.0, ACCENT_BLUE_BRIGHT)
        } else {
            Stroke::new(1.0, BORDER_SUBTLE)
        };
        let fill = if active {
            Color32::from_rgb(30, 44, 68)
        } else {
            BG_CARD
        };
        let resp = Frame::NONE
            .fill(fill)
            .stroke(stroke)
            .corner_radius(CornerRadius::same(8))
            .inner_margin(Margin::same(12))
            .show(ui, |ui| {
                ui.set_min_width(ui.available_width());
                ui.horizontal(|ui| {
                    ui.label(
                        RichText::new(title)
                            .size(15.0)
                            .strong()
                            .color(if active { Color32::WHITE } else { TEXT_PRIMARY }),
                    );
                    if active {
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            ui.label(
                                RichText::new("ACTIVE")
                                    .size(10.5)
                                    .strong()
                                    .color(ACCENT_BLUE_BRIGHT),
                            );
                        });
                    }
                });
                ui.label(RichText::new(subtitle).size(11.5).color(ACCENT_BLUE_BRIGHT));
                ui.add_space(2.0);
                ui.label(RichText::new(detail).size(11.5).color(TEXT_MUTED));
            })
            .response
            .interact(egui::Sense::click());

        if resp.clicked() {
            self.cfg.apply_preset(preset);
            self.dirty = true;
            self.save_quietly();
            self.banner = Some((false, format!("Applied {title} preset.")));
        }
    }

    fn ui_simple(&mut self, ui: &mut egui::Ui) {
        self.ui_preset_cards(ui);
        ui.add_space(6.0);

        // Core experience card
        card_frame().show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.label(
                RichText::new("Audio Experience")
                    .size(14.0)
                    .strong()
                    .color(TEXT_PRIMARY),
            );
            ui.add_space(4.0);

            // Falloff range
            ui.horizontal(|ui| {
                ui.label(RichText::new("Hearing / Falloff Range").strong());
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let r = ui.add(
                        egui::Slider::new(&mut self.cfg.falloff_range, 1.0..=3.0)
                            .step_by(0.05)
                            .suffix("x"),
                    );
                    if r.changed() {
                        self.dirty = true;
                    }
                });
            });
            ui.label(
                RichText::new(
                    "Stretches TotK's distance fade-out so world sounds stay audible further away (1.0x = vanilla, zero close-up boost).",
                )
                .size(11.5)
                .color(TEXT_MUTED),
            );
            ui.add_space(6.0);

            // Atmos Music
            ui.horizontal(|ui| {
                ui.label(RichText::new("Atmos Music").strong());
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    egui::ComboBox::from_id_salt("music_mode")
                        .width(210.0)
                        .selected_text(self.cfg.music_mode.label())
                        .show_ui(ui, |ui| {
                            for m in [MusicMode::All, MusicMode::Highlights, MusicMode::Off] {
                                if ui
                                    .selectable_value(&mut self.cfg.music_mode, m, m.label())
                                    .changed()
                                {
                                    self.dirty = true;
                                }
                            }
                        });
                });
            });
            ui.label(
                RichText::new(
                    "Places Skydive/Sky Island stems in 3D space and elevates scores into the Atmos stage.",
                )
                .size(11.5)
                .color(TEXT_MUTED),
            );
            ui.add_space(6.0);

            // Overhead Reverb
            ui.horizontal(|ui| {
                ui.label(RichText::new("Overhead Reverb").strong());
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let mut pct = (self.cfg.reverb_height * 100.0).round();
                    let r = ui.add(
                        egui::Slider::new(&mut pct, 0.0..=100.0)
                            .step_by(5.0)
                            .suffix("%"),
                    );
                    if r.changed() {
                        self.cfg.reverb_height = pct / 100.0;
                        self.dirty = true;
                    }
                });
            });
            ui.label(
                RichText::new(
                    "Routes TotK's cave, shrine, and canyon reverb into the 4 Atmos height channels.",
                )
                .size(11.5)
                .color(TEXT_MUTED),
            );
            ui.add_space(6.0);

            // Overhead Weather & Rain/Trees style
            ui.horizontal(|ui| {
                if ui
                    .checkbox(&mut self.cfg.canopy_enabled, "Overhead Weather, Sky & Canopy")
                    .changed()
                {
                    self.dirty = true;
                }
                if self.cfg.canopy_enabled {
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        egui::ComboBox::from_id_salt("canopy_profile")
                            .width(210.0)
                            .selected_text(self.cfg.canopy_profile.label())
                            .show_ui(ui, |ui| {
                                for p in [
                                    CanopyProfile::HeadphonesLayered,
                                    CanopyProfile::SpeakersFullCeiling,
                                    CanopyProfile::EarLevelPure,
                                ] {
                                    if ui
                                        .selectable_value(
                                            &mut self.cfg.canopy_profile,
                                            p,
                                            p.label(),
                                        )
                                        .changed()
                                    {
                                        self.dirty = true;
                                    }
                                }
                            });
                    });
                }
            });
            ui.label(
                RichText::new(
                    "Rain & tree style: Speakers sends full lossless rain to ceiling speakers; Ear-Level Pure avoids headphone HRTF coloration on white noise.",
                )
                .size(11.5)
                .color(TEXT_MUTED),
            );
        });

        ui.add_space(6.0);

        // Paths card
        self.ui_paths_card(ui);
    }

    fn ui_paths_card(&mut self, ui: &mut egui::Ui) {
        card_frame().show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.horizontal(|ui| {
                ui.label(
                    RichText::new("Game & Emulator Paths")
                        .size(14.0)
                        .strong()
                        .color(TEXT_PRIMARY),
                );
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    if !self.setup_status.ready_to_play() {
                        if ui
                            .small_button(
                                RichText::new("Mod/Audio needs setup ->").color(STATUS_WARN),
                            )
                            .clicked()
                        {
                            self.refresh_status();
                            self.tab = Tab::Setup;
                        }
                    } else {
                        ui.label(RichText::new("Mod & Audio Ready").size(11.5).strong().color(STATUS_OK));
                    }
                });
            });
            ui.add_space(4.0);

            // Eden exe row
            ui.horizontal(|ui| {
                ui.add_sized([115.0, 22.0], egui::Label::new("Patched eden.exe"));
                let resp = ui.add(
                    egui::TextEdit::singleline(&mut self.cfg.eden_exe)
                        .desired_width(ui.available_width() - 90.0)
                        .hint_text("Select your patched eden.exe..."),
                );
                if resp.changed() {
                    self.dirty = true;
                    self.refresh_status();
                }
                if ui.button("Browse...").clicked() {
                    if let Some(p) = rfd::FileDialog::new()
                        .set_title("Select Patched eden.exe")
                        .add_filter("Executable", &["exe"])
                        .pick_file()
                    {
                        self.cfg.eden_exe = p.to_string_lossy().into_owned();
                        self.cfg.auto_fill_missing_paths();
                        self.dirty = true;
                        self.save_quietly();
                        self.refresh_status();
                    }
                }
            });

            // Game file row
            ui.horizontal(|ui| {
                ui.add_sized([115.0, 22.0], egui::Label::new("TotK Game File"));
                let resp = ui.add(
                    egui::TextEdit::singleline(&mut self.cfg.game_path)
                        .desired_width(ui.available_width() - 90.0)
                        .hint_text("Select Tears of the Kingdom (.xci / .nsp)..."),
                );
                if resp.changed() {
                    self.dirty = true;
                }
                if ui.button("Browse...").clicked() {
                    if let Some(p) = rfd::FileDialog::new()
                        .set_title("Select Tears of the Kingdom Game File")
                        .add_filter("Switch Game", &["xci", "nsp", "nca"])
                        .pick_file()
                    {
                        self.cfg.game_path = p.to_string_lossy().into_owned();
                        self.dirty = true;
                        self.save_quietly();
                    }
                }
            });
        });
    }

    fn ui_advanced(&mut self, ui: &mut egui::Ui) {
        self.ui_preset_cards(ui);
        ui.add_space(6.0);

        card_frame().show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.horizontal(|ui| {
                ui.label(
                    RichText::new("Advanced Spatial Audio Tuning")
                        .size(14.0)
                        .strong()
                        .color(TEXT_PRIMARY),
                );
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    if ui.button("Reset to Active Preset").clicked() {
                        let p = self.cfg.preset;
                        self.cfg.apply_preset(p);
                        self.dirty = true;
                        self.save_quietly();
                        self.banner = Some((false, "Reset advanced settings to active preset.".into()));
                    }
                });
            });
            ui.add_space(4.0);

            // Render Mode
            ui.horizontal(|ui| {
                ui.label("Render Mode")
                    .on_hover_text("Hybrid uses dynamic Atmos objects for point sources & localized stereo and the 7.1.4 bed for wide/multi-point sources.");
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    egui::ComboBox::from_id_salt("render_mode")
                        .width(210.0)
                        .selected_text(self.cfg.render_mode.label())
                        .show_ui(ui, |ui| {
                            for m in [RenderMode::Hybrid, RenderMode::Objects, RenderMode::Bed] {
                                if ui
                                    .selectable_value(&mut self.cfg.render_mode, m, m.label())
                                    .changed()
                                {
                                    self.dirty = true;
                                }
                            }
                        });
                });
            });

            adv_slider(
                ui,
                "Hearing / Falloff Range",
                "Stretches TotK's native 3D sound falloff curve (1.0x = vanilla).",
                &mut self.cfg.falloff_range,
                0.5..=4.0,
                0.05,
                "x",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Height Crossover",
                "Elevation angle (deg) at which bed-panned sounds are 100% in the ceiling channels.",
                &mut self.cfg.height_crossover,
                10.0..=90.0,
                1.0,
                " deg",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Object Volume Trim",
                "Gain trim in dB applied to positioned 3D spatial objects.",
                &mut self.cfg.object_db,
                -12.0..=6.0,
                0.5,
                " dB",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Multi-Point Decorrelation",
                "Spaciousness of twin waterfalls and large rivers (0 = off).",
                &mut self.cfg.decorrelation,
                0.0..=0.70,
                0.05,
                "",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "5.1 -> 7.1 Surround-to-Back Split",
                "Power share of Switch +-110 deg surrounds routed to 7.1 BackLeft/BackRight (0.30 matches ITU 5.1).",
                &mut self.cfg.surround_back,
                0.0..=0.50,
                0.05,
                "",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Near-Field Spread Radius",
                "Sounds closer than this blend smoothly around you instead of snapping across the head.",
                &mut self.cfg.near_radius,
                0.0..=3.0,
                0.05,
                " m",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Vanilla Ambience Spread",
                "How much of TotK's native spread wide multi-emitter sources retain.",
                &mut self.cfg.vanilla_spread,
                0.0..=1.0,
                0.05,
                "",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Dynamic Object Distance",
                "Fixed unit-sphere radius in meters sent to Windows Spatial Audio (1.0 m recommended).",
                &mut self.cfg.object_distance,
                0.5..=5.0,
                0.1,
                " m",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Rear Width Warp (Optional)",
                "Non-linear rear widening. Keep at 0.00 for exact linear 360-deg panning (especially on real speakers).",
                &mut self.cfg.rear_width,
                0.0..=1.0,
                0.05,
                "",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Rear Treble EQ (Optional)",
                "Optional treble boost for point sources behind you on headphones. Keep at 0.0 dB on speakers.",
                &mut self.cfg.rear_eq_db,
                0.0..=6.0,
                0.5,
                " dB",
                &mut self.dirty,
            );
            adv_slider(
                ui,
                "Rear Bed Blend (Optional)",
                "Blends rear 3D sounds into TotK's 5.1 bed (0 = pure Atmos objects).",
                &mut self.cfg.rear_spread,
                0.0..=1.0,
                0.05,
                "",
                &mut self.dirty,
            );

            ui.add_space(4.0);
            if ui
                .checkbox(
                    &mut self.cfg.level_listener,
                    "Level Listener (ignore camera pitch — keep horizon flat when looking up/down)",
                )
                .changed()
            {
                self.dirty = true;
            }
        });
    }

    fn ui_setup(&mut self, ui: &mut egui::Ui) {
        self.ui_paths_card(ui);
        ui.add_space(6.0);

        // Live checklist + one-click installer
        card_frame().show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.horizontal(|ui| {
                ui.label(
                    RichText::new("One-Click Setup")
                        .size(14.5)
                        .strong()
                        .color(TEXT_PRIMARY),
                );
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    if ui.small_button("Refresh Status").clicked() {
                        self.refresh_status();
                    }
                });
            });
            ui.add_space(4.0);

            status_row(
                ui,
                self.setup_status.eden_found,
                "Patched Eden binary (eden.exe) selected",
                "Select your patched eden.exe above",
            );
            status_row(
                ui,
                self.setup_status.mod_installed,
                "TotK SpatialAudio ExeFS mod (1.0.0 & 1.1.0) installed",
                "Not installed yet — click Install below",
            );
            status_row(
                ui,
                self.setup_status.audio_configured,
                "Eden audio configured (Spatial engine, Auto device)",
                "Eden audio not set to Spatial yet — click Install below",
            );

            if let Some(ref ud) = self.setup_status.user_dir {
                let kind = if self.setup_status.is_portable {
                    "portable user folder"
                } else {
                    "AppData user folder"
                };
                ui.label(
                    RichText::new(format!("Target Eden {kind}: {}", ud.display()))
                        .size(11.5)
                        .color(TEXT_MUTED),
                );
            }

            if self.setup_status.eden_running {
                ui.label(
                    RichText::new("Note: Eden is currently running — close Eden before clicking Install or Uninstall.")
                        .size(12.0)
                        .color(STATUS_WARN),
                );
            }

            ui.add_space(8.0);
            ui.horizontal(|ui| {
                let install_btn = egui::Button::new(
                    RichText::new("  Install Mod & Configure Eden  ")
                        .size(13.5)
                        .strong()
                        .color(Color32::WHITE),
                )
                .fill(ACCENT_BLUE)
                .corner_radius(CornerRadius::same(6))
                .min_size(Vec2::new(220.0, 34.0));

                if ui.add(install_btn).clicked() {
                    match setup::install_mod_and_configure(&self.cfg.eden_exe) {
                        Ok(msg) => {
                            self.banner = Some((false, msg));
                            self.refresh_status();
                        }
                        Err(err) => {
                            self.banner = Some((true, err));
                            self.refresh_status();
                        }
                    }
                }

                if ui.button("Uninstall / Revert Eden Audio").clicked() {
                    match setup::uninstall_mod(&self.cfg.eden_exe) {
                        Ok(msg) => {
                            self.banner = Some((false, msg));
                            self.refresh_status();
                        }
                        Err(err) => {
                            self.banner = Some((true, err));
                            self.refresh_status();
                        }
                    }
                }
            });
        });

        ui.add_space(6.0);

        // Risks & Other Games info card
        card_frame().show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.label(
                RichText::new("Before You Install — Risks & Impact on Other Games")
                    .size(14.0)
                    .strong()
                    .color(Color32::WHITE),
            );
            ui.add_space(4.0);

            bullet(
                ui,
                "Does this affect other Switch games in Eden?",
                "No. The ExeFS mod is scoped strictly to Tears of the Kingdom's Title ID (0100F2C0115B6000), and the custom SVC hooks are never triggered by any other game. Other games continue playing normally through Eden's Spatial bed (or you can switch their Output Engine back to Auto/Cubeb per-game anytime).",
            );
            bullet(
                ui,
                "Requires the patched Eden build:",
                "The TotK SpatialAudio ExeFS mod only works with this patched Eden build. If you ever run TotK on stock/unpatched Eden (or update Eden over it), disable or uninstall the SpatialAudio mod first or TotK will crash on boot.",
            );
            bullet(
                ui,
                "Clean backup & isolation:",
                "Setup automatically backs up your qt-config.ini to qt-config.ini.bak before editing it. For 100% isolation from another Eden install, place a 'user' folder next to your patched eden.exe (portable mode).",
            );
            bullet(
                ui,
                "Windows Spatial Sound required:",
                "In Windows Sound Settings, enable Dolby Atmos for Headphones, Dolby Atmos for Home Theater, DTS:X, or Windows Sonic on your output device before launching.",
            );
        });
    }
}

fn adv_slider(
    ui: &mut egui::Ui,
    label: &str,
    tip: &str,
    value: &mut f32,
    range: std::ops::RangeInclusive<f32>,
    step: f64,
    suffix: &str,
    dirty: &mut bool,
) {
    ui.horizontal(|ui| {
        ui.label(label).on_hover_text(tip);
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            let r = ui
                .add(egui::Slider::new(value, range).step_by(step).suffix(suffix))
                .on_hover_text(tip);
            if r.changed() {
                *dirty = true;
            }
        });
    });
}

fn status_row(ui: &mut egui::Ui, ok: bool, ok_text: &str, missing_text: &str) {
    ui.horizontal(|ui| {
        if ok {
            ui.label(RichText::new("[OK]").color(STATUS_OK).strong());
            ui.label(RichText::new(ok_text).color(TEXT_PRIMARY));
        } else {
            ui.label(RichText::new("[!]").color(STATUS_WARN).strong());
            ui.label(RichText::new(missing_text).color(STATUS_WARN));
        }
    });
}

fn bullet(ui: &mut egui::Ui, title: &str, body: &str) {
    ui.label(RichText::new(format!("- {title}")).strong().size(12.5).color(TEXT_PRIMARY));
    ui.label(RichText::new(body).size(12.0).color(TEXT_MUTED));
    ui.add_space(4.0);
}

fn main() -> eframe::Result<()> {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("TotK Spatial Audio")
            .with_inner_size([660.0, 620.0])
            .with_min_inner_size([560.0, 520.0]),
        ..Default::default()
    };
    eframe::run_native(
        "TotK Spatial Audio",
        options,
        Box::new(|cc| Ok(Box::new(SpatialApp::new(cc)))),
    )
}
