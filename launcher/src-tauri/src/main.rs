// TimeSplitters 2 Native Recomp - Launcher (Tauri). Setzt auf die vorhandenen Paket-Skripte auf:
//   Einrichtung: app/tools/release/first_setup.sh (Linux) bzw. app/toolchain/python + first_setup.py (Windows)
//   Spielen:     app/tools/ts2_run.sh (Linux) bzw. app/tools/release/TS2-Recomp.ps1 -Play (Windows)
// Einstellungen landen in derselben einstellungen.ini wie beim Spielmenü (ESC/F1).
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use serde::Serialize;
use std::collections::BTreeMap;
use std::io::{BufRead, BufReader};
use std::net::{ToSocketAddrs, UdpSocket};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::Mutex;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter, Manager, State};
use tauri_plugin_dialog::DialogExt;
use tauri_plugin_opener::OpenerExt;

mod report;
use report::note;

const REPO_RAW: &str = "https://raw.githubusercontent.com/Destinity13/";
const REPO_API: &str = "https://api.github.com/repos/Destinity13/";
const DEFAULT_PORT: &str = "27713";

struct Launcher {
    root: PathBuf,
    host: Mutex<Option<Child>>,
    game: Mutex<bool>,
    setup: Mutex<bool>,
}

// ---------------------------------------------------------------- Pfade

// 21 Dec 2026 (issue #64, Steam Deck, 1.6.x launcher): taken over again from the launcher of 6 Dec (lost in the 1.6 build).
// Started straight from the AppImage, current_exe() points into the AppImage's temporary read-only mount: the package
// folder was not found ("v?", "Disc: missing", update "Read-only file system", setup exit 127). The real file is $APPIMAGE.
fn self_exe() -> Option<PathBuf> {
    #[cfg(target_os = "linux")]
    if let Some(a) = std::env::var_os("APPIMAGE") {
        let p = PathBuf::from(a);
        if p.is_file() { return p.canonicalize().ok().or(Some(p)); }
    }
    std::env::current_exe().ok().and_then(|p| p.canonicalize().ok())
}

// Started from the AppImage, the game and the setup must not inherit its library paths and settings (bundled OpenSSL 3.0
// next to the system's libssl: "OPENSSL_3.3.0 not found"). Every child process gets the AppImage entries removed.
fn appimage_env(c: &mut Command) {
    let Some(appdir) = std::env::var_os("APPDIR").map(|v| v.to_string_lossy().to_string()).filter(|v| !v.is_empty()) else { return };
    for k in ["PYTHONHOME", "PYTHONPATH", "PYTHONDONTWRITEBYTECODE", "PERLLIB", "QT_PLUGIN_PATH", "GTK_THEME", "GTK_PATH", "GTK_EXE_PREFIX", "GTK_DATA_PREFIX", "GDK_PIXBUF_MODULEDIR", "GDK_PIXBUF_MODULE_FILE", "GIO_MODULE_DIR", "GSETTINGS_SCHEMA_DIR", "LD_PRELOAD", "APPDIR", "APPIMAGE", "ARGV0", "OWD"] {
        c.env_remove(k);
    }
    for (k, v) in std::env::vars() {
        if !v.contains(&appdir) { continue; }
        let rest: Vec<&str> = v.split(':').filter(|e| !e.is_empty() && !e.starts_with(&appdir)).collect();
        if rest.is_empty() || !v.contains(':') { c.env_remove(&k); } else { c.env(&k, rest.join(":")); }
    }
    if std::env::var("PATH").map(|p| p.split(':').all(|e| e.starts_with(&appdir))).unwrap_or(false) { c.env("PATH", "/usr/local/bin:/usr/bin:/bin"); }
}

fn find_root() -> PathBuf {
    if let Ok(r) = std::env::var("TS2_ROOT") {
        if !r.is_empty() {
            return PathBuf::from(r);
        }
    }
    // Windows: canonicalize() returns \\?\C:\... - the compiler and the scripts cannot use that form (include paths fail)
    let exe = self_exe().map(|p| {
        let t = p.to_string_lossy().to_string();
        match t.strip_prefix(r"\\?\") { Some(r) if !r.starts_with("UNC\\") => PathBuf::from(r), _ => p }
    });
    let mut d = exe.as_ref().and_then(|p| p.parent().map(Path::to_path_buf)).unwrap_or_else(|| PathBuf::from("."));
    // Root = the package's app/ folder (the launcher sits one level above it)
    for _ in 0..3 {
        if d.join("app").join("tools").join("release").is_dir() {
            return d.join("app");
        }
        if d.join("tools").join("release").is_dir() {
            return d;
        }
        match d.parent() {
            Some(p) => d = p.to_path_buf(),
            None => break,
        }
    }
    exe.and_then(|p| p.parent().map(Path::to_path_buf)).unwrap_or_else(|| PathBuf::from("."))
}

// ---- RecompLauncher (docs/RECOMPLAUNCHER.md). It starts games with RECOMPLAUNCHER=1 and names the folder where everything the game
// writes belongs (RECOMPLAUNCHER_DATA). Without these variables nothing here does anything.
fn managed() -> bool { std::env::var("RECOMPLAUNCHER").map(|v| v == "1").unwrap_or(false) }
fn managed_data() -> Option<PathBuf> {
    if !managed() { return None; }
    std::env::var_os("RECOMPLAUNCHER_DATA").filter(|v| !v.is_empty()).map(PathBuf::from)
}
// settings, caches and screenshots of the setup and the game: only for the programs started from here, not for this process
fn managed_env(c: &mut Command) {
    let Some(d) = managed_data() else { return };
    let (cfg, cache, shots) = (d.join("config"), d.join("cache"), d.join("screenshots"));
    for x in [&cfg, &cache, &shots] { let _ = std::fs::create_dir_all(x); }
    c.env(if cfg!(windows) { "APPDATA" } else { "XDG_CONFIG_HOME" }, &cfg).env("XDG_CACHE_HOME", &cache);
    if std::env::var_os("PS2XGS_SHOTDIR").is_none() { c.env("PS2XGS_SHOTDIR", &shots); }
}

fn cfg_dir() -> PathBuf {
    #[cfg(windows)]
    let base = std::env::var_os("APPDATA").map(PathBuf::from).unwrap_or_else(|| PathBuf::from("."));
    #[cfg(not(windows))]
    let base = match std::env::var_os("XDG_CONFIG_HOME").filter(|v| !v.is_empty()) {
        Some(x) => PathBuf::from(x),
        None => PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".config"),
    };
    let base = managed_data().map(|d| d.join("config")).unwrap_or(base);
    let d = base.join("ts2-recomp");
    let _ = std::fs::create_dir_all(&d);
    d
}

// Packages built with the English settings file carry the marker app/SETTINGS_EN (the game then uses settings.ini with
// English keys). The UI keeps the internal (German) key names; they are translated here.
const KEYMAP: &[(&str, &str)] = &[
    ("aufloesung", "resolution"), ("bildformat", "aspect"), ("cas_staerke", "cas_strength"), ("farbe", "color_adjust"),
    ("helligkeit", "brightness"), ("kontrast", "contrast"), ("saettigung", "saturation"), ("texturfilter", "texture_filter"),
    ("anisotrop", "anisotropic"), ("vollbild", "fullscreen"), ("fps_anzeige", "show_fps"), ("vibration_staerke", "vibration_strength"),
    ("startmenue", "start_menu"), ("bildrate", "refresh_rate"), ("lautstaerke", "volume"), ("kamera_unschaerfe", "camera_blur"),
    ("nachzieheffekt", "motion_trail"), ("maus_zielen", "mouse_aim"), ("maus_empfindlichkeit", "mouse_sensitivity"),
    ("maus_invertiert", "mouse_invert"), ("maus_zielmodus_dauer", "aim_mode_hold"), ("sprache", "language"),
    ("eingabeanzeige", "show_input"), ("zoom_empfindlichkeit", "zoom_sensitivity"), ("belegung_version", "bindings_version"),
    ("klassische_grafik", "classic_graphics"), ("kantenglaettung", "anti_aliasing"), ("fenster_hz", "display_rate"), ("zwischenbilder", "frame_generation"), ("grafik_api", "renderer_api"), ("eigene_aufloesung", "render_scale"),
    ("effekte", "effects"), ("alles_frei", "unlock_all"), ("pad_modern", "modern_gamepad_aim"), ("pad_tempo", "gamepad_aim_speed"), ("fadenkreuz", "crosshair"), ("zielfernrohr", "scope"), ("online_plus_effekte", "impact_effects"), ("schaden_stoss", "damage_kick"), ("treffermarker", "hit_markers"), ("treffer_klang", "hit_sound"), ("blickwinkel_max", "pitch_limit"), ("texturpakete", "texture_packs"), ("online_passwort", "online_password"), ("online_favoriten", "online_favorites"),
    ("treffer_toenung", "hit_tint"), ("lebensbogen", "health_arc"), ("weiche_schnitte", "soft_cuts"), ("leicht_plus", "extended_easy"), ("menue_taste", "menu_key"), ("fruehere_stimmen", "earlier_voices"), ("mapmaker_gegner", "mapmaker_spawns"), ("auto_ziel", "auto_aim"), ("ruhiges_fadenkreuz", "steady_crosshair"), ("fadenkreuz_immer", "crosshair_always"), ("leben_unendlich", "infinite_health"), ("ruestung_unendlich", "infinite_armor"), ("munition_unendlich", "infinite_ammo"),   // ported from the old launcher (12 Dec)
    ("texturqualitaet", "texture_quality"),   // 13 Dec: own renderer texture quality
];
const FXMAP: &[(&str, &str)] = &[("aus", "off"), ("klar", "clear"), ("filmisch", "cinematic")];

// 30 Dec 2026 (GitHub #68: the options of the launcher did nothing, F1 in the game worked): the packages 1.1.0 to 1.3.3 had the marker,
// later ones do not, and an update never deletes a file. With the old marker the launcher went on writing settings.ini while the game
// reads einstellungen.ini. The start script decides now: only when it tells the game to use settings.ini the marker counts.
fn english(root: &Path) -> bool {
    root.join("SETTINGS_EN").is_file()
        && [root.join("tools").join("release").join("TS2-Recomp.ps1"), root.join("tools").join("ts2_run.sh"), root.join("tools").join("ts2_starten.sh")]
            .iter().any(|p| std::fs::read_to_string(p).map(|t| t.contains("PS2XGS_CFG_EN")).unwrap_or(false))
}
// the old marker goes away, so that no older launcher falls for it again
fn drop_old_marker(root: &Path) {
    let m = root.join("SETTINGS_EN");
    if m.is_file() && !english(root) && std::fs::remove_file(&m).is_ok() { note(root, "old marker SETTINGS_EN removed (GitHub #68): the options go into the file the game reads"); }
}

fn to_internal(k: &str, v: &str) -> (String, String) {
    let k2 = KEYMAP.iter().find(|(_, e)| *e == k).map(|(d, _)| *d).unwrap_or(k);
    let v2 = if k2 == "effekte" { FXMAP.iter().find(|(_, e)| *e == v).map(|(d, _)| *d).unwrap_or(v) } else { v };
    (k2.to_string(), v2.to_string())
}

fn to_file(k: &str, v: &str, en: bool) -> (String, String) {
    if !en {
        return (k.to_string(), v.to_string());
    }
    let v2 = if k == "effekte" { FXMAP.iter().find(|(d, _)| *d == v).map(|(_, e)| *e).unwrap_or(v) } else { v };
    let k2 = KEYMAP.iter().find(|(d, _)| *d == k).map(|(_, e)| *e).unwrap_or(k);
    (k2.to_string(), v2.to_string())
}

fn ini_path(root: &Path) -> PathBuf {
    cfg_dir().join(if english(root) { "settings.ini" } else { "einstellungen.ini" })
}

// File to read: the current one, or the older German file when the new one does not exist yet
fn ini_read_path(root: &Path) -> PathBuf {
    let p = ini_path(root);
    if p.is_file() { p } else { cfg_dir().join("einstellungen.ini") }
}


// 17 Dec 2026 (Discord #help "program not found"): "powershell" was looked up through PATH; on PCs where PATH misses the
// Windows PowerShell folder, starting the game failed with "program not found" although the setup (bundled Python) worked.
// Now the full path under %SystemRoot% first, then PowerShell 7 (pwsh), then the plain name as before.
fn powershell_cmd() -> Command {
    if cfg!(windows) {
        let root = std::env::var_os("SystemRoot").or_else(|| std::env::var_os("windir")).map(std::path::PathBuf::from).unwrap_or_else(|| std::path::PathBuf::from("C:\\Windows"));
        let full = root.join("System32").join("WindowsPowerShell").join("v1.0").join("powershell.exe");
        if full.is_file() {
            return Command::new(full);
        }
        for p in [std::env::var_os("ProgramFiles").map(|d| std::path::PathBuf::from(d).join("PowerShell").join("7").join("pwsh.exe"))].into_iter().flatten() {
            if p.is_file() {
                return Command::new(p);
            }
        }
    }
    Command::new("powershell")
}

fn hide_console(_c: &mut Command) {
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        _c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
}

fn exe_name(n: &str) -> String {
    if cfg!(windows) { format!("{n}.exe") } else { n.to_string() }
}

// ---------------------------------------------------------------- Status

#[derive(Serialize)]
struct Status {
    platform: String,
    version: String,
    ready: bool,
    build: String,
    launcher: String,
    region: String,
    stale: bool,
    managed: bool,   // started by RecompLauncher: it installs the updates
}

