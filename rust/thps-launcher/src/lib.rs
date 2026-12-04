//! UI-independent launcher logic: one disc, one background build, the package folder and the command that starts the viewer.
//! No window needed to test it; `main.rs` is only the egui front end.

use std::ffi::OsString;
use std::path::{Path, PathBuf};
use std::sync::mpsc::{channel, Receiver, Sender};
use thps_extract::library::{build_package, inspect_disc, BuildResult, DiscSummary};
use thps_extract::pipeline::Options;

const DISC_EXTENSIONS: [&str; 4] = ["cue", "bin", "img", "iso"];

pub fn is_disc_file(p: &Path) -> bool {
    p.extension().and_then(|e| e.to_str()).is_some_and(|e| DISC_EXTENSIONS.iter().any(|d| d.eq_ignore_ascii_case(e)))
}

/// Where packages are written: `$XDG_DATA_HOME/thps-sandbox`, `~/.local/share/thps-sandbox` (Windows: under `%USERPROFILE%`), or `./packages`.
pub fn default_out_dir() -> PathBuf {
    #[cfg(windows)]
    if let Some(d) = std::env::var_os("LOCALAPPDATA").filter(|v| !v.is_empty()) {
        return PathBuf::from(d).join("thps-sandbox");
    }
    if let Some(d) = std::env::var_os("XDG_DATA_HOME").filter(|v| !v.is_empty()) {
        return PathBuf::from(d).join("thps-sandbox");
    }
    if let Some(h) = std::env::var_os("HOME").or_else(|| std::env::var_os("USERPROFILE")) {
        return PathBuf::from(h).join(".local/share/thps-sandbox");
    }
    PathBuf::from("packages")
}

/// Finds the viewer: next to the launcher, in a CMake `build/engine` next to the source tree the launcher was built from, or in the working directory.
pub fn find_viewer() -> Option<PathBuf> {
    let mut c = Vec::new();
    if let Some(d) = std::env::current_exe().ok().and_then(|e| e.parent().map(Path::to_path_buf)) {
        for name in ["thps_viewer", "thps_viewer.exe"] {
            c.push(d.join(name));
            c.push(d.join("../../build/engine").join(name)); // target/release/ -> build/engine/
            c.push(d.join("../../../build/engine").join(name)); // target/<triple>/release/
        }
    }
    for rel in ["build/engine/thps_viewer", "build/engine/thps_viewer.exe", "thps_viewer"] {
        c.push(PathBuf::from(rel));
    }
    c.into_iter().find(|p| p.is_file())
}

/// `thps1` .. `thps4` for a package file of that name (the builder names a package after its game), else None.
pub fn game_of_package(p: &Path) -> Option<u32> {
    let s = p.file_stem()?.to_str()?;
    s.strip_prefix("thps")?.parse().ok().filter(|n| (1..=4).contains(n))
}

/// Viewer arguments for playing `pkg`. Levels of THPS 2-4 take the skater tables from THPS 1's package when it sits in the same folder.
/// `extra` is split on spaces and appended (more viewer options, e.g. `--experiment portal`).
pub fn play_args(pkg: &Path, level: &str, extra: &str) -> Vec<OsString> {
    let mut a: Vec<OsString> = vec![pkg.into()];
    let level = level.trim();
    if !level.is_empty() {
        a.push("--level".into());
        a.push(level.into());
    }
    a.push("--skate".into());
    if game_of_package(pkg).is_some_and(|g| g != 1) {
        let t1 = pkg.with_file_name("thps1.thpkg");
        if t1.is_file() {
            a.push("--tables".into());
            a.push(t1.into());
        }
    }
    a.extend(extra.split_whitespace().map(OsString::from));
    a
}

#[derive(Debug, Clone, PartialEq)]
pub enum Status {
    Idle,
    Building,
    Done { output: PathBuf, assets: usize, bytes: usize },
    Failed(String),
}

enum Event {
    Finished(Result<BuildResult, String>),
}

/// One disc, built on a worker thread. Call `poll` once per UI frame.
pub struct Session {
    pub disc: Option<PathBuf>,
    pub summary: Option<Result<DiscSummary, String>>,
    pub status: Status,
    pub out_dir: PathBuf,
    /// The music: the audio sectors of the `.STR` streams (no video). Off by default: the sandbox does not play it.
    pub audio_streams: bool,
    pub log: Vec<String>,
    tx: Sender<Event>,
    rx: Receiver<Event>,
}

impl Session {
    pub fn new(out_dir: PathBuf) -> Self {
        let (tx, rx) = channel();
        Session { disc: None, summary: None, status: Status::Idle, out_dir, audio_streams: false, log: Vec::new(), tx, rx }
    }

    pub fn busy(&self) -> bool {
        self.status == Status::Building
    }

