//! Disc -> `.thpkg` pipeline (ADR-010).

use crate::classify::{self, Kind};
use crate::iso::{Disc, IsoFile};
use crate::{cdwad, fnt, names, pre, psx, trg, vab, Error, Result};
use std::io::{Read, Seek};
use thpkg_core::pack::PackBuilder;

#[derive(Debug, Clone, Default)]
pub struct Options {
    /// Fail on any asset that does not validate (default: store it as `BLOB` and warn).
    pub strict: bool,
    /// Include `.STR` FMV/audio streams as raw 2352-byte sectors (`STRX`). Large.
    pub with_streams: bool,
    /// Include only the audio of the `.STR` streams (the music, without the video) as raw audio sectors (`STRX`). Small. Ignored when
    /// `with_streams` is set (the whole stream contains it).
    pub audio_streams: bool,
    /// A text file of candidate file names, one per line (`#` starts a comment), tried against the hash-keyed archives' unnamed
    /// entries (ADR-081). A name is only used when its hash equals an entry's, so a wrong or foreign list cannot mislabel a file.
    /// When `None`, the `THPS_NAMES_FILE` environment variable names one.
    pub names_file: Option<std::path::PathBuf>,
}

#[derive(Debug, Default)]
pub struct Report {
    pub game_id: u32,
    pub boot_file: Option<String>,
    pub assets: usize,
    pub warnings: Vec<String>,
}

pub const GAME_THPS1: u32 = 1;
pub const GAME_THPS2: u32 = 2;
pub const GAME_THPS3: u32 = 3;
pub const GAME_THPS4: u32 = 4;
/// Spider-Man (USA, 2000): the THPS1 engine with name-keyed archives and newer `.TRG` files.
pub const GAME_SPIDERMAN: u32 = 5;

/// Extracts the boot executable's base name (upper-case) from SYSTEM.CNF text.
pub fn boot_file(cnf: &str) -> Option<String> {
    let line = cnf.lines().find(|l| l.trim_start().to_ascii_uppercase().starts_with("BOOT"))?;
    let rest = line.split_once("cdrom:")?.1;
    let rest = rest.trim_start_matches(['\\', '/']);
    let name = rest.split([';', ' ', '\t', '\r']).next()?;
    let name = name.rsplit(['\\', '/']).next()?;
    (!name.is_empty()).then(|| name.to_ascii_uppercase())
}

pub fn game_id_for(boot: &str) -> u32 {
    match boot {
        "SLUS_008.60" => GAME_THPS1,
        "SLUS_010.66" => GAME_THPS2,
        "SLUS_014.19" => GAME_THPS3,
        "SLUS_014.85" => GAME_THPS4,
        "SLUS_008.75" => GAME_SPIDERMAN,
        _ => 0,
    }
}

fn unique(b: &PackBuilder, path: &str) -> String {
    if !b.contains(path) {
        return path.to_string();
    }
    (2..).map(|n| format!("{path}~{n}")).find(|p| !b.contains(p)).unwrap()
}