// region of the set-up disc ("USA" or "PAL"), written by the setup to build/region.txt; empty before the first setup.
// 22 Dec 2026 (review): taken over again from the launcher of 1.5.5. The 1.6 redesign had lost it, so the launcher never
// knew a PAL disc and the "Game language" choice (English, French, German, Spanish, Italian) was never shown.
fn disc_region(root: &Path) -> String {
    std::fs::read_to_string(root.join("build").join("region.txt")).ok()
        .and_then(|s| s.lines().next().map(|l| l.trim().to_string()))
        .filter(|r| r == "USA" || r == "PAL").unwrap_or_default()
}

// 22 Dec 2026 (review): an update that needs the game linked again leaves this marker until the setup has finished. When
// the launcher is closed in between, the old game binary would start with the new files (1.5.5 guarded this by file
// times; the marker cannot be fooled by a copied folder).
fn relink_marker(root: &Path) -> PathBuf { root.join("build").join("relink_needed.txt") }

// Somebody else replaced the files of the package (RecompLauncher, QuiverLauncher, a new package copied over the old folder): the game was
// built from the ones before. first_setup writes build/ts2/BUILT_FOR = "<BUILD_ID of the package> <SHA-1 of the disc's program>" when a
// build has finished. No BUILT_FOR next to a BUILD_ID = built by a version before 1.6.8 (30 Dec 2026, GitHub #66: a 1.5.5 game with the
// files of 1.6.8, nobody noticed). A folder without BUILD_ID (development) is never checked.
fn built_for_another_package(root: &Path) -> bool {
    let first = |p: PathBuf| std::fs::read_to_string(p).ok().and_then(|s| s.split_whitespace().next().map(str::to_string));
    match (first(root.join("BUILD_ID")), first(root.join("build").join("ts2").join("BUILT_FOR"))) { (Some(a), b) => b.as_ref() != Some(&a), _ => false }
}

fn platform() -> String {
    if cfg!(windows) {
        return "windows".into();
    }
    let vend = std::fs::read_to_string("/sys/devices/virtual/dmi/id/board_vendor").unwrap_or_default();
    if vend.starts_with("Valve") || std::env::var("SteamDeck").map(|v| v == "1").unwrap_or(false) {
        "steamdeck".into()
    } else {
        "linux".into()
    }
}

fn game_version(root: &Path) -> String {
    if let Ok(v) = std::fs::read_to_string(root.join("..").join("VERSION")) {
        let v = v.trim();
        if !v.is_empty() {
            return v.trim_start_matches('v').to_string();
        }
    }
    // Fallback: Paketordner "TS2-Recomp-<version>-linux-x86_64"
    let name = root.parent().and_then(|p| p.file_name()).map(|n| n.to_string_lossy().to_string()).unwrap_or_default();
    if let Some(rest) = name.strip_prefix("TS2-Recomp-") {
        if let Some(i) = rest.find("-linux").or_else(|| rest.find("-windows")) {
            return rest[..i].to_string();
        }
    }
    "?".into()
}

fn current_build(root: &Path) -> Option<String> {
    let n = std::fs::read_to_string(root.join("build").join("ts2").join("CURRENT")).ok()?;
    let n = n.trim().to_string();
    let bin = root.join("build").join("ts2").join(exe_name(&format!("ps2EntryRunner_{n}")));
    bin.is_file().then_some(n)
}

#[tauri::command]
fn status(st: State<Launcher>) -> Status {
    let b = current_build(&st.root);
    Status {
        platform: platform(),
        version: game_version(&st.root),
        ready: b.is_some(),
        build: b.unwrap_or_default(),
        launcher: env!("CARGO_PKG_VERSION").into(),
        region: disc_region(&st.root),
        stale: relink_marker(&st.root).is_file() || built_for_another_package(&st.root),
        managed: managed(),
    }
}

// ---------------------------------------------------------------- Einstellungen

// Schlüssel, die der Launcher schreiben darf (gleiche Namen wie im Spielmenü, Bridge.cpp Cfg::load/save)
const KEYS: &[&str] = &[
    "aufloesung", "bildformat", "bildformat_v2", "alles_frei", "pad_modern", "pad_tempo", "fxaa", "cas", "cas_staerke", "dithering", "tv_shader", "farbe", "helligkeit", "kontrast",
    "saettigung", "texturfilter", "anisotrop", "vollbild", "fps_anzeige", "vibration", "vibration_staerke", "vsync",
    "lautstaerke", "kamera_unschaerfe", "nachzieheffekt", "startmenue", "effekte", "trilinear", "hd_text", "maus_zielen",
    "maus_empfindlichkeit", "maus_invertiert", "maus_zielmodus_dauer", "sprache", "eingabeanzeige", "zoom_empfindlichkeit", "fadenkreuz", "blickwinkel_max",
    "zielfernrohr", "online_plus_effekte", "schaden_stoss", "treffermarker", "treffer_klang",
    "klassische_grafik", "kantenglaettung", "fenster_hz", "zwischenbilder", "fsr", "grafik_api", "eigene_aufloesung",
    "texturpakete", "online_server", "online_name", "online_anonym", "online_passwort", "online_favoriten",
    // 31 Dec 2026: the server page remembers what was typed (direct addresses, the own server's name, password, size)
    "online_direkt", "online_host_name", "online_host_passwort", "online_host_max", "online_host_bleibt", "maus_mit_pad",
    // ported from the old launcher (12 Dec): settings the redesign had dropped
    "texturqualitaet", "ziel_aufloesung", "fsr_leistung", "fadenkreuz_immer", "muendungsfeuer", "explosionen", "auto_ziel", "ruhiges_fadenkreuz", "leben_unendlich", "ruestung_unendlich", "munition_unendlich", "treffer_toenung", "lebensbogen", "weiche_schnitte", "more_arcade_maps", "planet_x_arcade", "chicago_spawns", "more_characters", "restored_names", "more_modes", "thief_teams", "virus_until_all", "skating", "gothic_tileset", "deagle_texture", "story_enemies", "mapmaker_story_coop", "leicht_plus", "fruehere_stimmen", "mapmaker_gegner", "menue_taste", "mapmaker_big_budget",
];

#[derive(Serialize, serde::Deserialize, Clone)]
struct StartOpts {
    widescreen: bool,
    fullscreen: bool,
    letterbox: bool,
    renderer: String,
    // installed editions: "original", "onlineplus" or "both"; edition = the one the Play button starts
    #[serde(default = "ed_default")]
    editions: String,
    #[serde(default = "ed_default")]
    edition: String,
    // PAL: language of the game itself (ported from the old launcher, 12 Dec)
    #[serde(default = "gl_default")]
    game_lang: String,
}
fn ed_default() -> String { "original".into() }
fn gl_default() -> String { "en".into() }
fn gl_ok(v: &str) -> bool { ["en", "fr", "de", "es", "it"].contains(&v) }

#[derive(Serialize)]
struct Settings {
    ini: BTreeMap<String, String>,
    start: StartOpts,
}

fn read_kv(p: &Path) -> BTreeMap<String, String> {
    let mut m = BTreeMap::new();
    if let Ok(t) = std::fs::read_to_string(p) {
        for l in t.lines() {
            let l = l.trim_end_matches('\r');
            if l.starts_with('#') || l.starts_with("taste_") || l.starts_with("key_") {
                continue;
            }
            if let Some((k, v)) = l.split_once('=') {
                let (k, v) = to_internal(k.trim(), v);
                m.insert(k, v);
            }
        }
    }
    m
}

fn read_start(root: &Path) -> StartOpts {
    let kv = read_kv(&cfg_dir().join("launcher.conf"));
    let on = |k: &str, d: bool| kv.get(k).map(|v| v.trim() == "1").unwrap_or(d);
    let renderer = std::fs::read_to_string(root.join("build").join("renderer.txt"))
        .ok()
        .map(|s| s.trim().to_string())
        .filter(|s| s == "3" || s == "14")
        .unwrap_or_else(|| "3".into());
    StartOpts {
        widescreen: on("TS2_WIDESCREEN", true),
        fullscreen: on("PS2XGS_FULLSCREEN", false),
        letterbox: on("TS2_LETTERBOX", false),
        renderer,
        editions: kv.get("TS2_EDITIONEN").map(|v| v.trim().to_string()).filter(|v| v == "original" || v == "onlineplus" || v == "both").unwrap_or_else(ed_default),
        edition: kv.get("TS2_EDITION").map(|v| v.trim().to_string()).filter(|v| v == "original" || v == "onlineplus").unwrap_or_else(ed_default),
        game_lang: kv.get("TS2_GAME_LANGUAGE").map(|v| v.trim().to_string()).filter(|v| gl_ok(v)).unwrap_or_else(gl_default),
    }
}

// Profiles: complete copies of the settings file in <settings dir>/profiles/<name>.ini, the same folder the game menu
// (Crystal Cut tab) uses, so a profile saved in one place shows up in the other. (Ported from the old launcher, 12 Dec.)
fn profile_dir() -> PathBuf { let d = cfg_dir().join("profiles"); let _ = std::fs::create_dir_all(&d); d }
fn profile_name(n: &str) -> Result<String, String> {
    let o: String = n.chars().filter(|c| c.is_alphanumeric() || *c == '-' || *c == '_' || *c == ' ').take(40).collect();
    let o = o.trim().to_string();
    if o.is_empty() { Err("invalid profile name".into()) } else { Ok(o) }
}
#[tauri::command]
fn profile_list() -> Vec<String> {
    let mut v: Vec<String> = std::fs::read_dir(profile_dir()).map(|r| r.filter_map(|e| e.ok()).filter_map(|e| {
        let p = e.path(); if p.extension().map(|x| x == "ini").unwrap_or(false) { p.file_stem().map(|s| s.to_string_lossy().to_string()) } else { None }
    }).collect()).unwrap_or_default();
    v.sort(); v
}
#[tauri::command]
fn profile_save(st: State<Launcher>, name: String) -> Result<(), String> {
    let n = profile_name(&name)?;
    std::fs::copy(ini_read_path(&st.root), profile_dir().join(format!("{n}.ini"))).map(|_| ()).map_err(|e| e.to_string())
}
#[tauri::command]
fn profile_load(st: State<Launcher>, name: String) -> Result<(), String> {
    let n = profile_name(&name)?;
    let text = std::fs::read_to_string(profile_dir().join(format!("{n}.ini"))).map_err(|e| e.to_string())?;
    write_atomic(&ini_path(&st.root), &text)
}
#[tauri::command]
fn profile_delete(name: String) -> Result<(), String> {
    let n = profile_name(&name)?;
    std::fs::remove_file(profile_dir().join(format!("{n}.ini"))).map_err(|e| e.to_string())
}

// 23 Dec 2026 (code check): the game's own menu saves the settings file from its key list; the launcher's "target resolution"
// and "FSR performance" are not in it and were lost there, so "Auto" turned into a fixed step after the first change in the
// game. The launcher keeps the two in a file of its own, with the render scale and FSR step they stood for: they are taken
// back as long as nobody chose another step in the game since. (The game reads the same file for its resolution guard.)
const TARGET_KEYS: [&str; 4] = ["ziel_aufloesung", "fsr_leistung", "eigene_aufloesung", "fsr"];
// Same for the other launcher settings the game menu does not know: they come back whenever the file has lost them.
const KEPT_KEYS: [&str; 7] = ["texturqualitaet", "online_anonym", "online_direkt", "online_host_name", "online_host_passwort", "online_host_max", "online_host_bleibt"];
fn target_file() -> PathBuf { cfg_dir().join("launcher_target.txt") }
fn target_restore(ini: &mut BTreeMap<String, String>, kept: &BTreeMap<String, String>) {
    for k in KEPT_KEYS { if let (false, Some(v)) = (ini.contains_key(k), kept.get(k)) { ini.insert(k.into(), v.clone()); } }
    if ini.contains_key("ziel_aufloesung") { return; }
    let same = |k: &str| {
        let z = |m: &BTreeMap<String, String>| m.get(k).and_then(|v| v.trim().parse::<i32>().ok()).unwrap_or(0);
        z(ini) == z(kept)
    };
    if !same("eigene_aufloesung") || !same("fsr") { return; }
    for k in ["ziel_aufloesung", "fsr_leistung"] { if let Some(v) = kept.get(k) { ini.insert(k.into(), v.clone()); } }
}
fn target_text(ini: &BTreeMap<String, String>) -> Option<String> {
    if !ini.contains_key("ziel_aufloesung") && !KEPT_KEYS.iter().any(|k| ini.contains_key(*k)) { return None; }
    Some(TARGET_KEYS.iter().chain(KEPT_KEYS.iter()).filter_map(|k| ini.get(*k).map(|v| format!("{k}={}\n", v.replace(['\r', '\n'], " ")))).collect())
}

#[tauri::command]
fn settings_load(st: State<Launcher>) -> Settings {
    let mut ini = read_kv(&ini_read_path(&st.root));
    target_restore(&mut ini, &read_kv(&target_file()));
    Settings { ini, start: read_start(&st.root) }
}

fn write_atomic(p: &Path, text: &str) -> Result<(), String> {
    let tmp = p.with_extension("tmp");
    std::fs::write(&tmp, text).map_err(|e| format!("{}: {e}", p.display()))?;
    std::fs::rename(&tmp, p).map_err(|e| format!("{}: {e}", p.display()))
}