    /// Picks a disc image or `.cue` (a `.bin` with a `.cue` beside it counts as that `.cue`). Ignored while building or for other file types.
    pub fn select(&mut self, path: PathBuf) -> bool {
        if self.busy() || !is_disc_file(&path) {
            return false;
        }
        let path = if path.extension().is_some_and(|e| e.eq_ignore_ascii_case("bin")) && path.with_extension("cue").exists() { path.with_extension("cue") } else { path };
        let summary = inspect_disc(&path);
        self.log.push(match &summary {
            Ok(s) => format!("{}: {}", path.display(), s.title),
            Err(e) => format!("{}: not readable ({e})", path.display()),
        });
        self.disc = Some(path);
        self.summary = Some(summary);
        self.status = Status::Idle;
        true
    }

    /// True when the picked disc is a game the builder knows.
    pub fn buildable(&self) -> bool {
        !self.busy() && self.summary.as_ref().is_some_and(|s| s.as_ref().is_ok_and(|s| s.game_id != 0))
    }

    /// Starts the build on a worker thread. False when there is nothing buildable.
    pub fn start(&mut self) -> bool {
        if !self.buildable() {
            return false;
        }
        let (path, out, tx) = (self.disc.clone().expect("buildable has a disc"), self.out_dir.clone(), self.tx.clone());
        let opts = Options { audio_streams: self.audio_streams, ..Options::default() };
        self.status = Status::Building;
        self.log.push(format!("building {} into {}", path.display(), out.display()));
        std::thread::spawn(move || {
            let _ = tx.send(Event::Finished(build_package(&path, &out, &opts)));
        });
        true
    }

    pub fn poll(&mut self) {
        while let Ok(Event::Finished(r)) = self.rx.try_recv() {
            match r {
                Ok(r) => {
                    self.log.push(format!("wrote {} ({} assets, {} bytes)", r.output.display(), r.assets, r.bytes));
                    for w in r.warnings.iter().take(20) {
                        self.log.push(format!("  warning: {w}"));
                    }
                    self.status = Status::Done { output: r.output, assets: r.assets, bytes: r.bytes };
                }
                Err(e) => {
                    self.log.push(format!("failed: {e}"));
                    self.status = Status::Failed(e);
                }
            }
        }
    }

    /// Game packages already in the output folder (`thps1.thpkg` .. `thps4.thpkg`), by name.
    pub fn library(&self) -> Vec<PathBuf> {
        let mut v: Vec<PathBuf> = std::fs::read_dir(&self.out_dir)
            .map(|rd| rd.flatten().map(|e| e.path()).filter(|p| p.extension().is_some_and(|e| e == "thpkg") && game_of_package(p).is_some()).collect())
            .unwrap_or_default();
        v.sort();
        v
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn disc_filter_and_selection() {
        assert!(is_disc_file(Path::new("A.CUE")) && is_disc_file(Path::new("x.iso")) && !is_disc_file(Path::new("notes.txt")));
        let mut s = Session::new(std::env::temp_dir().join("thps_launcher_test_none"));
        assert!(!s.select(PathBuf::from("readme.txt")));
        assert!(!s.buildable() && !s.start());
        assert!(s.select(PathBuf::from("/nonexistent/game.cue")));
        assert!(matches!(s.summary, Some(Err(_))));
        assert!(!s.buildable() && !s.start(), "an unreadable disc cannot be built");
        assert!(!s.busy());
    }

    #[test]
    fn package_names_and_play_args() {
        assert_eq!(game_of_package(Path::new("/x/thps3.thpkg")), Some(3));
        assert_eq!(game_of_package(Path::new("/x/spidey.thpkg")), None);
        assert_eq!(game_of_package(Path::new("/x/thps9.thpkg")), None);
        let dir = std::env::temp_dir().join(format!("thps_launcher_args_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let strs = |v: Vec<OsString>| v.into_iter().map(|s| s.to_string_lossy().into_owned()).collect::<Vec<_>>();
        let p1 = dir.join("thps1.thpkg");
        assert_eq!(strs(play_args(&p1, "warehouse", "")), [p1.to_string_lossy(), "--level".into(), "warehouse".into(), "--skate".into()]);
        assert_eq!(strs(play_args(&p1, "  ", "--experiment portal  --mute"))[1..], ["--skate", "--experiment", "portal", "--mute"]);
        let p2 = dir.join("thps2.thpkg");
        assert!(!strs(play_args(&p2, "hangar", "")).contains(&"--tables".to_string()), "no THPS 1 package, no tables argument");
        std::fs::write(&p1, b"x").unwrap();
        let a = strs(play_args(&p2, "hangar", ""));
        let i = a.iter().position(|x| x == "--tables").expect("tables argument");
        assert_eq!(a[i + 1], p1.to_string_lossy());
        std::fs::write(dir.join("notes.txt"), b"x").unwrap();
        std::fs::write(dir.join("spidey.thpkg"), b"x").unwrap();
        let mut s = Session::new(dir.clone());
        assert_eq!(s.library(), vec![p1.clone()], "only thps1..4 packages are listed");
        s.out_dir = dir.join("missing");
        assert!(s.library().is_empty());
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