/// Validates `data` according to its kind and adds it (PRE archives are expanded).
fn add_asset(b: &mut PackBuilder, path: &str, name: &str, data: Vec<u8>, opts: &Options, rep: &mut Report) -> Result<()> {
    let kind = classify::classify(name);
    let checked: Result<[u8; 4]> = match kind {
        Kind::Psx => psx::parse(&data).map(|i| if i.is_dreamcast() { classify::PSX6 } else { classify::PSX4 }),
        Kind::Trg => trg::parse(&data).map(|_| classify::TRG2),
        Kind::Fnt => fnt::parse(&data).map(|_| classify::FNT4),
        Kind::Vab => vab::parse(&data).map(|_| classify::VAB7),
        Kind::Passthrough(t) => Ok(t),
        Kind::Pre => {
            return match pre::parse(&data) {
                Ok(entries) => {
                    for e in entries {
                        let p = unique(b, &format!("{path}/{}", e.name));
                        add_asset(b, &p, &e.name, data[e.range.clone()].to_vec(), opts, rep)?;
                    }
                    Ok(())
                }
                Err(e) if !opts.strict => {
                    rep.warnings.push(format!("{path}: {e}; stored as BLOB"));
                    b.add(&unique(b, path), classify::BLOB, data)?;
                    rep.assets += 1;
                    Ok(())
                }
                Err(e) => Err(e),
            };
        }
    };
    let (tag, payload) = match checked {
        Ok(t) => (t, data),
        Err(e) if !opts.strict => {
            rep.warnings.push(format!("{path}: {e}; stored as BLOB"));
            (classify::BLOB, data)
        }
        Err(e) => return Err(Error::Format(format!("{path}: {e}"))),
    };
    let p = unique(b, path);
    b.add(&p, tag, payload)?;
    rep.assets += 1;
    Ok(())
}

fn find<'a>(files: &'a [IsoFile], name: &str) -> Option<&'a IsoFile> {
    files.iter().find(|f| f.path.eq_ignore_ascii_case(name))
}

/// Unpacks a hash-keyed archive: names come from `names::recover` over the executable and every
/// member; members whose name is still unknown are stored as `hashed/<hash>.<ext by magic>`.
fn pack_hashed<R: Read + Seek>(
    b: &mut PackBuilder,
    disc: &mut Disc<R>,
    hed: &[cdwad::HashedEntry],
    wad_f: &IsoFile,
    boot: Option<&IsoFile>,
    opts: &Options,
    rep: &mut Report,
) -> Result<()> {
    let mut strings = std::collections::HashSet::new();
    if let Some(f) = boot {
        names::collect_strings(&disc.read_file(f)?, &mut strings);
    }
    let mut members = Vec::with_capacity(hed.len());
    for e in hed {
        let data = disc.read_file_range(wad_f, e.offset, e.size)?;
        names::collect_strings(&data, &mut strings);
        members.push(data);
    }
    let list_path = opts.names_file.clone().or_else(|| std::env::var_os("THPS_NAMES_FILE").map(std::path::PathBuf::from));
    if let Some(p) = list_path {
        match std::fs::read_to_string(&p) {
            Ok(text) => strings.extend(names::parse_name_list(&text)),
            Err(e) => rep.warnings.push(format!("names file {}: {e}", p.display())),
        }
    }
    let wanted = hed
        .iter()
        .zip(&members)
        .map(|(e, d)| (e.hash, <[u8; 4]>::try_from(d.get(..4).unwrap_or(&[0; 4])).unwrap_or([0; 4])))
        .collect();
    let found = names::recover(&wanted, &strings);
    let mut unnamed = 0usize;
    for (e, data) in hed.iter().zip(members) {
        let name = match found.get(&e.hash) {
            Some(n) => n.clone(),
            None => {
                unnamed += 1;
                format!("hashed/{:08x}.{}", e.hash, names::extension_from_magic(&data))
            }
        };
        let path = unique(b, &name);
        add_asset(b, &path, &name, data, opts, rep)?;
    }
    rep.warnings.push(format!(
        "hash-keyed archive: {} of {} names recovered; {unnamed} stored under hashed/ (ADR-022)",
        hed.len() - unnamed,
        hed.len()
    ));
    Ok(())
}