#[tauri::command]
fn settings_save(st: State<Launcher>, ini: BTreeMap<String, String>, start: StartOpts) -> Result<(), String> {
    let target = target_text(&ini);
    // Nur bekannte Schlüssel, einzeilig; alles andere in der Datei (Tastenbelegung, Kommentare) bleibt unverändert
    let mut todo: BTreeMap<String, String> = ini
        .into_iter()
        .filter(|(k, _)| KEYS.contains(&k.as_str()))
        .map(|(k, v)| { let n = if k == "online_favoriten" || k == "online_direkt" { 2000 } else { 200 }; (k, v.replace(['\r', '\n'], " ").chars().take(n).collect()) })   // (23 Dec: the server favourites are a list, 200 characters cut it after about ten entries)
        .collect();
    // the game menu moves old 16:9 defaults to "fits any screen" once; a choice saved here counts as made
    todo.insert("bildformat_v2".into(), "1".into());
    let en = english(&st.root);
    let p = ini_path(&st.root);
    let old = std::fs::read_to_string(ini_read_path(&st.root)).unwrap_or_default();
    let mut out = String::new();
    for l in old.lines() {
        if l.starts_with('#') {
            if !(en && l.contains("Einstellungen")) {
                out.push_str(l);
                out.push('\n');
            }
            continue;
        }
        let Some((k, v)) = l.split_once('=') else { continue };
        // key bindings and unknown lines are carried over; only the key name follows the file's language
        if let Some(n) = k.strip_prefix("taste_").or_else(|| k.strip_prefix("key_")) {
            out.push_str(&format!("{}{n}={v}\n", if en { "key_" } else { "taste_" }));
            continue;
        }
        let (ik, iv) = to_internal(k.trim(), v);
        let val = todo.remove(&ik).unwrap_or(iv);
        let (fk, fv) = to_file(&ik, &val, en);
        out.push_str(&format!("{fk}={fv}\n"));
    }
    if old.is_empty() || en && !out.starts_with('#') {
        out.insert_str(0, "# ts2-recomp - settings (launcher and game menu, ESC/F1)\n");
    }
    for (k, v) in todo {
        let (fk, fv) = to_file(&k, &v, en);
        out.push_str(&format!("{fk}={fv}\n"));
    }
    write_atomic(&p, &out)?;
    if let Some(z) = target { let _ = write_atomic(&target_file(), &z); }

    let b = |x: bool| if x { "1" } else { "0" };
    write_atomic(
        &cfg_dir().join("launcher.conf"),
        &format!(
            "TS2_WIDESCREEN={}\nPS2XGS_FULLSCREEN={}\nTS2_LETTERBOX={}\nTS2_EDITIONEN={}\nTS2_EDITION={}\nTS2_GAME_LANGUAGE={}\n",
            b(start.widescreen),
            b(start.fullscreen),
            b(start.letterbox),
            if ["original", "onlineplus", "both"].contains(&start.editions.as_str()) { start.editions.as_str() } else { "original" },
            if start.edition == "onlineplus" { "onlineplus" } else { "original" },
            if gl_ok(&start.game_lang) { start.game_lang.as_str() } else { "en" }
        ),
    )?;
    if cfg!(windows) && (start.renderer == "3" || start.renderer == "14") {
        let _ = std::fs::create_dir_all(st.root.join("build"));
        write_atomic(&st.root.join("build").join("renderer.txt"), &format!("{}\n", start.renderer))?;
    }
    Ok(())
}

// ---------------------------------------------------------------- Einrichtung

#[tauri::command]
async fn pick_iso(app: AppHandle) -> Option<String> {
    let f = app
        .dialog()
        .file()
        .set_title("TimeSplitters 2 (USA) – SLUS-20314")
        .add_filter("PS2 disc image (*.iso)", &["iso", "ISO"])
        .blocking_pick_file()?;
    f.into_path().ok().map(|p| p.to_string_lossy().to_string())
}

#[derive(Serialize, Clone)]
struct Ev {
    kind: &'static str,
    value: String,
}

fn setup_command(root: &Path, iso: &str) -> Command {
    let mut c = if cfg!(windows) {
        let mut c = Command::new(root.join("toolchain").join("python").join("python.exe"));
        c.arg(root.join("tools").join("release").join("first_setup.py"));
        c
    } else {
        let mut c = Command::new("bash");
        appimage_env(&mut c);
        c.arg(root.join("tools").join("release").join("first_setup.sh"));
        c
    };
    c.arg(iso).current_dir(root).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null());
    managed_env(&mut c);
    hide_console(&mut c);
    c
}

// `TS2-Launcher --prepare --game=<iso>` (for launchers): the setup without a window. "progress 0.42 text" while it works,
// "wrong-input game <reason>" when the disc image is not the right one, the reason in plain words last. Exit code 0 = ready to play.
fn headless_prepare(root: &Path, iso: &str) -> i32 {
    use std::io::Write;
    let say = |t: String| { let mut o = std::io::stdout(); let _ = writeln!(o, "{t}"); let _ = o.flush(); };
    if iso.is_empty() { say("No disc image given: --prepare --game=<TimeSplitters 2 .iso>".into()); return 2; }
    let mut c = setup_command(root, iso);
    c.env("TS2_KEEP_BUILD", "1");
    let mut ch = match c.spawn() { Ok(ch) => ch, Err(e) => { say(format!("The setup could not be started: {e}")); return 1; } };
    let (mut pct, mut step, mut err, mut ok) = (0u32, "Starting".to_string(), String::new(), false);
    if let Some(out) = ch.stdout.take() {
        for l in BufReader::new(out).lines().map_while(Result::ok) {
            let l = l.trim_end().to_string();
            if let Some(v) = l.strip_prefix("PROGRESS ") { pct = v.trim().parse().unwrap_or(pct); }
            else if let Some(v) = l.strip_prefix("STEP ") { step = v.to_string(); }
            else if let Some(v) = l.strip_prefix("ERROR ") { err = v.to_string(); continue; }
            else if l == "DONE" { ok = true; continue; }
            else { if !l.is_empty() { say(l); } continue; }
            say(if pct >= 100 { format!("progress 1 {step}") } else { format!("progress 0.{pct:02} {step}") });
        }
    }
    let code = ch.wait().ok().and_then(|s| s.code()).unwrap_or(-1);
    if ok { let _ = std::fs::remove_file(relink_marker(root)); return 0; }
    if ["This is not TimeSplitters 2", "Wrong disc version", "Cannot read ISO", "ISO not found"].iter().any(|a| err.starts_with(a)) { say(format!("wrong-input game {err}")); }
    say(if err.is_empty() { format!("The setup stopped without a message (code {code}). The log is app/build/setup.log") } else { err });
    1
}

#[tauri::command]
fn setup_start(app: AppHandle, st: State<Launcher>, iso: String) -> Result<(), String> {
    {
        let mut s = st.setup.lock().unwrap();
        if *s {
            return Err("setup already running".into());
        }
        if UPDATING.load(std::sync::atomic::Ordering::SeqCst) { return Err("update is running".into()); }
        *s = true;
    }
    let root = st.root.clone();
    iso_merken(&iso);
    let again = current_build(&root).is_some();
    std::thread::spawn(move || {
        let emit = |kind: &'static str, value: String| {
            let _ = app.emit("setup", Ev { kind, value });
        };
        let mut c = setup_command(&root, &iso);
        if again {
            c.env("TS2_FRESH", "1");
        }
        let (mut ok, mut err) = (false, String::new());
        let t0 = Instant::now();
        note(&root, &format!("setup: start{}", if again { " (the game is built again)" } else { "" }));
        match c.spawn() {
            Ok(mut ch) => {
                if let Some(out) = ch.stdout.take() {
                    for line in BufReader::new(out).lines().map_while(Result::ok) {
                        let l = line.trim_end();
                        if let Some(v) = l.strip_prefix("PROGRESS ") {
                            emit("pct", v.trim().into());
                        } else if let Some(v) = l.strip_prefix("STEP ") {
                            note(&root, &format!("setup: {v} (after {} s)", t0.elapsed().as_secs()));
                            emit("step", v.into());
                        } else if let Some(v) = l.strip_prefix("ERROR ") {
                            err = v.into();
                            emit("line", l.into());
                        } else if l == "DONE" {
                            ok = true;
                        } else if !l.is_empty() {
                            emit("line", l.into());
                        }
                    }
                }
                let code = ch.wait().ok().and_then(|s| s.code()).unwrap_or(-1);
                if !ok && err.is_empty() {
                    err = format!("exit code {code}");
                }
            }
            Err(e) => err = e.to_string(),
        }
        if ok {
            let _ = std::fs::remove_file(relink_marker(&root));
            note(&root, &format!("setup: finished after {} s", t0.elapsed().as_secs()));
            emit("done", String::new());
        } else {
            note(&root, &format!("setup: FAILED after {} s: {err}", t0.elapsed().as_secs()));
            emit("tail", report::clean(&log_tail(&root.join("build").join("setup.log"), 30), &[]));
            emit("error", err);
        }
        *app.state::<Launcher>().setup.lock().unwrap() = false;
    });
    Ok(())
}


// ---------------------------------------------------------------- Automatische Updates
// Each release carries per platform update-<plat>.json (version, flags, every updatable file with SHA-256) and
// update-<plat>.zip (the files, paths relative to the package folder). The launcher only replaces files whose hash
// differs, verifies every file before it is put in place and never touches the player's data:
// savedata/ (memory cards), app/build/ (the game built from the player's disc), app/elf/ and the settings in the
// user config folder. Before installing, savedata/ and the config files are copied to <config>/backups/<time>/
// (the newest three are kept). "rebuild": the game has to be linked again (setup runs with the remembered disc image);
// "critical": a full new setup is required - the launcher asks first.
const REPO_NAME: &str = "Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck";

