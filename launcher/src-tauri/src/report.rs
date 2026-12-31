// 30 Dec 2026: the launcher's own log and "Report a problem".
// - app/build/launcher.log: every step the launcher takes (setup, update, start, end of the game) with its time
// - a report: one zip with all logs, cleaned of names, addresses and paths, plus the text for a GitHub issue or Discord.
//   Nothing is sent from here: the player opens the page, sees the text and drops the zip into it.
use super::*;
use std::io::{Read, Seek, SeekFrom, Write};

pub fn dir(root: &Path) -> PathBuf { root.join("build").join("reports") }
fn log_file(root: &Path) -> PathBuf { root.join("build").join("launcher.log") }

// 2026-12-30 12:43:07 (UTC)
fn stamp(secs: u64) -> String {
    let (d, s) = ((secs / 86400) as i64, secs % 86400);
    let z = d + 719468; let era = z.div_euclid(146097); let doe = z.rem_euclid(146097);
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153; let day = doy - (153 * mp + 2) / 5 + 1; let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + if m <= 2 { 1 } else { 0 };
    format!("{y:04}-{m:02}-{day:02} {:02}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60)
}
pub fn now() -> String { stamp(std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0)) }

pub fn note(root: &Path, text: &str) {
    let p = log_file(root);
    if !root.join("build").is_dir() && std::fs::create_dir_all(root.join("build")).is_err() { return; }
    if std::fs::metadata(&p).map(|m| m.len() > 400_000).unwrap_or(false) { let _ = std::fs::rename(&p, p.with_extension("log.1")); }
    if let Ok(mut f) = std::fs::OpenOptions::new().create(true).append(true).open(&p) {
        let _ = writeln!(f, "{} UTC  {}", now(), clean(text, &[]).replace('\n', " | "));
    }
}