/// Splits `COMPILED.XA` into songs (`xa::split_songs`) and adds them as `music/NN.xa` (raw sectors of one channel, silence trimmed) with the
/// index `music/songs.txt` (`NN slot channel start-seconds seconds`). `Ok(false)`: not a raw image or no songs found, so the caller keeps the
/// file as it was.
fn pack_music_file<R: Read + Seek>(b: &mut PackBuilder, disc: &mut Disc<R>, f: &IsoFile, rep: &mut Report) -> Result<bool> {
    if !disc.is_raw() {
        rep.warnings.push(format!("{}: a cooked 2048-byte image has no XA audio; stored as a plain file", f.path));
        return Ok(false);
    }
    let raw = disc.read_raw_sectors(f.lba as u64, (f.size as u64).div_ceil(2048))?;
    let songs = crate::xa::split_songs(&raw, &Default::default())?;
    if songs.is_empty() {
        return Ok(false);
    }
    let mut index = String::new();
    for (i, s) in songs.iter().enumerate() {
        b.add(&format!("music/{:02}.xa", i + 1), classify::STRX, crate::xa::song_sectors(&raw, s))?;
        rep.assets += 1;
        index.push_str(&format!("{:02} {} {} {:.1} {:.1}\n", i + 1, s.slot, s.channel, s.start_secs, s.secs));
    }
    b.add("music/songs.txt", classify::TEXT, index.into_bytes())?;
    rep.assets += 1;
    Ok(true)
}