#[derive(serde::Deserialize, Serialize, Clone)]
struct UpdFile { path: String, sha256: String, #[serde(default)] size: u64, #[serde(default)] mode: u32 }
#[derive(serde::Deserialize, Serialize, Clone)]
struct UpdManifest {
    version: String,
    #[serde(default)] critical: bool,
    #[serde(default)] rebuild: bool,
    #[serde(default)] notes: String,
    #[serde(default)] delta: Vec<String>,
    files: Vec<UpdFile>,
}
#[derive(Serialize, Default)]
struct UpdInfo { available: bool, version: String, critical: bool, rebuild: bool, changed: usize, bytes: u64, notes: String, error: String }

struct UpdState { manifest: Option<UpdManifest>, zip_url: String, delta_url: String, changed: Vec<UpdFile> }
// 22 Dec 2026 (review): true while an update is being downloaded and installed; Play and Setup wait for it
static UPDATING: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
static UPD: Mutex<UpdState> = Mutex::new(UpdState { manifest: None, zip_url: String::new(), delta_url: String::new(), changed: Vec::new() });

fn upd_plat() -> &'static str { if cfg!(windows) { "windows" } else { "linux" } }

fn http_get(url: &str, limit: u64) -> Result<Vec<u8>, String> { http_get_cb(url, limit, &|_, _| {}) }

// 22 Dec 2026 (review): taken over again from the launcher of 1.5.5 (lost in the 1.6 redesign). The redesign had one overall
// limit of 120 s for the whole download: the update package is 144 MB (Windows) / 220 MB (Linux), so every line slower than
// about 10 / 15 Mbit/s ended in "timed out" and the update never installed.
// No overall time limit: the connection may take 20 s, every single read 60 s - a dead line still ends the download.
fn http_get_cb(url: &str, limit: u64, cb: &dyn Fn(u64, u64)) -> Result<Vec<u8>, String> {
    let ok = url.starts_with(&format!("https://api.github.com/repos/{REPO_NAME}/"))
        || url.starts_with(&format!("https://github.com/{REPO_NAME}/releases/download/"));
    if !ok { return Err("url not allowed".into()); }
    let agent = ureq::AgentBuilder::new().timeout_connect(Duration::from_secs(20)).timeout_read(Duration::from_secs(60)).build();
    let r = agent.get(url)
        .set("User-Agent", concat!("TS2-Launcher/", env!("CARGO_PKG_VERSION")))
        .set("Accept", if url.contains("api.github.com") { "application/vnd.github+json" } else { "application/octet-stream" })
        .call()
        .map_err(|e| e.to_string())?;
    let total: u64 = r.header("Content-Length").and_then(|x| x.parse().ok()).unwrap_or(0);
    let mut v = Vec::with_capacity(total.min(limit) as usize);
    use std::io::Read;
    let mut rd = r.into_reader().take(limit);
    let mut buf = vec![0u8; 256 * 1024];
    let mut last = Instant::now();
    cb(0, total);
    loop {
        let n = rd.read(&mut buf).map_err(|e| e.to_string())?;
        if n == 0 { break; }
        v.extend_from_slice(&buf[..n]);
        if last.elapsed() >= Duration::from_millis(250) { cb(v.len() as u64, total); last = Instant::now(); }
    }
    cb(v.len() as u64, total);
    // a connection that ends early must not look like a finished download
    if total > 0 && (v.len() as u64) < total.min(limit) { return Err(format!("download incomplete ({} of {} bytes)", v.len(), total)); }
    Ok(v)
}

fn sha256_hex(data: &[u8]) -> String {
    use sha2::{Digest, Sha256};
    let d = Sha256::digest(data);
    d.iter().map(|b| format!("{b:02x}")).collect()
}

// "1.1.0" > "1.1.0-dev7" > "1.1.0-dev6" > "1.0.1"
fn ver_key(v: &str) -> (Vec<u64>, u64) {
    let v = v.trim().trim_start_matches('v');
    // pre-release part: "rc24", "dev3", "beta2" or "beta2c" (18 Dec 2026: beta letters count, so beta2d is newer than beta2c)
    let vor_wert = |r: &str| -> u64 {
        let r = r.trim_start_matches("dev").trim_start_matches("rc").trim_start_matches("beta");
        let ziffern: String = r.chars().take_while(|c| c.is_ascii_digit()).collect();
        let buchstabe = r[ziffern.len()..].chars().next().filter(|c| c.is_ascii_lowercase()).map(|c| c as u64 - 'a' as u64 + 1).unwrap_or(0);
        ziffern.parse::<u64>().unwrap_or(0) * 100 + buchstabe
    };
    let (basis, vor) = match v.split_once('-') { Some((b, r)) => (b, vor_wert(r)), None => (v, u64::MAX) };
    // 22 Dec 2026 (review): "1.6.6a" counted as 1.6.0 (the part "6a" is no number), so a letter release would never have
    // been offered as an update. Each part is its number times 100 plus the letter (a = 1): 1.6.6 < 1.6.6a < 1.6.6b < 1.6.7.
    let teil = |x: &str| -> u64 {
        let ziffern: String = x.chars().take_while(|c| c.is_ascii_digit()).collect();
        let buchstabe = x[ziffern.len()..].chars().next().filter(|c| c.is_ascii_lowercase()).map(|c| c as u64 - 'a' as u64 + 1).unwrap_or(0);
        ziffern.parse::<u64>().unwrap_or(0) * 100 + buchstabe
    };
    (basis.split('.').map(teil).collect(), vor)
}
fn ver_newer(a: &str, b: &str) -> bool {
    let ((x, xv), (y, yv)) = (ver_key(a), ver_key(b));
    for i in 0..x.len().max(y.len()) {
        let (p, q) = (x.get(i).copied().unwrap_or(0), y.get(i).copied().unwrap_or(0));
        if p != q { return p > q; }
    }
    xv > yv
}

// a manifest path must stay inside the package and outside the player's data
fn upd_path_ok(p: &str) -> bool {
    let p = p.replace('\\', "/");
    !(p.is_empty() || p.starts_with('/') || p.contains("..") || p.contains(':')
        || p.starts_with("savedata") || p.starts_with("app/build") || p.starts_with("app/elf") || p.starts_with("app/disc"))
}

// files of the manifest that are missing or different in this installation
fn changed_files(pkg: &Path, m: &UpdManifest) -> Vec<UpdFile> {
    m.files.iter().filter(|f| upd_path_ok(&f.path)).filter(|f| {
        std::fs::read(pkg.join(&f.path)).map(|d| sha256_hex(&d) != f.sha256).unwrap_or(true)
    }).cloned().collect()
}

// `TS2-Launcher --update-from <update-*.json> <update-*.zip>` (tests; taken over again from the launcher of 1.5.5): installs an
// update from local files with the launcher's own code (same file comparison, save backup, verify and install step as the
// Update button). Result in app/build/launcher_update.txt, exit code 0 = installed.
fn headless_update(root: &Path, json: &str, zip: &str) -> i32 {
    let mut log = String::new();
    let r = (|| -> Result<String, String> {
        let m: UpdManifest = serde_json::from_slice(&std::fs::read(json).map_err(|e| format!("{json}: {e}"))?).map_err(|e| e.to_string())?;
        let local = game_version(root);
        let pkg = pkg_dir(root);
        let changed = changed_files(&pkg, &m);
        log.push_str(&format!("local {local} | package {} | newer {} | changed {} of {} | critical {} rebuild {}\n", m.version, ver_newer(&m.version, &local), changed.len(), m.files.len(), m.critical, m.rebuild));
        let b = backup_saves(root)?;
        log.push_str(&format!("backup {} entries\n", std::fs::read_dir(&b).map(|r| r.count()).unwrap_or(0)));
        let data = std::fs::read(zip).map_err(|e| format!("{zip}: {e}"))?;
        let neu = install_core(&pkg, &m, data, &changed, &|_, _| {})?;
        let rest = changed_files(&pkg, &m).len();
        if rest != 0 { return Err(format!("{rest} files still differ after the install")); }
        Ok(format!("OK version {} | launcher replaced {} | files still different 0", game_version(root), neu))
    })();
    let (code, line) = match r { Ok(t) => (0, t), Err(e) => (1, format!("ERROR {e}")) };
    log.push_str(&line); log.push('\n');
    let _ = std::fs::create_dir_all(root.join("build"));
    let _ = std::fs::write(root.join("build").join("launcher_update.txt"), &log);
    print!("{log}");
    code
}

fn pkg_dir(root: &Path) -> PathBuf { root.parent().map(Path::to_path_buf).unwrap_or_else(|| root.to_path_buf()) }

#[tauri::command]
async fn update_check(st: State<'_, Launcher>) -> Result<UpdInfo, String> {
    let root = st.root.clone();
    if managed() { return Ok(UpdInfo::default()); }   // RecompLauncher installs the updates
    let log_root = root.clone();
    tauri::async_runtime::spawn_blocking(move || {
        let mut info = UpdInfo::default();
        // 18 Dec 2026 (user: the next updates come through the beta client by themselves): a beta installation looks at the
        // newest release with an update package, pre-releases included; a stable one keeps following "latest" only
        let local0 = game_version(&root);
        let ist_beta = local0.contains("-beta");
        let url = if ist_beta { format!("https://api.github.com/repos/{REPO_NAME}/releases?per_page=20") } else { format!("https://api.github.com/repos/{REPO_NAME}/releases/latest") };
        let rel = match http_get(&url, 8_000_000) {
            Ok(v) => v, Err(e) => { info.error = e; return info; }
        };
        let rel: serde_json::Value = match serde_json::from_slice(&rel) { Ok(v) => v, Err(e) => { info.error = e.to_string(); return info; } };
        let rel = if ist_beta {
            let hat_paket = |r: &serde_json::Value| r["assets"].as_array().map(|a| a.iter().any(|x| x["name"].as_str() == Some(&format!("update-{}.json", upd_plat())))).unwrap_or(false);
            let mut best: Option<serde_json::Value> = None;
            for r in rel.as_array().cloned().unwrap_or_default() {
                if r["draft"].as_bool().unwrap_or(false) || !hat_paket(&r) { continue; }
                let tag = r["tag_name"].as_str().unwrap_or("").to_string();
                let besser = match &best { None => true, Some(b) => ver_newer(&tag, b["tag_name"].as_str().unwrap_or("")) };
                if besser { best = Some(r); }
            }
            match best { Some(b) => b, None => { info.error = "no update package in the releases".into(); return info; } }
        } else { rel };
        let (mut man_url, mut zip_url, mut delta_url) = (String::new(), String::new(), String::new());
        if let Some(a) = rel["assets"].as_array() {
            for x in a {
                let n = x["name"].as_str().unwrap_or("");
                let u = x["browser_download_url"].as_str().unwrap_or("").to_string();
                if n == format!("update-{}.json", upd_plat()) { man_url = u; } else if n == format!("update-{}.zip", upd_plat()) { zip_url = u; } else if n == format!("update-{}-delta.zip", upd_plat()) { delta_url = u; }
            }
        }
        if man_url.is_empty() || zip_url.is_empty() { info.error = "no update package in the latest release".into(); return info; }
        let m: UpdManifest = match http_get(&man_url, 8_000_000).and_then(|v| serde_json::from_slice(&v).map_err(|e| e.to_string())) {
            Ok(m) => m, Err(e) => { info.error = e; return info; }
        };
        let local = game_version(&root);
        let pkg = pkg_dir(&root);
        let changed = changed_files(&pkg, &m);
        info.version = m.version.clone();
        info.critical = m.critical;
        info.rebuild = m.rebuild;
        info.notes = m.notes.clone();
        info.changed = changed.len();
        info.bytes = changed.iter().map(|f| f.size).sum();
        info.available = ver_newer(&m.version, &local) && !changed.is_empty();
        let mut u = UPD.lock().unwrap();
        // the small delta package is enough when every file this installation needs is in it
        let delta_reicht = !delta_url.is_empty() && changed.iter().all(|f| m.delta.contains(&f.path));
        if delta_reicht { info.bytes = info.bytes.min(changed.iter().map(|f| f.size).sum()); }
        u.manifest = Some(m); u.zip_url = if delta_reicht { delta_url } else { zip_url }; u.delta_url = String::new(); u.changed = changed;
        info
    }).await.map_err(|e| e.to_string()).map(|i| {
        note(&log_root, &if !i.error.is_empty() { format!("update check failed: {}", i.error) } else if i.available { format!("update {} found, {} files, {:.1} MB", i.version, i.changed, i.bytes as f64 / 1048576.0) } else { "update check: up to date".into() });
        i
    })
}

fn copy_dir(from: &Path, to: &Path) -> std::io::Result<()> {
    std::fs::create_dir_all(to)?;
    for e in std::fs::read_dir(from)? {
        let e = e?;
        let t = to.join(e.file_name());
        if e.file_type()?.is_dir() { copy_dir(&e.path(), &t)?; } else { std::fs::copy(e.path(), t)?; }
    }
    Ok(())
}

// copy of the player's data before anything is replaced; keeps the newest three
fn backup_saves(root: &Path) -> Result<PathBuf, String> {
    let ts = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0);
    let base = cfg_dir().join("backups");
    let dst = base.join(format!("{ts}"));
    std::fs::create_dir_all(&dst).map_err(|e| e.to_string())?;
    let pkg = pkg_dir(root);
    for d in ["savedata", "savedata_onlineplus"] {
        if pkg.join(d).is_dir() { copy_dir(&pkg.join(d), &dst.join(d)).map_err(|e| format!("backup {d}: {e}"))?; }
    }
    if let Ok(rd) = std::fs::read_dir(cfg_dir()) {
        for e in rd.flatten() {
            let p = e.path();
            if p.is_file() { let _ = std::fs::copy(&p, dst.join(e.file_name())); }
        }
    }
    let mut alle: Vec<PathBuf> = std::fs::read_dir(&base).map(|r| r.flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect()).unwrap_or_default();
    alle.sort();
    while alle.len() > 3 { let _ = std::fs::remove_dir_all(alle.remove(0)); }
    Ok(dst)
}

#[derive(Serialize, Clone)]
struct UpdEv { kind: &'static str, value: String }

#[tauri::command]
fn update_install(app: AppHandle, st: State<Launcher>) -> Result<(), String> {
    if managed() { return Err("RecompLauncher installs the updates".into()); }
    let root = st.root.clone();
    if *st.game.lock().unwrap() { return Err("game is running".into()); }
    if *st.setup.lock().unwrap() { return Err("setup is running".into()); }   // 22 Dec 2026 (review): no update into a running setup
    // 23 Dec 2026 (code check): ts2-server is one of the updated files; Windows cannot replace it while it runs, the update
    // stopped half-way with a mixed set of files
    if host_running(st.clone()) { return Err("your own server is running, please stop it first".into()); }
    let (m, zip_url, changed) = {
        let u = UPD.lock().unwrap();
        (u.manifest.clone().ok_or("no update checked")?, u.zip_url.clone(), u.changed.clone())
    };
    if UPDATING.swap(true, std::sync::atomic::Ordering::SeqCst) { return Err("update already running".into()); }
    std::thread::spawn(move || {
        let emit = |kind: &'static str, value: String| {
            if kind == "step" { note(&root, &format!("update to {}: {value}", m.version)); }
            let _ = app.emit("update", UpdEv { kind, value });
        };
        let r = (|| -> Result<bool, String> {
            emit("step", "backup".into());
            backup_saves(&root)?;
            emit("step", "download".into());
            let data = http_get_cb(&zip_url, 2_000_000_000, &|done, total| {
                if total > 0 { emit("pct", format!("{}", 5 + 55 * done.min(total) / total)); emit("bytes", format!("{done}/{total}")); }
            })?;
            emit("pct", "60".into());
            emit("step", "check".into());
            let neu = install_core(&pkg_dir(&root), &m, data, &changed, &|k, v| emit(k, v))?;
            if (m.rebuild || m.critical) && current_build(&root).is_some() { let _ = std::fs::write(relink_marker(&root), format!("{}\n", m.version)); }
            Ok(neu)
        })();
        UPDATING.store(false, std::sync::atomic::Ordering::SeqCst);
        note(&root, &match &r { Ok(_) => format!("update to {}: finished", m.version), Err(e) => format!("update to {}: FAILED: {e}", m.version) });
        match r {
            Ok(neu) => emit("done", format!("{}{}", if m.rebuild || m.critical { "rebuild" } else { "" }, if neu { ",restart" } else { "" })),
            Err(e) => emit("error", e),
        }
    });
    Ok(())
}