// ---------------------------------------------------------------- nothing private leaves the PC
fn word_char(c: Option<char>) -> bool { c.map(|c| c.is_alphanumeric() || c == '_').unwrap_or(false) }
fn replace_word(t: &str, w: &str, with: &str) -> String {
    let (lt, lw) = (t.to_ascii_lowercase(), w.to_ascii_lowercase());
    let mut o = String::with_capacity(t.len()); let mut i = 0;
    while let Some(k) = lt[i..].find(&lw).map(|k| k + i) {
        let e = k + lw.len();
        o.push_str(&t[i..k]);
        if word_char(t[..k].chars().next_back()) || word_char(t[e..].chars().next()) { o.push_str(&t[k..e]); } else { o.push_str(with); }
        i = e;
    }
    o.push_str(&t[i..]); o
}
// the folder name after a marker ("/home/", "\Users\") becomes <user>
fn hide_folder(t: &str, marker: &str) -> String {
    let (lt, lm) = (t.to_ascii_lowercase(), marker.to_ascii_lowercase());
    let mut o = String::with_capacity(t.len()); let mut i = 0;
    while let Some(k) = lt[i..].find(&lm).map(|k| k + i + lm.len()) {
        o.push_str(&t[i..k]);
        let e = t[k..].find(|c: char| "/\\\"'<>|:*?\r\n".contains(c)).map(|e| e + k).unwrap_or(t.len());
        // without a separator behind it the rest of the line is no folder name: only the first word
        let e = if t[e..].starts_with(['/', '\\', '"', '\'']) { e } else { t[k..].find(|c: char| c.is_whitespace() || "/\\\"'<>|:*?".contains(c)).map(|x| x + k).unwrap_or(t.len()) };
        if e > k { o.push_str("<user>"); }
        i = e.max(k);
        if t[k..].starts_with("<user>") { o.push_str("<user>"); i = k + 6; }
    }
    o.push_str(&t[i..]); o
}
// addresses and mail addresses, token by token
fn hide_tokens(line: &str) -> String {
    let mut o = String::with_capacity(line.len()); let mut tok = String::new(); let mut before = String::new();
    let flush = |tok: &mut String, o: &mut String, before: &mut String| {
        if tok.is_empty() { return; }
        let ip4 = |s: &str| { let p: Vec<&str> = s.split('.').collect(); p.len() == 4 && p.iter().all(|x| !x.is_empty() && x.len() <= 3 && x.parse::<u16>().map(|n| n < 256).unwrap_or(false)) };
        let core = tok.trim_matches(|c: char| ".:,-".contains(c)).to_string();
        let (host, port) = match core.rsplit_once(':') { Some((h, p)) if ip4(h) && p.chars().all(|c| c.is_ascii_digit()) => (h.to_string(), format!(":{p}")), _ => (core.clone(), String::new()) };
        let groups = core.split(':').count();
        let ip6 = groups >= 3 && core.chars().all(|c| c.is_ascii_hexdigit() || c == ':') && core.split(':').all(|g| g.len() <= 4)
            && ((groups == 8 && !core.contains("::")) || (core.contains("::") && ["fe8", "fd", "fc", "20", "24", "26", "28", "2a"].iter().any(|p| core.to_ascii_lowercase().starts_with(p))));
        let mail = core.split_once('@').map(|(a, b)| !a.is_empty() && b.contains('.') && b.rsplit('.').next().map(|t| t.len() >= 2 && t.chars().all(|c| c.is_ascii_alphabetic())).unwrap_or(false) && !b.contains('_')).unwrap_or(false);
        let version = before.trim_end().to_ascii_lowercase().ends_with("version") || before.trim_end().to_ascii_lowercase().ends_with("driver");
        if ip4(&host) && !host.starts_with("127.") && !host.starts_with("10.13.") && host != "0.0.0.0" && !version { o.push_str(&tok.replace(&core, &format!("x.x.x.x{port}"))); }
        else if ip6 { o.push_str(&tok.replace(&core, "x:x::x")); }
        else if mail { o.push_str(&tok.replace(&core, "<mail>")); }
        else { o.push_str(tok); }
        *before = std::mem::take(tok);
    };
    for c in line.chars() {
        if c.is_ascii_alphanumeric() || "._%+-@:".contains(c) { tok.push(c); } else { flush(&mut tok, &mut o, &mut before); o.push(c); if !c.is_whitespace() { before.clear(); } }
    }
    flush(&mut tok, &mut o, &mut before);
    o
}
// words: (text, replacement) of this PC, longest first
pub fn clean(t: &str, words: &[(String, String)]) -> String {
    let mut o = t.replace('\r', "");
    for (w, r) in words.iter().filter(|(w, _)| w.contains(['/', '\\'])) {
        for v in [w.clone(), w.replace('\\', "/"), w.replace('\\', "\\\\")] { o = o.replace(&v, r); }
    }
    for m in ["/home/", "/Users/", "\\Users\\", "\\\\Users\\\\", "\\home\\", "/run/media/"] { o = hide_folder(&o, m); }
    for (w, r) in words.iter().filter(|(w, _)| !w.contains(['/', '\\'])) { o = replace_word(&o, w, r); }
    o.split('\n').map(hide_tokens).collect::<Vec<_>>().join("\n")
}
fn private_words(root: &Path) -> Vec<(String, String)> {
    let mut v: Vec<(String, String)> = Vec::new();
    let mut add = |w: String, r: &str| { let w = w.trim().trim_end_matches(['/', '\\']).to_string(); if w.chars().count() >= 3 { v.push((w, r.to_string())); } };
    if let Some(p) = root.parent() { add(p.to_string_lossy().into(), "<game folder>"); }
    for p in ["disc_image.txt", "iso_path"] {
        let t = std::fs::read_to_string(cfg_dir().join(p)).unwrap_or_default();
        if let Some(d) = Path::new(t.trim()).parent() { if d.components().count() > 1 { add(d.to_string_lossy().into(), "<disc folder>"); } }
    }
    let usual = ["user", "game", "games", "deck", "steam", "admin", "root", "ts2", "player", "windows", "linux", "steamdeck", "localhost", "archlinux", "fedora", "ubuntu"];
    let host = std::fs::read_to_string("/etc/hostname").unwrap_or_default();
    for (w, r) in [(std::env::var("USERNAME").unwrap_or_default(), "<user>"), (std::env::var("USER").unwrap_or_default(), "<user>"), (std::env::var("COMPUTERNAME").unwrap_or_default(), "<pc>"), (host, "<pc>")] {
        if !usual.contains(&w.trim().to_ascii_lowercase().as_str()) { add(w, r); }
    }
    let ini = read_kv(&ini_read_path(root));
    for (k, r) in [("online_passwort", "<password>"), ("online_host_passwort", "<password>"), ("online_name", "<player>")] { if let Some(w) = ini.get(k) { if !usual.contains(&w.trim().to_ascii_lowercase().as_str()) { add(w.clone(), r); } } }
    v.sort_by_key(|(w, _)| std::cmp::Reverse(w.len()));
    v
}
// the settings file without anything about the player
fn clean_settings(t: &str) -> String {
    t.lines().filter(|l| { let k = l.split('=').next().unwrap_or("").trim().to_ascii_lowercase();
        !(k.starts_with("online_") || k.contains("password") || k.contains("passwor") || k.contains("name") || k.contains("server") || k.contains("favo")) }).collect::<Vec<_>>().join("\n") + "\n"
}