pub fn pack_disc<R: Read + Seek>(disc: &mut Disc<R>, opts: &Options) -> Result<(Vec<u8>, Report)> {
    let files = disc.list_files()?;
    let mut rep = Report::default();

    if let Some(cnf) = find(&files, "SYSTEM.CNF") {
        let text = disc.read_file(cnf)?;
        rep.boot_file = boot_file(&String::from_utf8_lossy(&text));
    }
    rep.game_id = rep.boot_file.as_deref().map(game_id_for).unwrap_or(0);
    let mut b = PackBuilder::new(rep.game_id);

    let wad_pair = find(&files, "CD.HED").zip(find(&files, "CD.WAD"));
    let mut consumed: Vec<&str> = Vec::new();
    if let Some((hed_f, wad_f)) = wad_pair {
        // THPS1's name-keyed HED. THPS2-4 use hash-keyed 12-byte entries (not decoded yet, ADR-010):
        // in lenient mode their HED/WAD are kept verbatim as BLOBs with a warning.
        let parsed = disc
            .read_file(hed_f)
            .and_then(|raw| cdwad::parse_hed(&raw))
            .and_then(|hed| cdwad::validate(&hed, wad_f.size as u64).map(|_| hed));
        match parsed {
            Ok(hed) => {
                consumed.push(&hed_f.path);
                consumed.push(&wad_f.path);
                for e in &hed {
                    let data = disc.read_file_range(wad_f, e.offset, e.size)?;
                    let path = unique(&b, &e.name);
                    add_asset(&mut b, &path, &e.name, data, opts, &mut rep)?;
                }
            }
            // Not a name-keyed HED: try the hash-keyed layout of THPS2 (ADR-022).
            Err(name_err) => {
                let hashed = disc
                    .read_file(hed_f)
                    .and_then(|raw| cdwad::parse_hashed_hed(&raw))
                    .and_then(|hed| cdwad::validate_hashed(&hed, wad_f.size as u64).map(|_| hed));
                match hashed {
                    Ok(hed) => {
                        consumed.push(&hed_f.path);
                        consumed.push(&wad_f.path);
                        let boot = rep.boot_file.as_deref().and_then(|n| find(&files, n));
                        pack_hashed(&mut b, disc, &hed, wad_f, boot, opts, &mut rep)?;
                    }
                    Err(e) if !opts.strict => {
                        rep.warnings.push(format!("{}: {name_err}; as hashed: {e}; archive stored undecoded", hed_f.path));
                    }
                    Err(e) => return Err(e),
                }
            }
        }
    }

    for f in &files {
        if consumed.contains(&f.path.as_str()) {
            continue;
        }
        let is_boot = rep.boot_file.as_deref().is_some_and(|n| f.path.eq_ignore_ascii_case(n));
        let path = format!("disc/{}", f.path);
        if opts.audio_streams && f.path.eq_ignore_ascii_case("COMPILED.XA") {
            // THPS 2-4's soundtrack (ADR-092): eight interleaved stereo channels of CD-XA audio. The 2048-byte "file" view of it cuts every
            // sector short, so the raw sectors are read and split into songs, one `music/NN.xa` asset each.
            match pack_music_file(&mut b, disc, f, &mut rep) {
                Ok(true) => continue,
                Ok(false) => {}
                Err(e) => rep.warnings.push(format!("{path}: {e}; stored as a plain file")),
            }
        }
        match classify::classify(&f.path) {
            Kind::Passthrough(t) if t == classify::STRX => {
                if !opts.with_streams && !opts.audio_streams {
                    continue;
                }
                let sectors = (f.size as u64).div_ceil(2048);
                match disc.read_raw_sectors(f.lba as u64, sectors) {
                    Ok(raw) => {
                        let raw = if opts.with_streams { raw } else { crate::xa::audio_only(&raw) };
                        if !raw.is_empty() {  // a stream with no audio has nothing to keep in the audio-only mode
                            b.add(&path, classify::STRX, raw)?;
                            rep.assets += 1;
                        }
                    }
                    Err(e) => rep.warnings.push(format!("{path}: {e}; skipped")),
                }
            }
            _ => {
                let data = disc.read_file(f)?;
                if is_boot {
                    b.add(&path, classify::EXEC, data)?;
                    rep.assets += 1;
                } else {
                    add_asset(&mut b, &path, &f.path, data, opts, &mut rep)?;
                }
            }
        }
    }
    Ok((b.finish()?, rep))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fixtures;
    use std::io::Cursor;
    use thpkg_core::pack::PackReader;

    #[test]
    fn boot_file_parsing() {
        assert_eq!(boot_file("BOOT = cdrom:\\SLUS_008.60;1\r\nTCB=4").as_deref(), Some("SLUS_008.60"));
        assert_eq!(boot_file("boot=cdrom:SLUS_010.66;1").as_deref(), Some("SLUS_010.66"));
        assert_eq!(boot_file("nothing here"), None);
        assert_eq!(game_id_for("SLUS_008.60"), 1);
        assert_eq!(game_id_for("SLUS_014.19"), 3);
        assert_eq!(game_id_for("SLUS_014.85"), 4);
        assert_eq!(game_id_for("OTHER"), 0);
    }

    fn pack(raw: bool, opts: &Options) -> (Vec<u8>, Report) {
        let img = fixtures::build_thps1_like(raw);
        let mut d = Disc::open(Cursor::new(img)).unwrap();
        pack_disc(&mut d, opts).unwrap()
    }

    #[test]
    fn packs_synthetic_disc_raw_and_cooked() {
        for raw in [true, false] {
            let (bytes, rep) = pack(raw, &Options { strict: true, with_streams: false, ..Options::default() });
            assert_eq!(rep.game_id, GAME_THPS1);
            assert!(rep.warnings.is_empty(), "{:?}", rep.warnings);
            let r = PackReader::open(&bytes).unwrap();
            let get = |p: &str| r.get(p).unwrap().unwrap_or_else(|| panic!("missing {p}"));
            assert_eq!(&get("lvl.psx").0.asset_type.to_le_bytes(), b"PSX4");
            assert_eq!(&get("lvl_t.trg").0.asset_type.to_le_bytes(), b"TRG2");
            assert_eq!(&get("start.fnt").0.asset_type.to_le_bytes(), b"FNT4");
            assert_eq!(&get("skate.vab").0.asset_type.to_le_bytes(), b"VAB7");
            assert_eq!(get("level.pre/bar1.bmp").1, b"BM-one");
            assert_eq!(&get("level.pre/mainf.fnt").0.asset_type.to_le_bytes(), b"FNT4");
            assert_eq!(get("title.bmp").1, b"BM-title");
            assert_eq!(get("title.bmp~2").1, b"BM-dupe");
            assert_eq!(&get("disc/slus_008.60").0.asset_type.to_le_bytes(), b"EXEC");
            assert!(r.get("disc/intro.str").unwrap().is_none());
            assert!(r.get("disc/cd.wad").unwrap().is_none());
            assert!(r.names().contains(&"level.pre/bar1.bmp".to_string()));
        }
    }

    #[test]
    fn music_only_keeps_the_audio_sectors_of_a_stream() {
        // the fixture's stream sectors carry no audio sub-header, so the music-only mode finds nothing to keep ...
        let (bytes, rep) = pack(true, &Options { strict: true, audio_streams: true, ..Options::default() });
        assert!(PackReader::open(&bytes).unwrap().get("disc/intro.str").unwrap().is_none());
        assert!(rep.warnings.is_empty());
        // ... and the full mode still wins when both are asked for
        let (bytes, _) = pack(true, &Options { strict: true, with_streams: true, audio_streams: true, ..Options::default() });
        assert_eq!(PackReader::open(&bytes).unwrap().get("disc/intro.str").unwrap().unwrap().1.len(), 2 * 2352);
        // the filter itself is tested on real sector layouts in xa::tests (audio_only_drops_video_and_decodes_the_same)
    }

    #[test]
    fn streams_are_raw_sectors_and_need_raw_images() {
        let (bytes, rep) = pack(true, &Options { strict: true, with_streams: true, ..Options::default() });
        let r = PackReader::open(&bytes).unwrap();
        let (e, p) = r.get("disc/intro.str").unwrap().unwrap();
        assert_eq!(&e.asset_type.to_le_bytes(), b"STRX");
        assert_eq!(p.len(), 2 * 2352); // 3000 bytes = 2 sectors
        assert!(rep.warnings.is_empty());
        let (_, rep2) = pack(false, &Options { strict: false, with_streams: true, ..Options::default() });
        assert!(rep2.warnings.iter().any(|w| w.contains("intro.str") || w.contains("INTRO.STR")));
    }

    #[test]
    fn lenient_vs_strict_on_corrupt_asset() {
        let wad_member = vec![0xEE; 40]; // not a valid PSX
        let hed = cdwad::build_hed(&[("bad.psx", 0, 40)]);
        let img = fixtures::build_disc(&[("CD.HED", hed), ("CD.WAD", wad_member)], true);
        let mut d = Disc::open(Cursor::new(img.clone())).unwrap();
        let (bytes, rep) = pack_disc(&mut d, &Options::default()).unwrap();
        assert_eq!(rep.warnings.len(), 1);
        let r = PackReader::open(&bytes).unwrap();
        assert_eq!(&r.get("bad.psx").unwrap().unwrap().0.asset_type.to_le_bytes(), b"BLOB");
        let mut d = Disc::open(Cursor::new(img)).unwrap();
        assert!(pack_disc(&mut d, &Options { strict: true, with_streams: false, ..Options::default() }).is_err());
    }

    #[test]
    fn hed_pointing_past_wad_is_an_error() {
        let hed = cdwad::build_hed(&[("a.bmp", 0, 99999)]);
        let img = fixtures::build_disc(&[("CD.HED", hed), ("CD.WAD", vec![1; 10])], false);
        let mut d = Disc::open(Cursor::new(img.clone())).unwrap();
        assert!(pack_disc(&mut d, &Options { strict: true, with_streams: false, ..Options::default() }).is_err());
        // Lenient: archive kept verbatim, one warning, no panic.
        let mut d = Disc::open(Cursor::new(img)).unwrap();
        let (bytes, rep) = pack_disc(&mut d, &Options::default()).unwrap();
        assert_eq!(rep.warnings.len(), 1);
        let r = PackReader::open(&bytes).unwrap();
        assert!(r.get("disc/cd.wad").unwrap().is_some());
        assert!(r.get("disc/cd.hed").unwrap().is_some());
    }
}