// extract + verify everything into a staging folder first (nothing in place is touched if a single file is wrong),
// then move the files into place; the running launcher is renamed first (Windows allows renaming a running exe)
fn install_core(pkg: &Path, m: &UpdManifest, data: Vec<u8>, changed: &[UpdFile], emit: &dyn Fn(&'static str, String)) -> Result<bool, String> {
    let mut z = zip::ZipArchive::new(std::io::Cursor::new(data)).map_err(|e| e.to_string())?;
    let stage = pkg.join(".update_staging");
    let _ = std::fs::remove_dir_all(&stage);
    for (i, f) in changed.iter().enumerate() {
        if !upd_path_ok(&f.path) { return Err(format!("path not allowed: {}", f.path)); }
        let mut e = z.by_name(&f.path).map_err(|_| format!("missing in package: {}", f.path))?;
        let mut buf = Vec::new();
        use std::io::Read;
        e.read_to_end(&mut buf).map_err(|e| e.to_string())?;
        if sha256_hex(&buf) != f.sha256 { let _ = std::fs::remove_dir_all(&stage); return Err(format!("checksum mismatch: {}", f.path)); }
        let t = stage.join(&f.path);
        if let Some(d) = t.parent() { std::fs::create_dir_all(d).map_err(|e| e.to_string())?; }
        std::fs::write(&t, &buf).map_err(|e| e.to_string())?;
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            let mode = if f.mode != 0 { f.mode } else { e.unix_mode().unwrap_or(0o644) };
            let _ = std::fs::set_permissions(&t, std::fs::Permissions::from_mode(mode & 0o777));
        }
        emit("pct", format!("{}", 60 + 30 * (i + 1) / changed.len().max(1)));
    }
    // 30 Dec 2026: every file that is replaced is kept until all of them are in place. If one cannot be replaced (in use, a virus
    // scanner, disk full) everything goes back: before, the update stopped half-way with old and new files mixed.
    emit("step", "install".into());
    let exe = self_exe();
    let mut launcher_neu = false;
    let keep = pkg.join(".update_before");
    let _ = std::fs::remove_dir_all(&keep);
    let mv = |a: &Path, b: &Path| -> Result<(), String> {
        if let Some(d) = b.parent() { std::fs::create_dir_all(d).map_err(|e| e.to_string())?; }
        std::fs::rename(a, b).or_else(|_| std::fs::copy(a, b).and_then(|_| std::fs::remove_file(a))).map_err(|e| e.to_string())
    };
    let mut done: Vec<(PathBuf, Option<PathBuf>)> = Vec::new();   // (file in place, where the old one is)
    let mut put = |f: &UpdFile, done: &mut Vec<(PathBuf, Option<PathBuf>)>| -> Result<(), String> {
        let (src, dst) = (stage.join(&f.path), pkg.join(&f.path));
        let me = exe.is_some() && dst.canonicalize().ok() == exe;
        let mut before = None;
        if dst.exists() {
            let old = if me { dst.with_extension("old") } else { keep.join(&f.path) };
            if me { let _ = std::fs::remove_file(&old); }
            mv(&dst, &old)?;
            before = Some(old);
        }
        done.push((dst.clone(), before));
        mv(&src, &dst)?;
        if me { launcher_neu = true; }
        Ok(())
    };
    for f in changed {
        if let Err(e) = put(f, &mut done) {
            let mut back = true;
            for (dst, before) in done.iter().rev() {
                let _ = std::fs::remove_file(dst);
                if let Some(b) = before { back &= mv(b, dst).is_ok(); }
            }
            let _ = std::fs::remove_dir_all(&stage);
            if back { let _ = std::fs::remove_dir_all(&keep); }
            return Err(format!("{}: {e}{}", f.path, if back { "" } else { " (and not every old file could be put back, please download the full package)" }));
        }
    }
    let _ = std::fs::remove_dir_all(&keep);
    let _ = std::fs::write(pkg.join("VERSION"), format!("{}\n", m.version));
    let _ = std::fs::remove_dir_all(&stage);
    emit("pct", "100".into());
    Ok(launcher_neu)
}

// disc image remembered from the last setup (only on this computer) - used to relink after a "rebuild" update
fn iso_merken(iso: &str) { let _ = std::fs::write(cfg_dir().join("disc_image.txt"), iso); }
#[tauri::command]
fn last_iso() -> String {
    let p = std::fs::read_to_string(cfg_dir().join("disc_image.txt")).unwrap_or_default();
    let p = p.trim().to_string();
    if Path::new(&p).is_file() { return p; }
    // the one the last setup used (setups without this launcher)
    let p = std::fs::read_to_string(cfg_dir().join("iso_path")).unwrap_or_default().trim().to_string();
    if Path::new(&p).is_file() { p } else { String::new() }
}
#[tauri::command]
fn restart_launcher(app: AppHandle) { app.restart(); }

// ---------------------------------------------------------------- Spielen

#[derive(Serialize, Clone)]
struct GameEv {
    state: &'static str,
    code: i32,
    tail: String,
    not_started: bool,   // Windows: the game never ran, tail says why
    own: bool,           // the start script has told the player why in its own window
    secs: u64,
}

fn log_tail(p: &Path, n: usize) -> String {
    let t = std::fs::read_to_string(p).unwrap_or_default();
    let v: Vec<&str> = t.lines().collect();
    v[v.len().saturating_sub(n)..].join("\n")
}

// ---- a start that Windows stopped before the game ran (28 Dec 2026) ----
fn fresh(p: &Path, since: std::time::SystemTime) -> bool {
    // two seconds of slack: FAT and network drives keep coarse file times
    std::fs::metadata(p).and_then(|m| m.modified()).map(|t| t + Duration::from_secs(2) >= since).unwrap_or(false)
}
// the start script writes "[launcher] the game did not start" into play.log when it could not start the game
fn never_ran(log: &Path, since: std::time::SystemTime) -> bool {
    !fresh(log, since) || std::fs::read_to_string(log).map(|t| t.trim_start_matches('\u{feff}').starts_with("[launcher] the game did not start")).unwrap_or(false)
}
// what PowerShell wrote as its error, without the lines about the place in the script
fn start_error_text(raw: &[u8], code: i32) -> String {
    let t = String::from_utf8_lossy(raw).replace('\r', "");
    let v: Vec<&str> = t.lines().map(str::trim_end).filter(|l| !l.trim().is_empty() && !l.trim_start().starts_with('+')).collect();
    if v.is_empty() { return format!("Windows ended the start script without a message (code {code})."); }
    v[..v.len().min(12)].join("\n")
}
// players post play.log: no Windows user name in it
fn hide_names(t: &str) -> String {
    let mut o = t.to_string();
    for v in ["USERNAME", "COMPUTERNAME"] {
        if let Ok(n) = std::env::var(v) { if n.len() >= 3 { o = o.replace(&n, if v == "USERNAME" { "<user>" } else { "<pc>" }); } }
    }
    o
}

fn keep_start_error(root: &Path, c: &mut Command) -> std::time::SystemTime {
    if cfg!(windows) { if let Ok(f) = std::fs::File::create(root.join("build").join("start_error.txt")) { c.stderr(Stdio::from(f)); } }
    std::time::SystemTime::now()
}
// the reason when Windows stopped the start and the game never ran: no play.log from this start, or the script's own note in it.
// play.log gets the reason too, that is the file players send.
fn start_error(root: &Path, since: std::time::SystemTime, code: i32) -> Option<String> {
    let (log, err) = (root.join("build").join("play.log"), root.join("build").join("start_error.txt"));
    let raw = std::fs::read(&err).unwrap_or_default();
    let _ = std::fs::remove_file(&err);
    if !cfg!(windows) || code == 0 || !never_ran(&log, since) { return None; }
    if fresh(&log, since) { return Some(log_tail(&log, 14)); }
    let t = hide_names(&start_error_text(&raw, code));
    let _ = std::fs::write(&log, format!("[launcher] the game did not start (code {code})\n{t}\n"));
    Some(t)
}

// 29 Dec 2026 (Discord RH_Reaper: "Definition of new types is not supported in this language mode"): some PCs lock PowerShell down
// (Constrained Language Mode, a policy against scripts, no PowerShell at all) and the start script ends before the game runs. Then
// the game is started by start_game.py with the Python that also does the setup. A game that ran, or that Windows itself stopped,
// leaves a new play.log, and 4, 5, 6 are the script's own answers: no second try in these cases.
fn locked_powershell(root: &Path, since: std::time::SystemTime, code: i32) -> Option<String> {
    let dir = root.join("build");
    if [0, 4, 5, 6].contains(&code) || fresh(&dir.join("play.log"), since) { return None; }
    if !root.join("tools").join("release").join("start_game.py").is_file() { return None; }
    if code == 8 { return Some("PowerShell is in Constrained Language Mode on this PC".into()); }   // the script's own check
    let t = start_error_text(&std::fs::read(dir.join("start_error.txt")).unwrap_or_default(), code);
    Some(hide_names(t.lines().next().unwrap_or("")).chars().take(200).collect())
}
// The page of the game that opens by itself after the profile, for a server picked on the Online page (it was there until 1.5.5 and got
// lost with the new launcher in 1.6.6). "1" = Multiplayer, Server Browser, "2" = Co-op Story (30 Dec 2026, #60), "" = the main menu
fn online_page(p: Option<&str>) -> &'static str { match p { Some("arcade") => "1", Some("coop") => "2", _ => "" } }
// The picture is set to 4:3: then the game draws 4:3 as well. Until 1.6.9 only the start without a window and the Linux script did that; the
// Play button started the 16:9 view, and the preset "Original" showed it squeezed into a 4:3 picture (31 Dec 2026, #66)
fn four_three(root: &Path) -> bool { read_kv(&ini_read_path(root)).get("bildformat").map(|v| v.trim() == "2").unwrap_or(false) }
fn play_command(root: &Path) -> Command { play_command_with(root, None) }
fn play_command_with(root: &Path, no_powershell: Option<&str>) -> Command {
    let start = read_start(root);
    let b = |x: bool| if x { "1" } else { "0" };
    let mut c = if let Some(why) = no_powershell {
        let mut c = Command::new(root.join("toolchain").join("python").join(exe_name("python")));
        c.arg(root.join("tools").join("release").join("start_game.py")).env("TS2_NO_POWERSHELL", why);
        c
    } else if cfg!(windows) {
        let mut c = powershell_cmd();
        c.args(["-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File"])
            .arg(root.join("tools").join("release").join("TS2-Recomp.ps1"))
            .arg("-Play");
        c
    } else {
        let mut c = Command::new("bash");
        appimage_env(&mut c);
        c.arg(root.join("tools").join("ts2_run.sh"));
        c
    };
    c.current_dir(root)
        .env("TS2_WIDESCREEN", b(start.widescreen && !four_three(root)))
        .env("PS2XGS_FULLSCREEN", b(start.fullscreen))
        .env("TS2_LETTERBOX", b(start.letterbox))
        .env("TS2_EDITION", if start.edition == "onlineplus" && start.editions != "original" { "onlineplus" } else { "original" })
        .env("TS2_GAME_LANGUAGE", if gl_ok(&start.game_lang) { start.game_lang.as_str() } else { "en" })
        .env("TS2_LAUNCHER", "1")
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null());
    managed_env(&mut c);
    hide_console(&mut c);
    c
}

// `TS2-Launcher --play --game=<iso>` (for launchers): straight into the game with this disc image, no window of ours. The exit
// code is the one of the game, 4 = the disc image is not there.
fn headless_play(root: &Path, iso: &str) -> i32 {
    if !Path::new(iso).is_file() { eprintln!("The disc image was not found: {iso}"); return 4; }
    // the files were replaced and nobody called --prepare: never the old game with the new files
    if current_build(root).is_some() && built_for_another_package(root) {
        eprintln!("The game files were updated, building the game again once. This takes a few minutes.");
        let rc = headless_prepare(root, iso);
        if rc != 0 { return rc; }
    }
    let _ = std::fs::write(cfg_dir().join("iso_path"), format!("{iso}\n"));
    let direct = |c: &mut Command| {
    c.env("TS2_ISO", iso).env("TS2_DIRECT", "1");
    // the settings file says whether the game fills the screen; from Big Picture mode it always does
    let big = std::env::var("RECOMPLAUNCHER_MODE").map(|v| v == "bigpicture").unwrap_or(false);
    // one setting for the shape of the picture: 4:3 there means that the game draws 4:3 too
    c.env("TS2_WIDESCREEN", if four_three(root) { "0" } else { "1" });
    match std::env::var("PS2XGS_FULLSCREEN") { Ok(v) if !v.is_empty() => { c.env("PS2XGS_FULLSCREEN", v); } _ if big => { c.env("PS2XGS_FULLSCREEN", "1"); } _ => { c.env_remove("PS2XGS_FULLSCREEN"); } }
    };
    let mut c = play_command(root);
    direct(&mut c);
    let mut started = keep_start_error(root, &mut c);
    let mut code = match c.status() { Ok(s) => s.code().unwrap_or(1), Err(e) => { eprintln!("The game could not be started: {e}"); 1 } };
    if cfg!(windows) { if let Some(why) = locked_powershell(root, started, code) {
        let mut c = play_command_with(root, Some(&why));
        direct(&mut c);
        started = keep_start_error(root, &mut c);
        code = match c.status() { Ok(s) => s.code().unwrap_or(1), Err(e) => { eprintln!("The game could not be started: {e}"); 1 } };
    } }
    if [4, 5, 6].contains(&code) { let _ = std::fs::remove_file(root.join("build").join("start_error.txt")); return code; }   // the script's own answers
    if let Some(t) = start_error(root, started, code) { eprintln!("Windows did not let the game start:\n{t}"); return 7; }
    code
}