// ---------------------------------------------------------------- reading
// start and end of a big log
fn read_part(p: &Path) -> Option<String> {
    let mut f = std::fs::File::open(p).ok()?; let n = f.metadata().ok()?.len();
    const A: u64 = 200_000; const B: u64 = 1_800_000;
    let mut o = Vec::new();
    if n <= A + B { f.read_to_end(&mut o).ok()?; }
    else {
        (&f).take(A).read_to_end(&mut o).ok()?;
        o.extend_from_slice(format!("\n\n[... {} bytes left out ...]\n\n", n - A - B).as_bytes());
        f.seek(SeekFrom::Start(n - B)).ok()?; f.read_to_end(&mut o).ok()?;
    }
    let t = if o.starts_with(&[0xff, 0xfe]) { String::from_utf16_lossy(&o[2..].chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect::<Vec<_>>()) } else { String::from_utf8_lossy(&o).into_owned() };
    Some(t.trim_start_matches('\u{feff}').to_string())
}
fn command(c: &mut Command) -> String {
    hide_console(c);
    c.stdin(Stdio::null()).stderr(Stdio::null()).output().map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string()).unwrap_or_default()
}
fn system() -> String {
    if cfg!(windows) {
        let t = command(Command::new("cmd").args(["/c", "ver"]));
        let b: u32 = t.rsplit("10.0.").next().and_then(|x| x.split(['.', ']']).next()).and_then(|x| x.parse().ok()).unwrap_or(0);
        if b >= 22000 { format!("Windows 11 (build {b})") } else if b > 0 { format!("Windows 10 (build {b})") } else { "Windows".into() }
    } else {
        let os = read_kv(Path::new("/etc/os-release"));
        let n = os.get("PRETTY_NAME").map(|v| v.trim_matches('"').to_string()).unwrap_or_else(|| "Linux".into());
        format!("{n}{}", if platform() == "steamdeck" { " (Steam Deck)" } else { "" })
    }
}
fn graphics(play: &str) -> String {
    // what the game itself saw is the best answer
    if let Some(l) = play.lines().find(|l| l.starts_with("[ts2gs] GL:")) { return l.trim_start_matches("[ts2gs] GL:").trim().to_string(); }
    if cfg!(windows) {
        let key = "HKLM\\SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
        let get = |v: &str| -> Vec<String> { command(Command::new("reg").args(["query", key, "/s", "/v", v])).lines().filter_map(|l| l.split("REG_SZ").nth(1).map(|x| x.trim().to_string())).collect() };
        let (n, d) = (get("DriverDesc"), get("DriverVersion"));
        n.iter().enumerate().map(|(i, x)| format!("{x}{}", d.get(i).map(|v| format!(" ({v})")).unwrap_or_default())).collect::<Vec<_>>().join(", ")
    } else {
        let mut c = Command::new("lspci"); appimage_env(&mut c);
        command(&mut c).lines().filter(|l| l.contains("VGA") || l.contains("3D controller") || l.contains("Display controller")).filter_map(|l| l.splitn(3, ": ").nth(1).map(str::to_string)).collect::<Vec<_>>().join(", ")
    }
}
// which version the game on this PC was built from: the game writes it into play.log since 1.6
fn game_built_from(root: &Path, play: &str) -> String {
    if current_build(root).is_none() { return "not built yet".into(); }
    let v = play.lines().find_map(|l| l.strip_prefix("[diag] Crystal Cut ")).and_then(|l| l.split(" |").next()).map(|v| v.trim().to_string());
    let fits = if built_for_another_package(root) { "built from OTHER files, has to be built again" } else { "fits the files" };
    match v { Some(v) => format!("{v}, {fits}"), None => fits.into() }
}
// the lines that matter: errors anywhere, and the end
fn key_lines(t: &str, n: usize) -> String {
    let all: Vec<&str> = t.lines().map(str::trim_end).filter(|l| !l.trim().is_empty()).collect();
    let bad = |l: &str| { let l = l.to_ascii_lowercase(); ["error", "fail", "abort", "assert", "exception", "crash", "fatal", "denied", "no space", "not start", "missing", "lost"].iter().any(|w| l.contains(w)) };
    let tail = all.len().saturating_sub(n / 2);
    let mut pick: Vec<usize> = (0..tail).rev().filter(|&i| bad(all[i])).take(n - n / 2).collect();
    pick.reverse(); pick.extend(tail..all.len());
    let cut = |l: &str| if l.chars().count() > 220 { l.chars().take(217).collect::<String>() + "..." } else { l.to_string() };
    pick.into_iter().map(|i| cut(all[i])).collect::<Vec<_>>().join("\n")
}

