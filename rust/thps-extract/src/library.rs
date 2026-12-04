//! Disc identification and packaging helpers shared by the CLI and the builder UI. Contains no game data.

use crate::iso::Disc;
use crate::pipeline::{self, Options};
use std::fs::File;
use std::io::BufReader;
use std::path::{Path, PathBuf};
use thpkg_core::pack::PackReader;

/// Resolves a `.cue` sheet to its first FILE entry; other paths pass through.
pub fn resolve_image(p: &Path) -> Result<PathBuf, String> {
    if p.extension().is_some_and(|e| e.eq_ignore_ascii_case("cue")) {
        let text = std::fs::read_to_string(p).map_err(|e| format!("{}: {e}", p.display()))?;
        let line = text.lines().find(|l| l.trim_start().to_ascii_uppercase().starts_with("FILE")).ok_or("cue: no FILE entry")?;
        let name = line.split('"').nth(1).ok_or("cue: FILE name not quoted")?;
        return Ok(p.parent().unwrap_or(Path::new(".")).join(name));
    }
    Ok(p.to_path_buf())
}

pub fn open_disc(p: &Path) -> Result<Disc<BufReader<File>>, String> {
    let img = resolve_image(p)?;
    let f = File::open(&img).map_err(|e| format!("{}: {e}", img.display()))?;
    Disc::open(BufReader::with_capacity(1 << 20, f)).map_err(|e| e.to_string())
}

/// Human name and file stem for a game id (0 = unrecognised).
pub fn game_title(id: u32) -> (&'static str, &'static str) {
    match id {
        pipeline::GAME_THPS1 => ("Tony Hawk's Pro Skater", "thps1"),
        pipeline::GAME_THPS2 => ("Tony Hawk's Pro Skater 2", "thps2"),
        pipeline::GAME_THPS3 => ("Tony Hawk's Pro Skater 3", "thps3"),
        pipeline::GAME_THPS4 => ("Tony Hawk's Pro Skater 4", "thps4"),
        pipeline::GAME_SPIDERMAN => ("Spider-Man", "spiderman"),
        _ => ("Unrecognised disc", "disc"),
    }
}

#[derive(Debug, Clone)]
pub struct DiscSummary {
    pub game_id: u32,
    pub title: &'static str,
    pub stem: &'static str,
    pub boot_file: Option<String>,
    pub file_count: usize,
}

/// Reads only the disc's directory and SYSTEM.CNF to identify the game.
pub fn inspect_disc(p: &Path) -> Result<DiscSummary, String> {
    let mut disc = open_disc(p)?;
    let files = disc.list_files().map_err(|e| e.to_string())?;
    let boot_file = match files.iter().find(|f| f.path.rsplit(['/', '\\']).next().is_some_and(|n| n.trim_end_matches(";1").eq_ignore_ascii_case("SYSTEM.CNF"))) {
        Some(cnf) => {
            let text = disc.read_file(cnf).map_err(|e| e.to_string())?;
            pipeline::boot_file(&String::from_utf8_lossy(&text))
        }
        None => None,
    };
    let game_id = boot_file.as_deref().map(pipeline::game_id_for).unwrap_or(0);
    let (title, stem) = game_title(game_id);
    Ok(DiscSummary { game_id, title, stem, boot_file, file_count: files.len() })
}

#[derive(Debug, Clone)]
pub struct BuildResult {
    pub output: PathBuf,
    pub assets: usize,
    pub bytes: usize,
    pub warnings: Vec<String>,
}

/// Packs the disc into `<out_dir>/<stem>.thpkg`, verifying the written package.
pub fn build_package(p: &Path, out_dir: &Path, opts: &Options) -> Result<BuildResult, String> {
    let summary = inspect_disc(p)?;
    let mut disc = open_disc(p)?;
    let (bytes, rep) = pipeline::pack_disc(&mut disc, opts).map_err(|e| e.to_string())?;
    PackReader::open(&bytes).map_err(|c| format!("self-check failed: code {c}"))?;
    std::fs::create_dir_all(out_dir).map_err(|e| format!("{}: {e}", out_dir.display()))?;
    let output = out_dir.join(format!("{}.thpkg", summary.stem));
    std::fs::write(&output, &bytes).map_err(|e| format!("{}: {e}", output.display()))?;
    Ok(BuildResult { output, assets: rep.assets, bytes: bytes.len(), warnings: rep.warnings })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn titles_and_cue_resolution() {
        assert_eq!(game_title(pipeline::GAME_THPS2).1, "thps2");
        assert_eq!(game_title(0).1, "disc");
        let dir = std::env::temp_dir().join(format!("thps_lib_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let cue = dir.join("a.cue");
        std::fs::write(&cue, "FILE \"Game (USA).bin\" BINARY\n  TRACK 01 MODE2/2352\n").unwrap();
        assert_eq!(resolve_image(&cue).unwrap(), dir.join("Game (USA).bin"));
        assert!(inspect_disc(&dir.join("missing.bin")).is_err());
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