#[tauri::command]
fn play(app: AppHandle, st: State<Launcher>, page: Option<String>) -> Result<(), String> {
    {
        let mut g = st.game.lock().unwrap();
        if *g {
            return Err("game already running".into());
        }
        if *st.setup.lock().unwrap() { return Err("setup is running".into()); }   // 22 Dec 2026 (review)
        if UPDATING.load(std::sync::atomic::Ordering::SeqCst) { return Err("update is running".into()); }
        *g = true;
    }
    let root = st.root.clone();
    let page = online_page(page.as_deref());
    let mut c = play_command(&root);
    c.env("TS2_ONLINE_START", page);
    // 28 Dec 2026 (Discord RH_Reaper: "exited (code 1)" in two seconds and no play.log): when Windows stops the game or the start
    // script before the game runs, nobody saw the reason. The script's error output goes to this file and is shown below.
    let mut started = keep_start_error(&root, &mut c);
    let mut child = match c.spawn().or_else(|e| if cfg!(windows) { play_command_with(&root, Some("PowerShell could not be started")).env("TS2_ONLINE_START", page).spawn() } else { Err(e) }) {
        Ok(ch) => ch,
        Err(e) => {
            *st.game.lock().unwrap() = false;
            return Err(e.to_string());
        }
    };
    note(&root, &format!("game: start, version {}, {}", game_version(&root), if built_for_another_package(&root) { "built from OTHER files" } else { "fits the files" }));
    let _ = app.emit("game", GameEv { state: "running", code: 0, tail: String::new(), not_started: false, own: false, secs: 0 });
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.minimize();
    }
    std::thread::spawn(move || {
        let t0 = Instant::now();
        let mut code = child.wait().ok().and_then(|s| s.code()).unwrap_or(-1);
        if cfg!(windows) { if let Some(why) = locked_powershell(&root, started, code) {
            let mut c = play_command_with(&root, Some(&why));
            started = keep_start_error(&root, &mut c);
            code = c.status().ok().and_then(|s| s.code()).unwrap_or(-1);
        } }
        // Windows: the start script shows a game that ended at once by itself. Here only the case that the game never ran.
        // Linux: the end of the log.
        let own = cfg!(windows) && [4, 5, 6].contains(&code);   // the script has said why in its own window
        let reason = if own { let _ = std::fs::remove_file(root.join("build").join("start_error.txt")); None } else { start_error(&root, started, code) };
        let not_started = reason.is_some();
        let tail = match reason {
            Some(t) => t,
            None if code != 0 && !own => report::clean(&log_tail(&root.join("build").join("play.log"), 30), &[]),
            None => String::new(),
        };
        note(&root, &format!("game: ended after {} s, code {code}{}", t0.elapsed().as_secs(), if not_started { ", it never ran" } else { "" }));
        *app.state::<Launcher>().game.lock().unwrap() = false;
        if let Some(w) = app.get_webview_window("main") {
            let _ = w.unminimize();
            let _ = w.show();
            let _ = w.set_focus();
        }
        let _ = app.emit("game", GameEv { state: "exited", code, tail, not_started, own, secs: t0.elapsed().as_secs() });
    });
    Ok(())
}

// ---------------------------------------------------------------- Server-Abfrage (T2IN, wie Bridge.cpp online::abfragen)

#[derive(Serialize, Default)]
struct SrvInfo {
    addr: String,
    ok: bool,
    proto: u16,
    players: u16,
    max: u16,
    pw: bool,
    name: String,
    motd: String,
    ping: u32,
}

fn split_addr(a: &str) -> (String, String) {
    let a = a.trim();
    if let Some(r) = a.strip_prefix('[') {
        if let Some(e) = r.find(']') {
            let host = r[..e].to_string();
            let port = r[e + 1..].strip_prefix(':').unwrap_or(DEFAULT_PORT).to_string();
            return (host, port);
        }
    }
    if a.matches(':').count() == 1 {
        let (h, p) = a.split_once(':').unwrap();
        return (h.to_string(), p.to_string());
    }
    (a.to_string(), DEFAULT_PORT.to_string())
}

fn query_one(addr: &str, nonce: u32) -> SrvInfo {
    let mut r = SrvInfo { addr: addr.to_string(), ..Default::default() };
    let (host, port) = split_addr(addr);
    let Ok(port) = port.parse::<u16>() else { return r };
    let Ok(mut it) = (host.as_str(), port).to_socket_addrs() else { return r };
    let Some(sa) = it.next() else { return r };
    let bind = if sa.is_ipv4() { "0.0.0.0:0" } else { "[::]:0" };
    let Ok(sock) = UdpSocket::bind(bind) else { return r };
    let _ = sock.set_read_timeout(Some(Duration::from_millis(1500)));
    let mut q = [0u8; 8];
    q[..4].copy_from_slice(b"T2IN");
    q[4..].copy_from_slice(&nonce.to_le_bytes());
    // 9 Dec (Discord: pings to Singapore looked far too high): one packet alone often hits a slow first route lookup or a
    // busy moment; the list now shows the best of up to three round trips (the server answers at once, poll based).
    let mut best: Option<u32> = None;
    for versuch in 0..3u32 {
        let t1 = Instant::now();
        if sock.send_to(&q, sa).is_err() {
            break;
        }
        let mut b2 = [0u8; 512];
        let frist = if versuch == 0 { 1500 } else { 600 };
        let mut ok = false;
        while t1.elapsed() < Duration::from_millis(frist) {
            let Ok((n, from)) = sock.recv_from(&mut b2) else { break };
            if from.port() == sa.port() && n >= 15 && &b2[..4] == b"T2IN" && b2[4..8] == nonce.to_le_bytes() {
                ok = true;
                break;
            }
        }
        if !ok {
            if versuch == 0 { return r; }
            break;
        }
        let ms = t1.elapsed().as_millis() as u32;
        best = Some(best.map_or(ms, |b| b.min(ms)));
        std::thread::sleep(Duration::from_millis(40));
    }
    let t0 = Instant::now();
    if sock.send_to(&q, sa).is_err() {
        return r;
    }
    let mut b = [0u8; 512];
    while t0.elapsed() < Duration::from_millis(1500) {
        let Ok((n, from)) = sock.recv_from(&mut b) else { break };
        if from.port() != sa.port() || n < 15 || &b[..4] != b"T2IN" || b[4..8] != nonce.to_le_bytes() {
            continue;
        }
        let u16le = |p: usize| u16::from_le_bytes([b[p], b[p + 1]]);
        r.proto = u16le(8);
        r.players = u16le(10);
        r.max = u16le(12);
        r.pw = b[14] != 0;
        let rest = &b[15..n];
        let mut parts = rest.splitn(2, |c| *c == 0);
        r.name = String::from_utf8_lossy(parts.next().unwrap_or_default()).chars().take(64).collect();
        r.motd = String::from_utf8_lossy(parts.next().unwrap_or_default()).trim_end_matches('\0').chars().take(160).collect();
        let jetzt = t0.elapsed().as_millis() as u32;
        r.ping = best.map_or(jetzt, |b| b.min(jetzt));
        r.ok = true;
        break;
    }
    r
}

#[derive(Serialize, Default)]
struct Lan {
    own: Vec<String>,     // addresses of this PC in the local network, for "Direct address" on the other PC
    found: Vec<String>,   // servers that answered in the local network (without the one on this PC)
}

fn private_v4(a: &std::net::Ipv4Addr) -> bool { a.is_private() }

// 30 Dec 2026 (#60): the other PC had to know and type the address of the host, and nothing showed it. No packet is sent here: a
// connected UDP socket only asks the system which own address it would use. The host name adds further network cards.
fn own_addresses() -> Vec<std::net::Ipv4Addr> {
    let mut out: Vec<std::net::Ipv4Addr> = Vec::new();
    let mut add = |ip: std::net::IpAddr| if let std::net::IpAddr::V4(a) = ip { if private_v4(&a) && !out.contains(&a) { out.push(a); } };
    for t in ["192.168.0.1:9", "192.168.1.1:9", "192.168.178.1:9", "10.0.0.1:9", "172.16.0.1:9", "1.1.1.1:9"] {
        let Ok(s) = UdpSocket::bind("0.0.0.0:0") else { continue };
        if s.connect(t).is_ok() { if let Ok(l) = s.local_addr() { add(l.ip()); } }
    }
    if cfg!(windows) {
        if let Ok(h) = std::env::var("COMPUTERNAME") { if let Ok(it) = (h.as_str(), 0u16).to_socket_addrs() { for a in it { add(a.ip()); } } }
    }
    out
}

// Asks the local network once for servers: the normal server query as a broadcast, every server since 1.0 answers it. One socket for
// each own address: with the address given, the system sends the broadcast out of that network card and not only out of the first one.
fn lan_find(own: &[std::net::Ipv4Addr], port: u16, wait: Duration) -> Vec<String> {
    let asked: Vec<_> = own.iter().take(6).map(|a| { let a = *a; std::thread::spawn(move || lan_ask(a, port, wait)) }).collect();
    let mut out: Vec<String> = Vec::new();
    for ip in asked.into_iter().filter_map(|h| h.join().ok()).flatten() {
        if own.contains(&ip) || ip.is_loopback() || !private_v4(&ip) { continue; }
        let s = if port == 27713 { ip.to_string() } else { format!("{ip}:{port}") };
        if !out.contains(&s) && out.len() < 16 { out.push(s); }
    }
    out
}

fn lan_ask(own: std::net::Ipv4Addr, port: u16, wait: Duration) -> Vec<std::net::Ipv4Addr> {
    let mut out = Vec::new();
    let Ok(sock) = UdpSocket::bind((own, 0)) else { return out };
    if sock.set_broadcast(true).is_err() { return out; }
    let nonce: u32 = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.subsec_nanos()).unwrap_or(17) | 1;
    let mut q = [0u8; 8];
    q[..4].copy_from_slice(b"T2IN");
    q[4..].copy_from_slice(&nonce.to_le_bytes());
    let o = own.octets();
    for a in [std::net::Ipv4Addr::BROADCAST, std::net::Ipv4Addr::new(o[0], o[1], o[2], 255)] { let _ = sock.send_to(&q, (a, port)); }
    let t0 = Instant::now();
    let mut b = [0u8; 512];
    while let Some(rest) = wait.checked_sub(t0.elapsed()).filter(|r| r.as_millis() > 0) {
        let _ = sock.set_read_timeout(Some(rest));
        let Ok((n, from)) = sock.recv_from(&mut b) else { std::thread::sleep(Duration::from_millis(5)); continue };
        if n < 15 || from.port() != port || &b[..4] != b"T2IN" || b[4..8] != nonce.to_le_bytes() { continue; }
        if let std::net::IpAddr::V4(ip) = from.ip() { if !out.contains(&ip) { out.push(ip); } }
    }
    out
}

#[tauri::command]
async fn lan_search() -> Lan {
    tauri::async_runtime::spawn_blocking(|| {
        let own = own_addresses();
        let found = lan_find(&own, 27713, Duration::from_millis(700));
        Lan { own: own.iter().map(|a| a.to_string()).collect(), found }
    })
    .await
    .unwrap_or_default()
}

#[derive(Serialize)]
struct TopEntry {
    name: String,
    xp: u64,
    kills: u64,
}

// Online+ top list of a server (query "T2IP"; servers without Online+ do not answer -> empty list)
#[tauri::command]
async fn query_board(addr: String) -> Vec<TopEntry> {
    tauri::async_runtime::spawn_blocking(move || {
        let mut out = Vec::new();
        let (host, port) = split_addr(&addr);
        let Ok(port) = port.parse::<u16>() else { return out };
        let Ok(mut it) = (host.as_str(), port).to_socket_addrs() else { return out };
        let Some(sa) = it.next() else { return out };
        let Ok(sock) = UdpSocket::bind(if sa.is_ipv4() { "0.0.0.0:0" } else { "[::]:0" }) else { return out };
        let _ = sock.set_read_timeout(Some(Duration::from_millis(1200)));
        let nonce: u32 = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.subsec_nanos()).unwrap_or(11);
        let mut q = [0u8; 8];
        q[..4].copy_from_slice(b"T2IP");
        q[4..].copy_from_slice(&nonce.to_le_bytes());
        if sock.send_to(&q, sa).is_err() { return out; }
        let mut b = [0u8; 1024];
        let t0 = Instant::now();
        while t0.elapsed() < Duration::from_millis(1200) {
            let Ok((n, from)) = sock.recv_from(&mut b) else { break };
            if from.port() != sa.port() || n < 8 || &b[..4] != b"T2IP" || b[4..8] != nonce.to_le_bytes() { continue; }
            for l in String::from_utf8_lossy(&b[8..n]).lines().take(10) {
                let f: Vec<&str> = l.split('\t').collect();
                if f.len() >= 3 {
                    out.push(TopEntry { name: f[0].chars().take(24).collect(), xp: f[1].parse().unwrap_or(0), kills: f[2].parse().unwrap_or(0) });
                }
            }
            break;
        }
        out
    })
    .await
    .unwrap_or_default()
}

#[tauri::command]
async fn query_servers(addrs: Vec<String>) -> Vec<SrvInfo> {
    tauri::async_runtime::spawn_blocking(move || {
        let seed = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.subsec_nanos()).unwrap_or(7);
        std::thread::scope(|s| {
            let hs: Vec<_> = addrs
                .iter()
                .take(64)
                .enumerate()
                .map(|(i, a)| s.spawn(move || query_one(a, seed ^ (i as u32).wrapping_mul(2654435761))))
                .collect();
            hs.into_iter().filter_map(|h| h.join().ok()).collect()
        })
    })
    .await
    .unwrap_or_default()
}

// ---------------------------------------------------------------- News / Serverliste

#[tauri::command]
async fn fetch_text(url: String) -> Result<String, String> {
    if !(url.starts_with(REPO_RAW) || url.starts_with(REPO_API)) {
        return Err("url not allowed".into());
    }
    tauri::async_runtime::spawn_blocking(move || {
        let r = ureq::get(&url)
            .set("User-Agent", concat!("TS2-Launcher/", env!("CARGO_PKG_VERSION")))
            .set("Accept", "application/vnd.github+json")
            .timeout(Duration::from_secs(8))
            .call()
            .map_err(|e| e.to_string())?;
        let mut s = String::new();
        use std::io::Read;
        r.into_reader().take(2_000_000).read_to_string(&mut s).map_err(|e| e.to_string())?;
        Ok(s)
    })
    .await
    .map_err(|e| e.to_string())?
}