// ---------------------------------------------------------------- the report
#[derive(Serialize, Clone, Default)]
pub struct Report { pub name: String, pub path: String, pub files: Vec<String>, pub text: String, pub discord: String, pub url: String, pub built: String, pub system: String, pub graphics: String }

fn url_encode(t: &str) -> String {
    t.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect()
}
// Windows cuts addresses of more than about 2000 characters: the page gets the short facts, the zip and the clipboard the rest
const URL_MAX: usize = 1950;

pub fn make(root: &Path, kind: &str, title: &str, step: &str, error: &str) -> Result<Report, String> {
    let words = private_words(root);
    let build = root.join("build");
    let out = dir(root);
    std::fs::create_dir_all(&out).map_err(|e| format!("{}: {e}", out.display()))?;
    let mut files: Vec<(String, String)> = Vec::new();
    for n in ["launcher.log", "launcher.log.1", "play.log", "setup.log", "setup_before.log", "bridge.log", "bridge.log.pcsx2", "play_d3d11.log", "bridge_d3d11.log", "spielen_adapter.log", "bridge_adapter.log", "start_error.txt", "region.txt", "renderer.txt", "adapter.txt", ".build_stuck", "ts2/BUILT_FOR", "ts2/CURRENT"] {
        if let Some(t) = read_part(&build.join(n)) { if !t.trim().is_empty() { files.push((n.replace('/', "_").trim_start_matches('.').to_string(), clean(&t, &words))); } }
    }
    if let Some(t) = read_part(&ini_read_path(root)) { files.push(("settings.ini".into(), clean(&clean_settings(&t), &words))); }
    if let Some(t) = read_part(&cfg_dir().join("launcher.conf")) { files.push(("launcher.conf".into(), clean(&t, &words))); }
    let get = |n: &str| files.iter().find(|(f, _)| f == n).map(|(_, t)| t.clone()).unwrap_or_default();
    let play = get("play.log");
    let (sys, gfx, built) = (system(), graphics(&play), game_built_from(root, &play));
    let gfx = if gfx.is_empty() { "unknown".to_string() } else { gfx };
    let (title, step, error) = (clean(title, &words), clean(step, &words), clean(error, &words));
    let main_log = match kind { "setup" => get("setup.log"), "update" => get("launcher.log"), _ => play.clone() };
    let lines = key_lines(&main_log, 24);
    let version = game_version(root);
    let ts = now(); let name = format!("ts2-report-{}.zip", ts.replace(['-', ':'], "").replace(' ', "-"));
    let mut facts = vec![format!("- Version: {version} (launcher {})", env!("CARGO_PKG_VERSION")), format!("- Game on this PC: {built}"), format!("- System: {sys}"), format!("- Graphics: {gfx}")];
    let region = disc_region(root); if !region.is_empty() { facts.push(format!("- Disc: {region}")); }
    if managed() { facts.push("- Started by RecompLauncher".into()); }
    if !step.is_empty() { facts.push(format!("- Step: {step}")); }
    if !error.is_empty() { facts.push(format!("- Message: {}", error.lines().next().unwrap_or("").chars().take(300).collect::<String>())); }
    let facts = facts.join("\n");
    let ask = "**What happened?**\n(what did you do, what did you see?)\n";
    let drop = format!("**Logs:** please drag `{name}` into this box, the folder with it is open.\n");
    let text = format!("{ask}\n{drop}\n**About this PC**\n{facts}\n\n**Log**\n```\n{lines}\n```\n");
    files.insert(0, ("report.txt".into(), format!("{title}\n{ts} UTC\n\n{facts}\n\n{lines}\n")));

    let mut raw = Vec::new();
    {
        let mut z = zip::ZipWriter::new(std::io::Cursor::new(&mut raw));
        let o = zip::write::SimpleFileOptions::default().compression_method(zip::CompressionMethod::Deflated);
        for (n, t) in &files { z.start_file(n.as_str(), o).map_err(|e| e.to_string())?; z.write_all(t.as_bytes()).map_err(|e| e.to_string())?; }
        z.finish().map_err(|e| e.to_string())?;
    }
    let path = out.join(&name);
    std::fs::write(&path, raw).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut old: Vec<PathBuf> = std::fs::read_dir(&out).map(|r| r.flatten().map(|e| e.path()).filter(|p| p.extension().map(|x| x == "zip").unwrap_or(false)).collect()).unwrap_or_default();
    old.sort(); while old.len() > 5 { let _ = std::fs::remove_file(old.remove(0)); }

    // the address of the new issue: as many log lines as fit
    let head = format!("https://github.com/{REPO_NAME}/issues/new?title={}&body=", url_encode(&format!("[{version}] {title}").chars().take(110).collect::<String>()));
    let mut keep: Vec<&str> = lines.lines().collect();
    let url = loop {
        let b = if keep.is_empty() { format!("{ask}\n{drop}\n**About this PC**\n{facts}\n") } else { format!("{ask}\n{drop}\n**About this PC**\n{facts}\n\n**Log**\n```\n{}\n```\n", keep.join("\n")) };
        let u = format!("{head}{}", url_encode(&b));
        if u.len() <= URL_MAX || keep.is_empty() { break u; }
        keep.remove(0);
    };
    let mut discord = format!("**{title}**\n{facts}\n```\n{lines}\n```");
    let mut k: Vec<&str> = lines.lines().collect();
    while discord.chars().count() > 1900 && !k.is_empty() { k.remove(0); discord = format!("**{title}**\n{facts}\n```\n{}\n```", k.join("\n")); }
    note(root, &format!("report made: {name} ({title})"));
    Ok(Report { name, path: path.to_string_lossy().into(), files: files.into_iter().map(|(n, _)| n).collect(), text, discord, url, built, system: sys, graphics: gfx })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn dates() { assert_eq!(stamp(0), "1970-01-01 00:00:00"); assert_eq!(stamp(1_798_630_987), "2026-12-30 11:43:07"); assert_eq!(stamp(1_709_164_800), "2024-02-29 00:00:00"); }
    #[test]
    fn nothing_private_stays() {
        let w: Vec<(String, String)> = [("D:\\Spiele\\Max\\TS2", "<game folder>"), ("Max Muster", "<user>"), ("MAXPC", "<pc>"), ("Zed", "<player>")].iter().map(|(a, b)| (a.to_string(), b.to_string())).collect();
        let c = |t: &str| clean(t, &w);
        assert_eq!(c("C:\\Users\\Max Muster\\Desktop\\a.iso"), "C:\\Users\\<user>\\Desktop\\a.iso");
        assert_eq!(c("C:/Users/anna/x /home/bob/y"), "C:/Users/<user>/x /home/<user>/y");
        assert_eq!(c("home /home/bob failed: disk full"), "home /home/<user> failed: disk full");
        assert_eq!(c("/home/<user>/x"), "/home/<user>/x");
        assert_eq!(c("D:\\Spiele\\Max\\TS2\\app and D:/Spiele/Max/TS2/app"), "<game folder>\\app and <game folder>/app");
        assert_eq!(c("on maxpc, Zed joined, Zedernholz"), "on <pc>, <player> joined, Zedernholz");
        assert_eq!(c("server 84.12.3.200:27713, local 192.168.1.4 and 127.0.0.1"), "server x.x.x.x:27713, local x.x.x.x and 127.0.0.1");
        assert_eq!(c("virtual 10.13.0.5 Version 1.2.3.4 driver 32.0.15.6094"), "virtual 10.13.0.5 Version 1.2.3.4 driver 32.0.15.6094");
        assert_eq!(c("from 2a02:810d:1::5 at 12:43:07"), "from x:x::x at 12:43:07");
        assert_eq!(c("mail me.you@example.com, sym@GLIBC_2.2.5, std::added"), "mail <mail>, sym@GLIBC_2.2.5, std::added");
        assert_eq!(c("Grüße /home/jörg/ünd"), "Grüße /home/<user>/ünd");
        assert_eq!(clean_settings("online_name=Zed\nvsync=1\nprofile_name=x\npassword=1\n"), "vsync=1\n");
    }
    #[test]
    fn a_report_is_complete_and_clean() {
        let d = std::env::temp_dir().join(format!("ts2_rep_{}", std::process::id())); let _ = std::fs::remove_dir_all(&d);
        let root = d.join("app"); std::fs::create_dir_all(root.join("build").join("ts2")).unwrap();
        std::fs::write(d.join("VERSION"), "1.6.9\n").unwrap();
        std::fs::write(root.join("build").join("setup.log"), format!("start /home/someone/iso\n{}error: no space left on device\nERROR Build failed\n", "compile unit ok, a long line that fills the log\n".repeat(400))).unwrap();
        std::fs::write(root.join("build").join("play.log"), format!("[ts2gs] GL: Radeon RX 580 Series | 4.5.0\n[diag] Crystal Cut 1.6.8 | edition ?\n{}\n", "[framerate] 250 flips\n".repeat(200_000))).unwrap();
        for _ in 0..2 { make(&root, "setup", "Setup failed: Build failed", "Compiling", "Build failed").unwrap(); }
        let r = make(&root, "setup", "Setup failed: Build failed", "Compiling", "Build failed").unwrap();
        assert!(r.url.len() <= URL_MAX && r.url.starts_with("https://github.com/Destinity13/") && r.url.contains("no%20space%20left"), "{}", r.url.len());
        assert!(r.discord.chars().count() <= 1900 && r.discord.contains("no space left") && r.graphics.starts_with("Radeon RX 580"));
        let mut z = zip::ZipArchive::new(std::fs::File::open(&r.path).unwrap()).unwrap();
        let mut all = String::new(); for i in 0..z.len() { z.by_index(i).unwrap().read_to_string(&mut all).unwrap(); }
        assert!(all.contains("<user>") && !all.contains("someone") && all.contains("bytes left out"));
        assert!(r.files.iter().any(|f| f == "launcher.log") && r.files[0] == "report.txt");
        let _ = std::fs::remove_dir_all(&d);
    }
}