// 31 Dec 2026 (GitHub #60): the game started with any password and then stood there offline. Asks the server the way the game
// does (HELLO with name and password) before the start. Answers: "" = let in, "password", "full", "version", "offline".
fn password_check(addr: &str, name: &str, pw: &str) -> &'static str {
    use std::io::{Read, Write};
    let (host, port) = split_addr(addr);
    let Ok(port) = port.parse::<u16>() else { return "offline" };
    let Ok(it) = (host.as_str(), port).to_socket_addrs() else { return "offline" };
    // IPv4 first: the server listens on IPv4, and on Windows "localhost" gives ::1 first, where a refused connection takes about 2 s
    let mut all: Vec<std::net::SocketAddr> = it.collect();
    all.sort_by_key(|a| a.is_ipv6());
    for sa in all {
        let Ok(mut c) = std::net::TcpStream::connect_timeout(&sa, Duration::from_secs(3)) else { continue };
        let _ = c.set_read_timeout(Some(Duration::from_secs(4)));
        let mut p = vec![1u8, 1, 0];   // M_HELLO, protocol 1
        p.extend_from_slice(name.as_bytes()); p.push(0); p.extend_from_slice(pw.as_bytes());
        let mut f = (p.len() as u32).to_le_bytes().to_vec(); f.extend_from_slice(&p);
        if c.write_all(&f).is_err() { return "offline"; }
        let mut h = [0u8; 5];
        if c.read_exact(&mut h).is_err() { return "offline"; }
        let n = u32::from_le_bytes([h[0], h[1], h[2], h[3]]) as usize;
        if h[4] != 3 { return ""; }   // M_REJECT = 3, everything else: let in
        let mut b = vec![0u8; n.saturating_sub(1).min(400)];
        let _ = c.read_exact(&mut b);
        let t = String::from_utf8_lossy(&b).to_string();
        return if t.contains("password") { "password" } else if t.contains("full") { "full" } else if t.contains("version") { "version" } else { "offline" };
    }
    "offline"
}

#[tauri::command]
async fn server_login_check(addr: String, name: String, password: String) -> String {
    tauri::async_runtime::spawn_blocking(move || password_check(&addr, &name, &password).to_string()).await.unwrap_or_default()
}

// ---------------------------------------------------------------- Eigener Server (ts2-server aus dem Paket)

#[tauri::command]
fn host_start(st: State<Launcher>, name: String, password: String, max: u32, motd: String) -> Result<(), String> {
    let mut h = st.host.lock().unwrap();
    if let Some(c) = h.as_mut() {
        if c.try_wait().ok().flatten().is_none() {
            return Ok(());
        }
    }
    let bin = st.root.join("..").join("server").join(exe_name("ts2-server"));
    if !bin.is_file() {
        return Err(format!("{} not found", bin.display()));
    }
    let clean = |s: &str, n: usize| s.replace(['\r', '\n', '\0'], " ").chars().take(n).collect::<String>();
    let mut c = Command::new(bin);
    appimage_env(&mut c);
    c.arg("--name").arg(clean(&name, 48)).arg("--max").arg(max.clamp(2, 16).to_string());
    if !motd.trim().is_empty() {
        c.arg("--motd").arg(clean(&motd, 120));
    }
    let password = clean(&password, 48).trim().to_string();   // the game cuts spaces at both ends off
    if !password.is_empty() {
        c.arg("--password").arg(&password);
    }
    // 31 Dec 2026: what the server prints goes to a file the launcher can show (it went nowhere before)
    let log = std::fs::File::create(host_log_path()).ok();
    let out = |f: &Option<std::fs::File>| f.as_ref().and_then(|f| f.try_clone().ok()).map(Stdio::from).unwrap_or_else(Stdio::null);
    c.current_dir(&st.root).stdin(Stdio::null()).stdout(out(&log)).stderr(out(&log));
    hide_console(&mut c);
    let mut child = c.spawn().map_err(|e| e.to_string())?;
    // another server on this port (one that was left running): the new one ends at once, and the list went on showing the old one
    std::thread::sleep(Duration::from_millis(400));
    if child.try_wait().ok().flatten().is_some() { return Err("PORT".into()); }
    *h = Some(child);
    Ok(())
}

fn host_log_path() -> PathBuf { cfg_dir().join("server.log") }

/// The last lines the own server printed.
#[tauri::command]
fn host_log() -> String {
    let t = std::fs::read(host_log_path()).map(|b| String::from_utf8_lossy(&b).into_owned()).unwrap_or_default();
    let l: Vec<&str> = t.lines().collect();
    l[l.len().saturating_sub(40)..].join("\n")
}

/// Is a server answering on this PC (one this launcher started, or one left running by an earlier start)?
#[tauri::command]
async fn host_local() -> bool {
    tauri::async_runtime::spawn_blocking(|| query_one("127.0.0.1", 0x7331_0001).ok).await.unwrap_or(false)
}

/// Ends every ts2-server of this user on this PC: the one that was left running and blocks the port.
#[tauri::command]
fn host_kill_stale(st: State<Launcher>) -> bool {
    stop_host(&st);
    let mut c = if cfg!(windows) { let mut c = Command::new("taskkill"); c.args(["/F", "/IM", "ts2-server.exe"]); c }
                else { let mut c = Command::new("pkill"); c.args(["-x", "ts2-server"]); c };
    appimage_env(&mut c);
    hide_console(&mut c);
    let ok = c.stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).status().map(|s| s.success()).unwrap_or(false);
    std::thread::sleep(Duration::from_millis(300));
    ok
}

static HOST_KEEP: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
/// "Keep the server running when the launcher closes"
#[tauri::command]
fn host_keep(on: bool) { HOST_KEEP.store(on, std::sync::atomic::Ordering::Relaxed); }

fn stop_host(st: &Launcher) {
    if let Some(mut c) = st.host.lock().unwrap().take() {
        let _ = c.kill();
        let _ = c.wait();
    }
}

#[tauri::command]
fn host_stop(st: State<Launcher>) {
    stop_host(&st);
}

#[tauri::command]
fn host_running(st: State<Launcher>) -> bool {
    let mut h = st.host.lock().unwrap();
    match h.as_mut() {
        Some(c) => c.try_wait().ok().flatten().is_none(),
        None => false,
    }
}

// ---------------------------------------------------------------- Ordner, Links, Verknüpfung

// 22 Dec 2026 (review): started from the AppImage, the file manager / browser opened from here inherited the AppImage's
// library paths (the same trap as the game and the setup, issue #64). On Linux they are opened with the cleaned environment.
#[cfg(target_os = "linux")]
fn xdg_open(ziel: &str) -> bool {
    if std::env::var_os("APPDIR").is_none() { return false; }
    let mut c = Command::new("xdg-open");
    appimage_env(&mut c);
    c.arg(ziel).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn().is_ok()
}
#[cfg(not(target_os = "linux"))]
fn xdg_open(_ziel: &str) -> bool { false }

#[tauri::command]
fn open_path(app: AppHandle, st: State<Launcher>, what: String) -> Result<(), String> {
    let p = match what.as_str() {
        "folder" => st.root.parent().map(Path::to_path_buf).unwrap_or_else(|| st.root.clone()),
        "config" => cfg_dir(),
        "log" => {
            let l = st.root.join("build").join("play.log");
            if l.is_file() { l } else { st.root.join("build") }
        }
        _ => return Err("unknown".into()),
    };
    if xdg_open(&p.to_string_lossy()) { return Ok(()); }
    app.opener().open_path(p.to_string_lossy(), None::<&str>).map_err(|e| e.to_string())
}

#[tauri::command]
fn open_url(app: AppHandle, url: String) -> Result<(), String> {
    if !url.starts_with("https://") {
        return Err("only https".into());
    }
    if xdg_open(&url) { return Ok(()); }
    app.opener().open_url(url, None::<&str>).map_err(|e| e.to_string())
}

// "Report a problem": the zip with the cleaned logs and the texts; opening the page and the folder are the player's clicks
#[tauri::command]
async fn report_make(st: State<'_, Launcher>, kind: String, title: String, step: String, error: String) -> Result<report::Report, String> {
    let root = st.root.clone();
    tauri::async_runtime::spawn_blocking(move || report::make(&root, &kind, &title, &step, &error)).await.map_err(|e| e.to_string())?
}
#[tauri::command]
fn report_show(app: AppHandle, st: State<Launcher>, name: String) -> Result<(), String> {
    if name.contains(['/', '\\']) || !name.starts_with("ts2-report-") { return Err("unknown".into()); }
    let d = report::dir(&st.root);
    if !cfg!(target_os = "linux") && app.opener().reveal_item_in_dir(d.join(&name)).is_ok() { return Ok(()); }
    if xdg_open(&d.to_string_lossy()) { return Ok(()); }
    app.opener().open_path(d.to_string_lossy(), None::<&str>).map_err(|e| e.to_string())
}

#[tauri::command]
fn make_shortcut(st: State<Launcher>) -> Result<(), String> {
    let mut c = if cfg!(windows) {
        let top = st.root.parent().map(Path::to_path_buf).unwrap_or_else(|| st.root.clone());
        let exe = top.join("TS2-Launcher.exe");
        let script = format!(
            "$s=(New-Object -ComObject WScript.Shell).CreateShortcut([IO.Path]::Combine([Environment]::GetFolderPath('Desktop'),'TimeSplitters 2 (Native Recomp).lnk'));$s.TargetPath='{}';$s.WorkingDirectory='{}';$s.Save()",
            exe.display().to_string().replace('\'', "''"),
            top.display().to_string().replace('\'', "''")
        );
        let mut c = powershell_cmd();
        c.args(["-NoProfile", "-Command", &script]);
        c
    } else {
        let mut c = Command::new("bash");
        appimage_env(&mut c);
        c.arg(st.root.join("..").join("TS2-Recomp.sh")).arg("--shortcut");
        c
    };
    hide_console(&mut c);
    let s = c.status().map_err(|e| e.to_string())?;
    if s.success() { Ok(()) } else { Err(format!("exit {s}")) }
}

// The window's X: end the launcher process completely (closing only the window left it running in the background)
#[tauri::command]
fn quit_launcher(app: tauri::AppHandle) {
    app.exit(0);
}

// ----------------------------------------------------------------

fn main() {
    let root = find_root();
    // leftover of a self-update
    if let Some(e) = self_exe() { let _ = std::fs::remove_file(e.with_extension("old")); }
    // test hook (release check): print the package folder the launcher found and exit
    if std::env::args().any(|a| a == "--print-root") {
        println!("ROOT {}", root.display());
        println!("VERSION {}", std::fs::read_to_string(root.join("..").join("VERSION")).unwrap_or_else(|_| "?".into()).trim());
        return;
    }
    {
        let a: Vec<String> = std::env::args().collect();
        if let Some(i) = a.iter().position(|x| x == "--update-from") {
            if a.len() > i + 2 { std::process::exit(headless_update(&root, &a[i + 1], &a[i + 2])); }
            std::process::exit(2);
        }
        let game = a.iter().find_map(|x| x.strip_prefix("--game=")).unwrap_or("").to_string();
        if a.iter().any(|x| x == "--prepare") { std::process::exit(headless_prepare(&root, &game)); }
        if a.iter().any(|x| x == "--play") && !game.is_empty() { std::process::exit(headless_play(&root, &game)); }
        // test hook: version comparison of this launcher ("--ver-newer A B" prints 1 when A is newer than B)
        if let Some(i) = a.iter().position(|x| x == "--ver-newer") {
            if a.len() > i + 2 { println!("{}", if ver_newer(&a[i + 1], &a[i + 2]) { 1 } else { 0 }); }
            return;
        }
    }
    drop_old_marker(&root);
    note(&root, &format!("launcher {} opened, {}, files {}, game {}", env!("CARGO_PKG_VERSION"), platform(), game_version(&root),
        if current_build(&root).is_none() { "not built" } else if relink_marker(&root).is_file() || built_for_another_package(&root) { "has to be built again" } else { "ready" }));
    let app = tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .manage(Launcher { root, host: Mutex::new(None), game: Mutex::new(false), setup: Mutex::new(false) })
        .invoke_handler(tauri::generate_handler![
            status, settings_load, settings_save, pick_iso, setup_start, play, query_servers, query_board, lan_search, fetch_text,
            server_login_check, host_start, host_stop, host_running, host_log, host_local, host_kill_stale, host_keep, open_path, open_url, make_shortcut, report_make, report_show,
            update_check, update_install, last_iso, restart_launcher, quit_launcher,
            profile_list, profile_save, profile_load, profile_delete
        ])
        .build(tauri::generate_context!())
        .expect("TS2 launcher failed to start");
    app.run(|h, ev| {
        if let tauri::RunEvent::Exit = ev {
            if !HOST_KEEP.load(std::sync::atomic::Ordering::Relaxed) { stop_host(&h.state::<Launcher>()); }
        }
    });
}

#[cfg(test)]
mod tests {
    // GitHub #60: right, wrong and missing password. TS2_TEST_SERVER=host:port asks a real ts2-server with the password "geheim 1".
    #[test]
    fn password_is_checked_before_the_start() {
        use std::io::{Read, Write};
        let real = std::env::var("TS2_TEST_SERVER").ok();
        let addr = real.clone().unwrap_or_else(|| {
            let l = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
            let a = l.local_addr().unwrap().to_string();
            std::thread::spawn(move || for c in l.incoming().take(3) {
                let mut c = c.unwrap(); let mut h = [0u8; 4]; c.read_exact(&mut h).unwrap();
                let mut b = vec![0u8; u32::from_le_bytes(h) as usize]; c.read_exact(&mut b).unwrap();
                assert_eq!(&b[..3], &[1, 1, 0]);
                let ok = b.ends_with(b"\0geheim 1");
                let t: &[u8] = if ok { b"\x02\x01\x02\x03\x04abcdHome\0" } else { b"\x03Wrong password" };
                c.write_all(&(t.len() as u32).to_le_bytes()).unwrap(); c.write_all(t).unwrap();
            });
            a
        });
        assert_eq!(super::password_check(&addr, "Test", "geheim 1"), "");
        assert_eq!(super::password_check(&addr, "Test", "falsch"), "password");
        assert_eq!(super::password_check(&addr, "Test", ""), "password");
        assert_eq!(super::password_check("127.0.0.1:9", "Test", ""), "offline");
    }
    #[test]
    fn start_error_is_readable() {
        use super::*;
        let raw = b"C:\\Games\\TS2\\app\\tools\\release\\TS2-Recomp.ps1 : Operation did not complete successfully because the file contains a virus\r\nAt C:\\x.ps1:248 char:5\r\n+     try { $p = 1 }\r\n+     ~~~~\r\n    + CategoryInfo : x\r\n";
        let t = start_error_text(raw, 1);
        assert!(t.contains("contains a virus") && !t.contains("CategoryInfo") && !t.contains('\r'));
        assert_eq!(start_error_text(b"", 1), "Windows ended the start script without a message (code 1).");
    }
    #[test]
    fn a_4_3_picture_starts_the_4_3_view() {
        use super::*;
        let root = std::env::temp_dir().join(format!("ts2_43_{}", std::process::id()));
        std::fs::create_dir_all(&root).unwrap();
        let ini = ini_path(&root);
        std::fs::create_dir_all(ini.parent().unwrap()).unwrap();
        let wide = |c: &Command| c.get_envs().find(|(k, _)| *k == "TS2_WIDESCREEN").and_then(|(_, v)| v.map(|v| v.to_string_lossy().to_string()));
        for (v, want) in [("2", "0"), ("4", "1"), ("0", "1"), ("1", "1")] {
            std::fs::write(&ini, format!("aufloesung=9\nbildformat={v}\n")).unwrap();
            assert_eq!(wide(&play_command(&root)).as_deref(), Some(want), "bildformat={v}");
        }
        let _ = std::fs::remove_file(&ini);
    }
    #[test]
    fn an_old_marker_does_not_choose_the_settings_file() {
        use super::*;
        let d = std::env::temp_dir().join(format!("ts2_marker_{}", std::process::id())); let _ = std::fs::remove_dir_all(&d);
        let s = d.join("tools").join("release"); std::fs::create_dir_all(&s).unwrap();
        std::fs::write(s.join("TS2-Recomp.ps1"), "'PS2XGS_ONLINE' = '1'").unwrap();
        assert!(!english(&d));
        std::fs::write(d.join("SETTINGS_EN"), "x").unwrap(); assert!(!english(&d));                // left over from 1.3.3
        drop_old_marker(&d); assert!(!d.join("SETTINGS_EN").exists());
        std::fs::write(d.join("SETTINGS_EN"), "x").unwrap();
        std::fs::write(s.join("TS2-Recomp.ps1"), "'PS2XGS_ONLINE' = '1'; 'PS2XGS_CFG_EN' = '1'").unwrap();
        assert!(english(&d)); drop_old_marker(&d); assert!(d.join("SETTINGS_EN").exists());          // a package that really uses it
        let _ = std::fs::remove_dir_all(&d);
    }
    #[test]
    fn a_game_of_other_files_is_noticed() {
        use super::*;
        let d = std::env::temp_dir().join(format!("ts2_stale_{}", std::process::id())); let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("build").join("ts2")).unwrap();
        let (id, stamp) = (d.join("BUILD_ID"), d.join("build").join("ts2").join("BUILT_FOR"));
        assert!(!built_for_another_package(&d));                                                   // development folder
        std::fs::write(&stamp, "aaaa 1234\n").unwrap(); assert!(!built_for_another_package(&d));
        std::fs::write(&id, "aaaa\n").unwrap(); assert!(!built_for_another_package(&d));           // the same package
        std::fs::write(&id, "bbbb\n").unwrap(); assert!(built_for_another_package(&d));            // files replaced
        std::fs::remove_file(&stamp).unwrap(); assert!(built_for_another_package(&d));             // built before 1.6.8 (#66)
        std::fs::write(&stamp, "").unwrap(); assert!(built_for_another_package(&d));
        let _ = std::fs::remove_dir_all(&d);
    }
    #[test]
    fn a_locked_powershell_is_noticed() {
        use super::*;
        let d = std::env::temp_dir().join(format!("ts2_lockedps_{}", std::process::id())); let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("build")).unwrap(); std::fs::create_dir_all(d.join("tools").join("release")).unwrap();
        let since = std::time::SystemTime::now();
        assert!(locked_powershell(&d, since, 8).is_none());   // an older package without start_game.py
        std::fs::write(d.join("tools").join("release").join("start_game.py"), "").unwrap();
        std::fs::write(d.join("build").join("start_error.txt"), "Add-Type : Cannot add type. Definition of new types is not supported in this language mode.\r\nAt C:\\x.ps1:45 char:1\r\n+ Add-Type\r\n").unwrap();
        assert!(locked_powershell(&d, since, 1).unwrap().starts_with("Add-Type : Cannot add type"));
        assert!(locked_powershell(&d, since, 8).unwrap().contains("Constrained"));
        for own in [0, 4, 5, 6] { assert!(locked_powershell(&d, since, own).is_none()); }
        std::fs::write(d.join("build").join("play.log"), "[launcher] the game did not start\nvirus\n").unwrap();
        assert!(locked_powershell(&d, since, 7).is_none());   // Windows stopped the game itself: no second try
        let _ = std::fs::remove_dir_all(&d);
    }
    #[test]
    fn a_start_without_a_new_log_never_ran() {
        use super::*;
        let d = std::env::temp_dir().join(format!("ts2_neverran_{}", std::process::id())); let _ = std::fs::create_dir_all(&d);
        let l = d.join("play.log"); let now = std::time::SystemTime::now();
        assert!(never_ran(&l, now));                                              // no log at all
        std::fs::write(&l, "Using argv boot path\n").unwrap();
        assert!(!never_ran(&l, now));                                             // the game wrote its log
        assert!(never_ran(&l, now + Duration::from_secs(60)));                    // only the log of an earlier game
        std::fs::write(&l, "\u{feff}[launcher] the game did not start (code 7)\n").unwrap();
        assert!(never_ran(&l, now));                                              // the script's own note
        let _ = std::fs::remove_dir_all(&d);
    }
    #[test]
    fn target_survives_the_game_menu() {
        use super::*;
        let m = |v: &[(&str, &str)]| -> BTreeMap<String, String> { v.iter().map(|(a, b)| (a.to_string(), b.to_string())).collect() };
        let kept = m(&[("ziel_aufloesung", "auto"), ("fsr_leistung", "0"), ("eigene_aufloesung", "3"), ("fsr", "0")]);
        let mut a = m(&[("eigene_aufloesung", "3")]); target_restore(&mut a, &kept);
        assert_eq!(a.get("ziel_aufloesung").map(String::as_str), Some("auto"));              // the game saved, step unchanged
        let mut b = m(&[("eigene_aufloesung", "2")]); target_restore(&mut b, &kept);
        assert!(!b.contains_key("ziel_aufloesung"));                                          // another step chosen in the game
        let mut c = m(&[("eigene_aufloesung", "3"), ("ziel_aufloesung", "1080")]); target_restore(&mut c, &kept);
        assert_eq!(c["ziel_aufloesung"], "1080");                                             // the file has its own
        let mut d = m(&[("eigene_aufloesung", "2")]); target_restore(&mut d, &m(&[])); assert_eq!(d.len(), 1);
        assert!(target_text(&m(&[("fsr", "0")])).is_none());
        assert!(target_text(&kept).unwrap().contains("ziel_aufloesung=auto\n"));
        // settings the game menu does not know: back when the file lost them, never over a value that is there
        let kept = m(&[("online_anonym", "1"), ("texturqualitaet", "0")]);
        let mut e = m(&[("eigene_aufloesung", "2"), ("texturqualitaet", "1")]); target_restore(&mut e, &kept);
        assert_eq!((e["online_anonym"].as_str(), e["texturqualitaet"].as_str(), e.contains_key("ziel_aufloesung")), ("1", "1", false));
        assert_eq!(target_text(&kept).unwrap(), "texturqualitaet=0\nonline_anonym=1\n");
    }
    #[test]
    fn update_install_core() {
        use std::io::Write;
        let d = std::env::temp_dir().join(format!("ts2upd{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("app/gs")).unwrap();
        std::fs::create_dir_all(d.join("savedata")).unwrap();
        std::fs::write(d.join("app/gs/lib.so"), b"alt").unwrap();
        std::fs::write(d.join("savedata/Mcd001.ps2"), b"SPIELSTAND").unwrap();
        std::fs::write(d.join("VERSION"), "1.0.0\n").unwrap();
        let mut zb = Vec::new();
        {
            let mut z = zip::ZipWriter::new(std::io::Cursor::new(&mut zb));
            let o = zip::write::SimpleFileOptions::default();
            z.start_file("app/gs/lib.so", o).unwrap(); z.write_all(b"neu").unwrap();
            z.start_file("app/neu/datei.txt", o).unwrap(); z.write_all(b"hallo").unwrap();
            z.finish().unwrap();
        }
        let f = |p: &str, c: &[u8]| super::UpdFile { path: p.into(), sha256: super::sha256_hex(c), size: c.len() as u64, mode: 0o644 };
        let m = super::UpdManifest { version: "1.1.0".into(), critical: false, rebuild: false, notes: String::new(), delta: vec![], files: vec![f("app/gs/lib.so", b"neu"), f("app/neu/datei.txt", b"hallo")] };
        // wrong hash -> nothing changes
        let mut falsch = m.files.clone(); falsch[0].sha256 = "00".into();
        assert!(super::install_core(&d, &m, zb.clone(), &falsch, &|_, _| {}).is_err());
        assert_eq!(std::fs::read(d.join("app/gs/lib.so")).unwrap(), b"alt");
        // a file that cannot be replaced -> everything goes back
        std::fs::write(d.join("app/neu"), b"in the way").unwrap();   // the second file has no folder to go to
        let r = super::install_core(&d, &m, zb.clone(), &m.files, &|_, _| {});
        assert!(r.is_err(), "{r:?}");
        assert_eq!(std::fs::read(d.join("app/gs/lib.so")).unwrap(), b"alt");
        assert_eq!(std::fs::read_to_string(d.join("VERSION")).unwrap(), "1.0.0\n");
        assert!(!d.join(".update_before").exists() && !d.join(".update_staging").exists());
        std::fs::remove_file(d.join("app/neu")).unwrap();
        // forbidden path
        let bad = vec![f("savedata/Mcd001.ps2", b"x")];
        assert!(super::install_core(&d, &m, zb.clone(), &bad, &|_, _| {}).is_err());
        // proper install
        super::install_core(&d, &m, zb, &m.files, &|_, _| {}).unwrap();
        assert_eq!(std::fs::read(d.join("app/gs/lib.so")).unwrap(), b"neu");
        assert_eq!(std::fs::read(d.join("app/neu/datei.txt")).unwrap(), b"hallo");
        assert_eq!(std::fs::read(d.join("savedata/Mcd001.ps2")).unwrap(), b"SPIELSTAND");
        assert_eq!(std::fs::read_to_string(d.join("VERSION")).unwrap().trim(), "1.1.0");
        assert!(super::ver_newer("1.1.0", "1.0.1") && super::ver_newer("1.1.0", "1.1.0-dev7") && super::ver_newer("1.1.0-dev7", "1.1.0-dev6") && !super::ver_newer("1.1.0-dev7", "1.1.0") && !super::ver_newer("1.1.0", "1.1.0"));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn the_online_page_reaches_the_game() {
        assert_eq!([super::online_page(Some("arcade")), super::online_page(Some("coop")), super::online_page(Some("x")), super::online_page(None)], ["1", "2", "", ""]);
    }

    // a stand-in server on all addresses: the search has to leave out this PC and must end in time
    #[test]
    fn lan_search_ends_and_leaves_out_this_pc() {
        let s = std::net::UdpSocket::bind("0.0.0.0:0").unwrap();
        s.set_read_timeout(Some(std::time::Duration::from_millis(900))).unwrap();
        let port = s.local_addr().unwrap().port();
        let h = std::thread::spawn(move || { let mut b = [0u8; 64]; let mut n = 0; while let Ok((l, f)) = s.recv_from(&mut b) { if l == 8 { n += 1; let mut a = b[..8].to_vec(); a.extend_from_slice(&[1, 0, 0, 0, 16, 0, 0, b'x', 0]); let _ = s.send_to(&a, f); } } n });
        let own = super::own_addresses();
        let t = std::time::Instant::now();
        let f = super::lan_find(&own, port, std::time::Duration::from_millis(500));
        println!("own {}, asked {}x, found {}", own.len(), h.join().unwrap(), f.len());
        assert!(f.is_empty() && t.elapsed() < std::time::Duration::from_secs(4));
        assert!(own.iter().all(|a| a.is_private()));
    }

    // needs a server in the same network, run by hand: cargo test lan_real -- --ignored --nocapture
    #[test]
    #[ignore]
    fn lan_real() {
        let own = super::own_addresses();
        println!("own {own:?} found {:?}", super::lan_find(&own, 27713, std::time::Duration::from_millis(700)));
    }

    #[test]
    fn query_local_server() {
        let r = super::query_one("127.0.0.1:27720", 0x1234_5678);
        assert!(r.ok, "keine Antwort");
        println!("name={} motd={} {}/{} pw={} ping={}", r.name, r.motd, r.players, r.max, r.pw, r.ping);
        assert_eq!(r.max, 12);
        assert!(r.pw);
        let d = super::query_one("127.0.0.1:27799", 1);
        assert!(!d.ok);
        assert_eq!(super::split_addr("[::1]:5"), ("::1".to_string(), "5".to_string()));
        assert_eq!(super::split_addr("host"), ("host".to_string(), "27713".to_string()));
    }
}
