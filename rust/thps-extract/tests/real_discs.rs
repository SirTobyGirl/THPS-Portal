//! Integration tests against the user's own retail discs. All `#[ignore]`d: run with
//!   THPS_TEST_DISCS_DIR=/path/to/roms cargo test -p thps-extract -- --ignored
//! The directory is searched recursively for `.cue` / `.ccd`+`.img` images. No game data is
//! ever written into the repository; packages go to a temp dir that is removed afterwards.

use std::fs::File;
use std::io::BufReader;
use std::path::{Path, PathBuf};
use thps_extract::cdwad;
use thps_extract::iso::Disc;
use thps_extract::pipeline::{pack_disc, Options, GAME_THPS1, GAME_THPS2};
use thps_extract::{fnt, psx, trg, vab};
use thpkg_core::pack::PackReader;

fn discs_dir() -> Option<PathBuf> {
    std::env::var_os("THPS_TEST_DISCS_DIR").map(PathBuf::from)
}

/// (data image path) for every disc found.
fn find_images(dir: &Path, out: &mut Vec<PathBuf>) {
    let Ok(rd) = std::fs::read_dir(dir) else { return };
    for e in rd.flatten() {
        let p = e.path();
        if p.is_dir() {
            find_images(&p, out);
        } else if let Some(ext) = p.extension().and_then(|x| x.to_str()) {
            match ext.to_ascii_lowercase().as_str() {
                "bin" | "img" => out.push(p),
                _ => {}
            }
        }
    }
}

fn images() -> Vec<PathBuf> {
    let dir = discs_dir().expect("set THPS_TEST_DISCS_DIR to run the ignored real-disc tests");
    let mut v = Vec::new();
    find_images(&dir, &mut v);
    v.sort();
    assert!(!v.is_empty(), "no .bin/.img images under {}", dir.display());
    v
}

fn open(p: &Path) -> Disc<BufReader<File>> {
    Disc::open(BufReader::with_capacity(1 << 20, File::open(p).unwrap())).unwrap_or_else(|e| panic!("{}: {e}", p.display()))
}

#[test]
#[ignore]
fn every_disc_opens_and_lists() {
    for img in images() {
        let mut d = open(&img);
        let files = d.list_files().unwrap();
        assert!(files.iter().any(|f| f.path.eq_ignore_ascii_case("SYSTEM.CNF")), "{}", img.display());
        println!("{}: {} files, raw={}", img.display(), files.len(), d.is_raw());
    }
}

#[test]
#[ignore]
fn every_disc_packs_and_roundtrips() {
    for img in images() {
        let mut d = open(&img);
        let (bytes, rep) = pack_disc(&mut d, &Options::default()).unwrap();
        let r = PackReader::open(&bytes).unwrap();
        // Every payload CRC must verify.
        for n in r.names() {
            r.get(&n).unwrap_or_else(|c| panic!("{n}: crc/code {c}")).unwrap_or_else(|| panic!("missing {n}"));
        }
        println!(
            "{}: game_id {} boot {:?} assets {} warnings {}",
            img.display(),
            rep.game_id,
            rep.boot_file,
            rep.assets,
            rep.warnings.len()
        );
        for w in rep.warnings.iter().take(5) {
            println!("  warn: {w}");
        }
    }
}

/// The THPS1 USA disc is the format reference: its HED/WAD/PSX/TRG/FNT/VAB/PRE parse with zero warnings.
#[test]
#[ignore]
fn thps1_has_zero_warnings_in_strict_mode_and_expected_counts() {
    let mut found = false;
    for img in images() {
        let mut d = open(&img);
        let files = d.list_files().unwrap();
        let Some(cnf) = files.iter().find(|f| f.path.eq_ignore_ascii_case("SYSTEM.CNF")) else { continue };
        let text = String::from_utf8_lossy(&d.read_file(cnf).unwrap()).into_owned();
        if !text.to_ascii_uppercase().contains("SLUS_008.60") {
            continue;
        }
        found = true;
        let (bytes, rep) = pack_disc(&mut d, &Options { strict: true, with_streams: false, ..Options::default() }).unwrap();
        assert_eq!(rep.game_id, GAME_THPS1);
        assert!(rep.warnings.is_empty());
        let r = PackReader::open(&bytes).unwrap();
        let mut counts = std::collections::BTreeMap::<String, usize>::new();
        for n in r.names() {
            let (e, _) = r.get(&n).unwrap().unwrap();
            *counts.entry(String::from_utf8_lossy(&e.asset_type.to_le_bytes()).into_owned()).or_default() += 1;
        }
        println!("{counts:?}");
        assert_eq!(counts.get("PSX4"), Some(&88));
        assert_eq!(counts.get("TRG2"), Some(&9));
        assert_eq!(counts.get("VAB7"), Some(&10));
        assert!(counts.get("FNT4").copied().unwrap_or(0) >= 11);
        assert!(!counts.contains_key("PSX6"));
    }
    assert!(found, "THPS1 (SLUS_008.60) not found under THPS_TEST_DISCS_DIR");
}

/// HED entries tile the WAD on 2048-byte boundaries and the listed VAB sizes sum exactly.
#[test]
#[ignore]
fn thps1_hed_and_vab_invariants() {
    for img in images() {
        let mut d = open(&img);
        let files = d.list_files().unwrap();
        let (Some(h), Some(w)) = (
            files.iter().find(|f| f.path.eq_ignore_ascii_case("CD.HED")),
            files.iter().find(|f| f.path.eq_ignore_ascii_case("CD.WAD")),
        ) else {
            continue;
        };
        let Ok(hed) = cdwad::parse_hed(&d.read_file(h).unwrap()) else {
            println!("{}: not a name-keyed HED (THPS2-4 style), skipped", img.display());
            continue;
        };
        cdwad::validate(&hed, w.size as u64).unwrap();
        assert!(hed.iter().all(|e| e.offset.is_multiple_of(2048)), "unaligned WAD offset");
        for e in hed.iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".vab")) {
            let data = d.read_file_range(w, e.offset, e.size).unwrap();
            let v = vab::parse(&data).unwrap();
            let last = v.vag_ranges.last().unwrap();
            assert_eq!(last.end, data.len(), "{}: VAG sizes should account for all data", e.name);
            let pcm = vab::decode_adpcm(&data[v.vag_ranges[0].clone()]);
            assert!(!pcm.is_empty());
        }
        for e in hed.iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".psx")) {
            let data = d.read_file_range(w, e.offset, e.size).unwrap();
            let p = psx::parse(&data).unwrap();
            assert_eq!(p.version, 0x0002_0004, "{}", e.name);
        }
        for e in hed.iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".trg")) {
            let data = d.read_file_range(w, e.offset, e.size).unwrap();
            // Other Neversoft titles with a name-keyed HED (e.g. Spider-Man) ship `.TRG` version 0x10002;
            // only version 2 is the THPS1 format specified in the clean-room format spec.
            if data.get(4..8) != Some(&2u32.to_le_bytes()[..]) {
                println!("{}: {} has a non-THPS1 TRG version, skipped", img.display(), e.name);
                continue;
            }
            trg::parse(&data).unwrap();
        }
        for e in hed.iter().filter(|e| e.name.to_ascii_lowercase().ends_with(".fnt")) {
            fnt::parse(&d.read_file_range(w, e.offset, e.size).unwrap()).unwrap();
        }
    }
}

#[test]
#[ignore]
fn game_ids_detected_where_known() {
    for img in images() {
        let mut d = open(&img);
        let (_, rep) = pack_disc(&mut d, &Options::default()).unwrap();
        match rep.boot_file.as_deref() {
            Some("SLUS_008.60") => assert_eq!(rep.game_id, GAME_THPS1),
            Some("SLUS_010.66") => assert_eq!(rep.game_id, GAME_THPS2),
            Some("SLUS_014.19") => assert_eq!(rep.game_id, 3),
            Some("SLUS_014.85") => assert_eq!(rep.game_id, 4),
            Some("SLUS_008.75") => assert_eq!(rep.game_id, 5),
            _ => {}
        }
    }
}

/// Decodes every THPS1 `.PSX` with the deep level decoder and reports spec-invariant violations.
#[test]
#[ignore]
fn thps1_levels_decode_and_match_spec_invariants() {
    use thps_extract::level;
    let mut total = 0usize;
    let mut violations: std::collections::BTreeMap<String, Vec<String>> = Default::default();
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options { strict: true, with_streams: false, ..Options::default() }) else { continue };
        if rep.game_id != GAME_THPS1 {
            continue;
        }
        let r = PackReader::open(&bytes).unwrap();
        for n in r.names() {
            let Some((e, data)) = r.get(&n).unwrap() else { continue };
            if &e.asset_type.to_le_bytes() != b"PSX4" {
                continue;
            }
            total += 1;
            let l = level::decode(data).unwrap_or_else(|err| panic!("{n}: {err}"));
            let v = level::check_invariants(data, &l);
            if !v.is_empty() {
                violations.insert(n, v);
            }
        }
    }
    assert!(total >= 80, "expected the 88 THPS1 PSX files, decoded {total}");
    println!("decoded {total} PSX files; {} with invariant violations", violations.len());
    for (n, v) in &violations {
        println!("  {n}: {} violations, e.g. {}", v.len(), v[0]);
    }
    assert!(violations.is_empty(), "spec invariants violated in {} files", violations.len());
}

/// Warehouse (`sk ware` files): every textured face must resolve across the level + library files.
#[test]
#[ignore]
fn thps1_warehouse_textures_resolve_across_files() {
    use thps_extract::level::{self, TexturePool};
    let mut checked = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options { strict: true, with_streams: false, ..Options::default() }) else { continue };
        if rep.game_id != GAME_THPS1 {
            continue;
        }
        let r = PackReader::open(&bytes).unwrap();
        let get = |n: &str| level::decode(r.get(n).unwrap().unwrap_or_else(|| panic!("missing {n}")).1).unwrap();
        let world = get("skware.psx");
        let lib = get("skware_l.psx");
        let objs = get("skware_o.psx");
        let mut pool = TexturePool::new();
        for l in [&world, &lib, &objs] {
            pool.add(l);
        }
        let (mut textured, mut missing) = (0usize, 0usize);
        for (name, l) in [("skware", &world), ("skware_o", &objs)] {
            for (mi, m) in l.models.iter().enumerate() {
                for (fi, f) in m.faces.iter().enumerate() {
                    if let Some(t) = &f.texture {
                        textured += 1;
                        match pool.resolve(l, t.texture_index) {
                            Some((tex, pal)) => {
                                let rgba = level::texture_rgba(tex, pal);
                                assert_eq!(rgba.len(), tex.width as usize * tex.height as usize * 4);
                                // UVs must stay inside the texture (or be tile-local when windowed).
                                if f.flags & level::Face::TILING_WINDOW == 0 {
                                    let nv = if f.is_triangle() { 3 } else { 4 };
                                    for c in &t.uv[..nv] {
                                        assert!((c[0] as u16) < tex.width.max(1) + 1 && (c[1] as u16) < tex.height.max(1) + 1,
                                            "{name} m{mi} f{fi}: uv {c:?} outside {}x{}", tex.width, tex.height);
                                    }
                                }
                            }
                            None => missing += 1,
                        }
                    }
                }
            }
        }
        println!("warehouse: {textured} textured faces, {missing} unresolved; pool has {} textures", pool.texture_count());
        assert!(textured > 100);
        assert_eq!(missing, 0, "all textured faces should resolve via the pool");
        checked = true;
    }
    assert!(checked, "THPS1 not found");
}

/// Packs the THPS1 disc found under `THPS_TEST_DISCS_DIR` (None when absent).
fn thps1_package() -> Option<Vec<u8>> {
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id == GAME_THPS1 {
            return Some(bytes);
        }
    }
    None
}

/// The HUD fonts and sprites of the spec's disc table decode with the verified glyph layout: the glyph
/// bitmaps tile the font's bitmap area exactly (ADR-043).
#[test]
#[ignore]
fn thps1_hud_fonts_and_bitmaps_decode() {
    use thps_extract::bmp;
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    for (name, n) in [("score.fnt", 11), ("time.fnt", 11), ("ingame1.fnt", 46)] {
        let (_, data) = r.get(name).unwrap().unwrap_or_else(|| panic!("{name} missing"));
        let info = fnt::parse(data).unwrap();
        let glyphs = fnt::decode(data).unwrap();
        assert_eq!(glyphs.len(), n, "{name}");
        // Row-by-row sizes, each glyph padded to 4 bytes, consume the bitmap area exactly.
        let used: usize = glyphs.iter().map(|g| (g.width as usize / 2 * g.height as usize + 3) & !3).sum();
        assert_eq!(info.bitmap_off + used, data.len(), "{name}: glyph bitmaps tile the file");
        assert!(glyphs.iter().all(|g| g.advance > 0 && g.rgba.chunks(4).any(|p| p[3] != 0)), "{name}");
    }
    for (name, w, h) in [("scorep.bmp", 32, 10), ("spec_bar.bmp", 130, 16)] {
        let (_, data) = r.get(name).unwrap().unwrap_or_else(|| panic!("{name} missing"));
        let b = bmp::decode(data).unwrap();
        assert_eq!((b.width, b.height), (w, h), "{name}");
        assert!(b.rgba.chunks(4).any(|p| p[3] == 0) && b.rgba.chunks(4).any(|p| p[3] != 0), "{name}: transparent key and ink");
    }
}

/// The effect table and the VAB banks agree: every effect of bank 0 that has tone bits resolves to real tones of
/// `skate2.vab`, every level-bank effect resolves in at least the larger level banks, looping effects end up
/// with looping samples, and the level table names the nine levels (ADR-044).
#[test]
#[ignore]
fn thps1_sfx_table_and_banks_agree() {
    use thps_extract::{exe, vab};
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let (_, x) = r.get("disc/slus_008.60").unwrap().expect("boot executable");
    let table = exe::sfx_table(x).unwrap();
    assert_eq!(table.len(), 175);
    let general = vab::Bank::parse(r.get("skate2.vab").unwrap().unwrap().1).unwrap();
    assert_eq!((general.programs.iter().flatten().count(), general.programs.iter().flatten().map(|p| p.len()).sum::<usize>(), general.vags.len()), (8, 41, 39));
    let levels = exe::level_sounds(x).unwrap();
    assert_eq!(levels.len(), 9);
    assert_eq!((levels[0].name.as_str(), levels[0].vab_name.as_str(), levels[0].trg_name.as_str()), ("Warehouse", "ware", "SkWare_T"));
    assert_eq!(levels[8].name, "Roswell");
    assert!(levels[3].is_competition && !levels[0].is_competition);
    let banks: Vec<vab::Bank> = levels
        .iter()
        .map(|l| vab::Bank::parse(r.get(&format!("{}.vab", l.vab_name.to_ascii_lowercase())).unwrap().unwrap().1).unwrap())
        .collect();
    let mut checked = 0;
    for (id, e) in table.iter().enumerate() {
        if e.tone_mask() == 0 {
            continue;
        }
        for bit in 0..16 {
            if e.tone_mask() & (1 << bit) == 0 {
                continue;
            }
            if !e.level_bank() {
                // Bank 0 is skate2.vab in gameplay and shell.vab in the menus: menu-only effects do not resolve here.
                let Some((t, Some(v))) = general.tone(e.program(), bit) else {
                    eprintln!("unresolved in skate2: sfx {id} program {} tone {bit}", e.program());
                    continue;
                };
                assert!(!v.pcm.is_empty(), "sfx {id}");
                // The gameplay loops of spec B1.3 (rolling, grinding, wheel spin, wallride) must carry the sample loop flag.
                if [0, 1, 7, 11, 12, 13, 15, 33].contains(&id) && t.vol > 0 {
                    assert!(e.looping() && v.looping, "sfx {id}: loop flag / looping sample");
                }
                checked += 1;
            } else {
                assert!(banks.iter().any(|b| b.tone(e.program(), bit).is_some()), "sfx {id}: no level bank has program {} tone {bit}", e.program());
            }
        }
    }
    assert!(checked >= 45, "only {checked} bank-0 voices resolved");
    // Every bank-0 effect the gameplay events of spec B1.2/B1.3 use resolves to a sample of skate2.vab.
    for id in [0usize, 1, 2, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 16, 18, 19, 20, 22, 34, 35, 36, 38, 39, 40, 42, 43, 159, 161, 162] {
        let e = table[id];
        for bit in (0..16).filter(|b| e.tone_mask() & (1 << b) != 0) {
            assert!(matches!(general.tone(e.program(), bit), Some((_, Some(_)))), "gameplay sfx {id} does not resolve");
        }
    }
}

/// The `0x2A` matrix animations of the Spider-Man henchmen decode to the spec's worked examples (ADR-050): clip 1 frame 0
/// bone 3, the interpolated frames 1 and 2, and the looping tail of clip 0 at frame 71; all 41 clips of both henchman files decode.
#[test]
#[ignore]
fn spiderman_henchman_matrix_animations_match_spec() {
    use thps_extract::{anim, level};
    let mut bytes = None;
    for img in images() {
        let mut d = open(&img);
        let Ok((b, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id == thps_extract::pipeline::GAME_SPIDERMAN {
            bytes = Some(b);
            break;
        }
    }
    let bytes = bytes.expect("Spider-Man not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    for name in ["henchman.psx", "henchngt.psx"] {
        let (_, data) = r.get(name).unwrap().unwrap_or_else(|| panic!("{name} missing"));
        let lvl = level::decode(data).unwrap();
        let mc = anim::matrix_character(data, &lvl).unwrap();
        assert_eq!((mc.parts, mc.clips.len()), (15, 41), "{name}");
        assert!(mc.clips.iter().all(|c| c.is_some()), "{name}: every clip decodes");
        if name == "henchman.psx" {
            let c1 = mc.clips[1].as_ref().unwrap();
            assert_eq!(c1.frames, 60);
            let bone3 = |f: usize| c1.data[(f * 15 + 3) * 12..(f * 15 + 3) * 12 + 12].to_vec();
            assert_eq!(bone3(0), [3163, -37, -2601, 4, 4095, -52, 2601, 37, 3163, 764, 1426, -110]);
            assert_eq!(bone3(1), [3159, -32, -2606, 2, 4095, -47, 2605, 34, 3159, 762, 1426, -111]);
            assert_eq!(bone3(2), [3155, -27, -2611, 0, 4095, -42, 2610, 31, 3155, 761, 1427, -112]);
            let c0 = mc.clips[0].as_ref().unwrap();
            assert_eq!(c0.frames, 74);
            assert_eq!(c0.data[(71 * 15 + 3) * 12..(71 * 15 + 3) * 12 + 12], [3550, 54, -2038, -103, 4093, -72, 2035, 112, 3550, 525, 1406, 330]);
        }
    }
}

/// Decodes all nine THPS1 `.TRG` files and checks the spec's section 9 invariants (any violation is
/// a disc-vs-spec discrepancy to be logged in `decisions.md`), then the Warehouse expectations of
/// spec section 8.
#[test]
#[ignore]
fn thps1_trg_decodes_and_matches_spec() {
    use std::collections::BTreeMap;
    use thps_extract::trgnode::{self, Node};
    let bytes = thps1_package().expect("THPS1 (SLUS_008.60) not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let mut files = 0;
    let mut problems: Vec<String> = Vec::new();
    for n in r.names() {
        if !n.ends_with("_t.trg") {
            continue;
        }
        files += 1;
        let (_, data) = r.get(&n).unwrap().unwrap();
        let f = trgnode::decode(data).unwrap_or_else(|e| panic!("{n}: {e}"));
        let info = trg::parse(data).unwrap();
        assert_eq!(info.node_offsets[0] as usize, 12 + 4 * f.nodes.len(), "{n}: first offset");
        assert!(info.node_offsets.iter().all(|o| o % 2 == 0), "{n}: odd node offset");
        assert_eq!(f.nodes.last(), Some(&Node::End), "{n}");
        assert_eq!(data.len() - *info.node_offsets.last().unwrap() as usize, 2, "{n}: end marker span");
        let mut hist = BTreeMap::<u16, usize>::new();
        for (i, node) in f.nodes.iter().enumerate() {
            *hist.entry(node.type_id()).or_default() += 1;
            if f.slack[i] >= 4 {
                problems.push(format!("{n}: node {i} (type {}) slack {}", node.type_id(), f.slack[i]));
            }
            match node {
                Node::Actor { script: Some(s), .. } | Node::ScriptPoint { script: s, .. } if !s.clean => {
                    problems.push(format!("{n}: node {i} script not clean (unknown op {:?})", s.unknown));
                }
                Node::Rail { surface, sentinel, .. } if !(0..=2).contains(surface) || *sentinel != 0xFFFF => {
                    problems.push(format!("{n}: rail node {i} surface {surface} sentinel {sentinel:#x}"));
                }
                Node::Pickup { sentinel, .. } | Node::TrickTarget { sentinel, .. } if *sentinel != 0xFFFF => {
                    problems.push(format!("{n}: node {i} sentinel {sentinel:#x}"));
                }
                Node::Camera { cam_type, cam_param, .. } if !(1..=2).contains(cam_type) || !(0..=6).contains(cam_param) => {
                    problems.push(format!("{n}: camera {i} type {cam_type} param {cam_param}"));
                }
                Node::Rail { def: false, links, .. } if links.len() > 1 => problems.push(format!("{n}: RailPoint {i} has {} links", links.len())),
                Node::Rail { def: true, links, .. } if links.len() != 2 => problems.push(format!("{n}: RailDef {i} has {} links", links.len())),
                _ => {}
            }
        }
        println!("{n}: {} nodes {hist:?}", f.nodes.len());
    }
    println!("problems ({}):", problems.len());
    for p in &problems {
        println!("  {p}");
    }
    assert_eq!(files, 9);
    // Known, logged in decisions.md (ADR-017): two degenerate RailDefs in skjam_t.trg with 0 links.
    let known = ["skjam_t.trg: RailDef 497 has 0 links", "skjam_t.trg: RailDef 501 has 0 links"];
    let unexpected: Vec<&String> = problems.iter().filter(|p| !known.contains(&p.as_str())).collect();
    assert!(unexpected.is_empty(), "unlogged disc-vs-spec discrepancies: {unexpected:?}");
    assert_eq!(problems.len(), known.len(), "a known discrepancy disappeared; update ADR-017");
}

#[test]
#[ignore]
fn thps1_warehouse_setup_matches_spec() {
    use thps_extract::level;
    use thps_extract::setup::{build_setup, EmitterKind};
    use thps_extract::trgnode::{self, Node};
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let (_, data) = r.get("skware_t.trg").unwrap().expect("skware_t.trg");
    assert_eq!(data.len(), 10_590);
    let f = trgnode::decode(data).unwrap();
    assert_eq!(f.nodes.len(), 313);
    let s = build_setup(&f, None);
    println!("{s:#?}");
    // Section 8.2
    let st = s.start.as_ref().expect("start");
    assert_eq!(st.name, "Re_Start_Skate");
    assert_eq!(st.node, 83);
    assert_eq!(st.pos, [5842, -1441, 2731]);
    assert_eq!((st.angles, st.facing_yaw), ([0, 2049, 0], 1));
    assert_eq!((s.env.fog_near, s.env.fog_range, s.env.fog_shift, s.env.fog_far()), (20000, 512, 3, 20512));
    assert_eq!((s.env.sort_bias_1, s.env.sort_bias_2, s.env.reverb), (512, 1000, 3));
    assert_eq!((s.env.fade_color, s.env.sky_color), (0x8000_0000, 0));
    assert_eq!(s.prop_file.as_deref(), Some("SkWare_O"));
    assert_eq!(s.game_level, Some(1));
    // Props spec 3.1 / 3.2: the seven glass panes are killed by their own trigger regions (SEND_KILL_LOUDLY),
    // and the gap table of the executable (props spec section 7) has 165 entries before its sentinel.
    let glass: std::collections::BTreeSet<u32> = s.trigger_kills.iter().filter(|k| k.target_node == u32::MAX).map(|k| k.target_hash).collect();
    for h in [0x4f87e3ffu32, 0xd68eb245, 0xbb7dc2a2, 0xcc7af234, 0xbc1006bb, 0x521e6797, 0x25195701] {
        assert!(glass.contains(&h), "glass pane {h:#x} has no kill trigger");
    }
    // The five box stacks (24 boxes) are killed through the pulse chain of their trigger regions.
    let boxes: std::collections::BTreeSet<u32> = s.trigger_kills.iter().filter(|k| k.target_node != u32::MAX).map(|k| k.target_node).collect();
    assert_eq!(boxes.len(), 24, "box stack kills: {boxes:?}");
    let (_, x) = r.get("disc/slus_008.60").unwrap().expect("boot executable");
    let gaps = thps_extract::exe::gap_table(x).unwrap();
    assert_eq!(gaps.len(), 165);
    assert!(gaps.iter().all(|g| g.id >= 0 && !g.name.is_empty()), "every gap has an id and a name");
    println!("gap polys in the Warehouse: {}", s.gap_polys.len());
    assert!(s.spool_in.iter().any(|n| n == "SkWare_L") && s.spool_in.iter().any(|n| n == "SkWare_O"));
    assert!(s.spool_env.iter().any(|n| n == "SkWare"));
    // Section 8.3
    assert_eq!(s.rails.len(), 15, "rails");
    let rd: Vec<u32> = s.rails.iter().filter(|r| r.trick_target.is_some()).map(|r| r.start_node).collect();
    assert_eq!(rd.len(), 5, "{rd:?}");
    assert_eq!(s.rails.iter().map(|r| r.points.len()).sum::<usize>(), 60 + 5, "rail vertices");
    assert_eq!(s.pickups.len(), 9, "pickups");
    assert_eq!(s.props.len(), 30, "6 sawhorses + 24 boxes");
    assert_eq!(s.props.iter().filter(|p| p.bouncy == 1).count(), 6);
    assert_eq!(s.props.iter().filter(|p| p.bouncy == 5).count(), 24);
    assert!(s.emitters.iter().any(|e| e.kind == EmitterKind::TvMonitor && e.node == 14 && e.pos == [6565, -1445, 2731]));
    assert!(s.emitters.iter().any(|e| e.kind == EmitterKind::Spark && e.node == 147 && e.pos == [6736, -2797, 1671]));
    let water: Vec<_> = s.emitters.iter().filter(|e| e.kind == EmitterKind::WaterLevel).collect();
    println!("water-level setters: {water:?}");
    // Every prop hash resolves in skware_o.psx; 25 models, all referenced.
    let (_, o) = r.get("skware_o.psx").unwrap().unwrap();
    let lvl = level::decode(o).unwrap();
    assert_eq!(lvl.model_checksums.len(), 25);
    let mut used = std::collections::BTreeSet::new();
    for p in &s.props {
        let m = lvl.model_checksums.iter().position(|&c| c == p.model_hash);
        assert!(m.is_some(), "node {} hash {:#010x} not in skware_o.psx", p.node, p.model_hash);
        used.insert(m.unwrap());
    }
    assert_eq!(used.len(), 25, "all 25 models referenced");
    // Orphans: 11 unpulsed cone/chair nodes are never instantiated.
    for n in [124, 126, 127, 129, 130, 132, 133, 136, 137, 138, 139] {
        assert!(!s.spawned[n], "orphan {n} was spawned");
    }
    // Trigger hashes resolve 1:1 to trigger-face models of skware.psx (43 non-zero).
    let (_, w) = r.get("skware.psx").unwrap().unwrap();
    let world = level::decode(w).unwrap();
    let hashes: std::collections::BTreeSet<u32> = f
        .nodes
        .iter()
        .filter_map(|n| match n {
            Node::Trigger { hash, .. } if *hash != 0 => Some(*hash),
            _ => None,
        })
        .collect();
    assert_eq!(hashes.len(), 43);
    for h in &hashes {
        assert!(world.model_checksums.contains(h), "trigger hash {h:#010x} not in skware.psx");
    }
}

/// Spec section 1.5: header mapping, table layouts, closed-form lookup tables and the skater stat
/// table, all read from the user's own `SLUS_008.60` and `hawk.psx`.
#[test]
#[ignore]
fn thps1_exe_tables_match_spec() {
    use thps_extract::exe;
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let (_, data) = r.get("disc/slus_008.60").unwrap().expect("boot executable");
    let info = exe::parse_header(data).unwrap();
    assert_eq!((info.entry, info.load_addr, info.size), (0x8009_1F9C, 0x8001_0000, 0x000C_D000));
    assert_eq!(data.len(), 841_728);
    let t = exe::extract_tables(data).unwrap();
    // The closed-form generators reproduce the retail tables exactly (so Tier 3 needs no disc).
    assert_eq!(t.sqrt_lut, exe::generate_sqrt_lut(), "sqrt_lut formula");
    assert_eq!(t.sincos_lut[..4096], exe::generate_sincos_lut()[..4096], "sincos_lut formula");
    assert_eq!(t.truck_turn, [5, 3, 1]);
    assert_eq!(t.skaters.len(), 11);
    // Trick table (spec 5.2): 66 tricks and the terminator; slot 0 is unused (anim 78), 1 is a shove-it
    // worth 250 with a 7-frame safe window, 32 is a special with flags 0xF00821 (key 0x821, no_spin|no_spin_score|flip-axes|one-shot bits).
    assert_eq!(t.tricks.len(), 67);
    assert_eq!(t.tricks[66].flags, -1);
    assert_eq!(t.tricks[0].anim_id, 78);
    assert_eq!((t.tricks[1].anim_id, t.tricks[1].base_score, t.tricks[1].safe_end_window), (53, 250, 7));
    assert!(t.tricks[1].name.contains("SHOVE IT"));
    assert_eq!(t.tricks[32].flags, 0x00F0_0821);
    assert!(t.tricks[32].name.contains("900"));
    assert_eq!(t.style_alt.len(), 6);
    assert_eq!(t.grind_scores[2..9], [100, 100, 125, 125, 100, 150, 150]);
    assert_eq!(t.grind_names[2], "FS BOARDSLIDE");
    // Skater 0 (Hawk): Ollie 3, Speed 7, Air 7, Balance 4; goofy; deck 7 needs 24 tapes.
    let hawk = &t.skaters[0];
    assert_eq!(hawk.base_stats, [3, 7, 7, 4, 0]);
    assert!(!hawk.regular_stance);
    assert_eq!((hawk.decks[0].req_tapes, hawk.decks[7].req_tapes, hawk.decks[7].stats), (0, 24, [7, 3, 3, 6, 0]));
    assert!(t.skaters[1].regular_stance);
    // Push animation frame counts for hawk.psx (spec: anim 0 = 12, 1 = 12, 3 = 31).
    let (_, h) = r.get("hawk.psx").unwrap().expect("hawk.psx");
    let a = exe::anim_frame_counts(h).unwrap();
    println!("anim frame counts: {a:?}");
    assert_eq!((a[0], a[1], a[3]), (12, 12, 31));
}

/// The Warehouse collision mesh builds (objects unrotated, on whole units) and matches the face
/// census measured on the disc.
#[test]
#[ignore]
fn thps1_warehouse_collision_mesh() {
    use thps_extract::{collision, level};
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let (_, d) = r.get("skware.psx").unwrap().unwrap();
    let l = level::decode(d).unwrap();
    let m = collision::build(&[&l]).unwrap();
    assert_eq!(m.faces.len(), 1642);
    assert_eq!(m.faces.iter().filter(|f| f.flags2 & 3 != 1).count(), 1290);
}

/// All ten attract-mode replays decode and reproduce the per-file summary, the hand-decoded first 20
/// records of `demoa.rec`, and the flip/sound examples of the spec (`.REC` sections 7 and 8).
#[test]
#[ignore]
fn thps1_rec_replays_match_spec() {
    use thps_extract::{exe, rec};
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    // name, level, skater, mode, flags, frames, checksum, stream bits, end byte, vb sum,
    // (sounds, splats, trick objects, flip frames), frame0 (pos, euler, state), last (pos, euler, state, anim, frame)
    #[allow(clippy::type_complexity)]
    let table: [(&str, i16, i16, i16, u8, u32, i16, usize, usize, u32, (usize, usize, usize, usize), ([i32; 3], [i32; 3], u8), ([i32; 3], [i32; 3], u8, u8, i32)); 10] = [
        ("demoa.rec", 0, 1, 3, 3, 886, 28151, 40958, 5696, 1972, (37, 0, 0, 38), ([7585, -1441, 3241], [0, 2049, 0], 1), ([9326, 169, 10001], [3998, 1352, 173], 0, 8, 24)),
        ("demob.rec", 1, 2, 1, 3, 1027, 2251, 44743, 6172, 2353, (26, 0, 1, 0), ([-6149, -2792, 6391], [0, 1023, 0], 1), ([2917, -176, -1054], [952, 2048, 3074], 2, 23, 22)),
        ("democ.rec", 3, 9, 1, 0, 882, -28803, 37251, 5236, 1819, (36, 1, 0, 0), ([-337, -47, -3833], [0, 2047, 0], 1), ([-4879, -48, -379], [15, 2143, 2], 0, 5, 20)),
        ("demod.rec", 2, 6, 1, 0, 793, 30095, 34079, 4836, 2052, (30, 1, 0, 0), ([-49780, -2854, 22104], [0, 3044, 0], 1), ([-14740, 727, 15161], [135, 26, 5], 0, 54, 64)),
        ("demoe.rec", 4, 8, 3, 3, 532, 5545, 20429, 3132, 1459, (31, 3, 0, 0), ([8474, -81, 340], [0, 1023, 0], 1), ([-4228, 132, -6729], [4095, 552, 1], 0, 54, 70)),
        ("demof.rec", 3, 0, 3, 3, 850, 29896, 39411, 5504, 1844, (25, 0, 0, 0), ([-2377, -47, -3024], [0, 3072, 0], 1), ([-3, -49, 2843], [0, 2788, 0], 0, 5, 4)),
        ("demog.rec", 1, 5, 1, 0, 819, 28649, 32569, 4648, 2086, (36, 0, 2, 0), ([-6149, -2792, 6391], [0, 1023, 0], 1), ([-13908, -28, -3647], [0, 1026, 0], 0, 5, 27)),
        ("demoh.rec", 0, 3, 3, 3, 858, 25608, 40161, 5600, 1791, (30, 0, 0, 0), ([6440, -30, 12187], [0, 568, 0], 1), ([6983, -30, 13294], [66, 42, 4], 0, 5, 12)),
        ("demoi.rec", 6, 1, 3, 3, 761, 524, 35085, 4964, 1864, (22, 0, 0, 38), ([3306, -643, -3185], [0, 1536, 0], 1), ([-718, -370, 414], [0, 3122, 0], 0, 49, 8)),
        ("demoj.rec", 7, 4, 1, 0, 706, -8971, 28596, 4152, 1803, (18, 1, 0, 0), ([-17011, -411, 20398], [0, 0, 0], 1), ([390, 290, -6738], [0, 199, 0], 0, 5, 35)),
    ];
    for t in &table {
        let (_, data) = r.get(t.0).unwrap().unwrap_or_else(|| panic!("missing {}", t.0));
        assert!(data[..0x200].iter().all(|&b| b == 0), "{}: card header region not zero", t.0);
        assert!(data[0x239..0x240].iter().all(|&b| b == 0), "{}: header pad", t.0);
        let rep = rec::decode(data).unwrap_or_else(|e| panic!("{}: {e}", t.0));
        let h = &rep.header;
        assert!(rep.checksum_ok, "{}: checksum", t.0);
        assert_eq!((h.level_id, h.skater_id, h.game_mode, h.replay_flags, h.frame_count, h.checksum), (t.1, t.2, t.3, t.4, t.5, t.6), "{} header", t.0);
        let bits: usize = rep.frames.iter().map(|f| f.bits as usize).sum();
        assert_eq!((bits, rep.end_byte), (t.7, t.8), "{} stream size", t.0);
        assert!(data[rep.end_byte..].iter().all(|&b| b == 0), "{}: padding not zero", t.0);
        assert_eq!(rep.frames.iter().map(|f| f.vb_delta as u32).sum::<u32>(), t.9, "{} vblank sum", t.0);
        let cnt = (
            rep.frames.iter().filter(|f| f.sound.is_some()).count(),
            rep.frames.iter().filter(|f| f.splat_part.is_some()).count(),
            rep.frames.iter().filter(|f| f.trick_ob.is_some()).count(),
            rep.frames.iter().filter(|f| f.flip_active).count(),
        );
        assert_eq!(cnt, t.10, "{} event counts", t.0);
        let f0 = &rep.frames[0];
        assert_eq!((f0.pos, f0.euler, f0.state), t.11, "{} frame 0", t.0);
        let fl = rep.frames.last().unwrap();
        assert_eq!((fl.pos, fl.euler, fl.state, fl.anim, fl.anim_frame), t.12, "{} last frame", t.0);
        // Invariants of spec 8.1.
        for (i, f) in rep.frames.iter().enumerate() {
            assert!(f.euler.iter().all(|&e| (0..4096).contains(&e)) && f.state <= 8 && f.anim <= 77 && (2..=5).contains(&f.vb_delta), "{} frame {i}", t.0);
            if i > 0 {
                let p = &rep.frames[i - 1].pos;
                assert!((0..3).all(|k| (f.pos[k] - p[k]).abs() <= 256), "{} frame {i} moved too far", t.0);
            }
        }
        for hl in h.highlights.iter().filter(|x| x.score > 0) {
            assert!(0 <= hl.from_frame && hl.from_frame <= hl.to_frame && (hl.to_frame as u32) < h.frame_count, "{} highlight", t.0);
        }
    }
    // Header of demoa: highlights and vblank histogram (697 x 2, 180 x 3, 7 x 4, 2 x 5).
    let (_, a) = r.get("demoa.rec").unwrap().unwrap();
    let rep = rec::decode(a).unwrap();
    let hl: Vec<_> = rep.header.highlights.iter().map(|h| (h.from_frame, h.to_frame, h.score)).collect();
    assert_eq!(hl, vec![(64, 279, 30424), (582, 653, 2159), (743, 866, 7965), (0, 0, 0), (0, 0, 0)]);
    let hist = |v: u8| rep.frames.iter().filter(|f| f.vb_delta == v).count();
    assert_eq!((hist(2), hist(3), hist(4), hist(5)), (697, 180, 7, 2));
    // The hand-decoded first 20 records (pos, euler, state, anim, frame, stance, vb) and their bit lengths.
    #[allow(clippy::type_complexity)]
    let first: [([i32; 3], [i32; 3], u8, u8, i32, bool, u8, u32); 20] = [
        ([7585, -1441, 3241], [0, 2049, 0], 1, 0, 0, true, 4, 111),
        ([7585, -1441, 3241], [0, 2049, 0], 1, 0, 1, true, 5, 72),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 2, true, 5, 39),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 4, true, 4, 28),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 5, true, 3, 28),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 7, true, 3, 28),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 8, true, 3, 28),
        ([7585, -1442, 3241], [0, 2049, 0], 0, 8, 10, true, 3, 28),
        ([7585, -1442, 3245], [0, 2049, 0], 0, 8, 11, true, 3, 32),
        ([7585, -1442, 3259], [0, 2049, 0], 0, 8, 13, true, 3, 36),
        ([7585, -1442, 3281], [0, 2040, 0], 0, 10, 1, true, 3, 60),
        ([7584, -1441, 3316], [0, 2031, 0], 0, 10, 1, true, 3, 47),
        ([7582, -1441, 3362], [0, 2024, 0], 0, 10, 0, true, 3, 49),
        ([7581, -1441, 3414], [0, 2019, 0], 0, 10, 0, true, 3, 39),
        ([7579, -1441, 3460], [0, 2017, 0], 0, 10, 0, true, 3, 32),
        ([7576, -1441, 3506], [0, 2014, 0], 0, 10, 0, true, 3, 35),
        ([7573, -1441, 3552], [0, 2011, 0], 0, 10, 0, true, 3, 35),
        ([7570, -1441, 3597], [0, 2009, 0], 0, 10, 0, true, 3, 28),
        ([7567, -1441, 3642], [0, 2007, 0], 0, 10, 0, true, 3, 28),
        ([7564, -1441, 3688], [0, 2007, 0], 0, 8, 20, true, 4, 41),
    ];
    for (i, e) in first.iter().enumerate() {
        let f = &rep.frames[i];
        assert_eq!((f.pos, f.euler, f.state, f.anim, f.anim_frame, f.regular_stance, f.vb_delta, f.bits), *e, "demoa frame {i}");
    }
    // First sound, and the flip example that exercises the `flip_bits[0] == 0` quirk.
    let f30 = &rep.frames[30];
    assert_eq!((f30.sound, f30.pos, f30.state, f30.anim, f30.anim_frame), (Some((true, 6)), [7529, -1492, 4220], 1, 13, 1));
    let flips: Vec<(bool, i32)> = rep.frames[82..86].iter().map(|f| (f.flip_active, f.flip_angle)).collect();
    assert_eq!(flips, vec![(true, 0), (true, 116), (true, 116), (true, 348)]);
    // The width tables the decoder hard-codes equal the executable's arrays.
    let (_, e) = r.get("disc/slus_008.60").unwrap().unwrap();
    let t = exe::rec_bit_tables(e).unwrap();
    assert_eq!(t[0], rec::POS_BITS);
    assert_eq!(t[1], rec::EULER_BITS);
    assert_eq!(t[2], rec::FLIP_BITS);
    // Regression hashes (FNV-1a 64) of every decoded stream, to lock the decoder across refactors.
    let mut all = Vec::new();
    for t in &table {
        let (_, d) = r.get(t.0).unwrap().unwrap();
        let rep = rec::decode(d).unwrap();
        let mut h = 0xcbf2_9ce4_8422_2325u64;
        let mut eat = |v: i32| {
            for b in v.to_le_bytes() {
                h ^= b as u64;
                h = h.wrapping_mul(0x0000_0100_0000_01b3);
            }
        };
        for (i, f) in rep.frames.iter().enumerate() {
            eat(i as i32);
            f.pos.iter().chain(&f.euler).for_each(|&v| eat(v));
            for v in [f.state as i32, f.anim as i32, f.anim_frame, f.regular_stance as i32, f.flip_angle, f.vb_delta as i32] {
                eat(v);
            }
        }
        all.push((t.0, h));
    }
    println!("decoder hashes: {all:x?}");
    let golden: [(&str, u64); 10] = [
        ("demoa.rec", 0x7bfa13f147a7e6dc),
        ("demob.rec", 0xabd66196a6af3b5d),
        ("democ.rec", 0x44948bedfafd8081),
        ("demod.rec", 0x0adb4e815362ab2b),
        ("demoe.rec", 0x3f46b73da2747e44),
        ("demof.rec", 0xc1b29098a5d796bc),
        ("demog.rec", 0x7cdc8c1be461254c),
        ("demoh.rec", 0x5052dcc19a811617),
        ("demoi.rec", 0xbe9415d50d6a6daf),
        ("demoj.rec", 0xf60d2f4d66337b1d),
    ];
    assert_eq!(all, golden);
}

/// Camera tables (spec camera section 9.3) and the Warehouse camera points (section 8.1).
#[test]
#[ignore]
fn thps1_camera_tables_and_points_match_spec() {
    use thps_extract::setup::build_setup;
    use thps_extract::{exe, trgnode};
    let bytes = thps1_package().expect("THPS1 not found under THPS_TEST_DISCS_DIR");
    let r = PackReader::open(&bytes).unwrap();
    let (_, e) = r.get("disc/slus_008.60").unwrap().unwrap();
    let (sq, rs, cd) = exe::camera_math_tables(e).unwrap();
    assert_eq!(sq, exe::generate_gte_sqrt_lut(), "gte_sqrt_table closed form");
    assert_eq!(rs, exe::generate_gte_rsqrt_lut(), "gte_rsqrt_table closed form");
    assert_eq!(cd, exe::CORDIC_ATAN);
    let t = exe::extract_tables(e).unwrap();
    // Constructor preset slot 2 = {y_offset -140, pitch 118, dist 386}.
    let p = t.cam_presets[2];
    assert_eq!((p.y_offset, p.pitch, p.dist), (-140, 118, 386));
    assert_eq!(t.cam_point_flags.len(), 70);
    assert_eq!(t.cam_point_flags[0], 0x532);
    assert_eq!(t.cam_point_flags[0] & 0x100, 0x100);
    assert_eq!(t.cam_point_flags[0] & 0xFF, 50);
    // Warehouse: 9 camera points in node order.
    let (_, d) = r.get("skware_t.trg").unwrap().unwrap();
    let f = trgnode::decode(d).unwrap();
    let s = build_setup(&f, None);
    let got: Vec<(u32, [i32; 3], i16, i16)> = s.camera_points.iter().map(|c| (c.node, c.pos, c.cam_type, c.cam_param)).collect();
    let want = vec![
        (85, [7585, -1649, 3751], 2, 2),
        (86, [5885, -1649, 3751], 2, 2),
        (87, [6734, 43, 9408], 1, 1),
        (88, [4184, -238, 8235], 1, 1),
        (89, [5204, -238, 11601], 1, 1),
        (90, [5714, -1039, 5959], 1, 1),
        (91, [8264, -238, 7307], 1, 1),
        (92, [9284, -442, 9238], 2, 2),
        (311, [8264, -238, 13131], 2, 2),
    ];
    assert_eq!(got, want);
}

/// THPS2 (USA): the hash-keyed `CD.HED` decodes, every entry lies in the WAD, the hash function
/// reproduces real names, and the pack recovers most names and decodes the level geometry (ADR-022).
#[test]
#[ignore]
fn thps2_hashed_archive_and_levels() {
    use thps_extract::level;
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let files = d.list_files().unwrap();
        let cnf = files.iter().find(|f| f.path.eq_ignore_ascii_case("SYSTEM.CNF")).map(|f| d.read_file(f).unwrap());
        if !cnf.is_some_and(|c| String::from_utf8_lossy(&c).contains("SLUS_010.66")) {
            continue;
        }
        seen = true;
        let hed_f = files.iter().find(|f| f.path.eq_ignore_ascii_case("CD.HED")).unwrap().clone();
        let wad_f = files.iter().find(|f| f.path.eq_ignore_ascii_case("CD.WAD")).unwrap().clone();
        let hed = cdwad::parse_hashed_hed(&d.read_file(&hed_f).unwrap()).unwrap();
        cdwad::validate_hashed(&hed, wad_f.size as u64).unwrap();
        assert_eq!(hed.len(), 1531);
        let uniq: std::collections::HashSet<u32> = hed.iter().map(|e| e.hash).collect();
        assert_eq!(uniq.len(), 1531, "hashes are unique");
        assert!(hed.iter().all(|e| e.offset.is_multiple_of(2048)));
        // Known names from the executable's tables resolve to entries.
        for n in ["sk2def.psx", "SkB1_T.trg", "DemoA.rec", "player.pre"] {
            assert!(uniq.contains(&cdwad::hash_name(n)), "{n}");
        }
        let (bytes, rep) = pack_disc(&mut d, &Options::default()).unwrap();
        assert_eq!(rep.game_id, GAME_THPS2);
        let r = PackReader::open(&bytes).unwrap();
        let unnamed = r.names().iter().filter(|n| n.starts_with("hashed/")).count();
        assert!(unnamed < 600, "at least ~60% of names recovered, got {unnamed} unnamed");
        for lvl in ["skmall.psx", "skdown.psx", "skjam.psx", "hawk2.psx"] {
            let (_, data) = r.get(lvl).unwrap().unwrap_or_else(|| panic!("{lvl} missing"));
            let l = level::decode(data).unwrap_or_else(|e| panic!("{lvl}: {e}"));
            assert!(!l.objects.is_empty() && !l.models.is_empty(), "{lvl}");
        }
        for t in ["skmall_t.trg", "skdown_t.trg", "skjam_t.trg"] {
            assert!(r.get(t).unwrap().is_some(), "{t}");
        }
    }
    assert!(seen, "no THPS2 (SLUS_010.66) disc under the test dir");
}

/// THPS2 levels reuse the THPS1 deep decoder, and their textures live in companion `_l`/`_o` files
/// exactly as in THPS1: every textured face of the main levels resolves to a texture and palette
/// (ADR-022). Also reports, per decodable `.psx`, how many decode and how many faces stay unresolved.
#[test]
#[ignore]
fn thps2_levels_decode_and_textures_resolve() {
    use thps_extract::{level, scene};
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id != GAME_THPS2 {
            continue;
        }
        seen = true;
        let r = PackReader::open(&bytes).unwrap();
        let mut geo: Vec<(String, level::Level)> = Vec::new();
        let mut lib: Vec<level::Level> = Vec::new();
        let (mut ok, mut bad) = (0usize, 0usize);
        for n in r.names() {
            if !n.to_ascii_lowercase().ends_with(".psx") || n.starts_with("hashed/") {
                continue;
            }
            let Ok(Some((_, data))) = r.get(&n) else { continue };
            match level::decode(data) {
                Ok(l) => {
                    ok += 1;
                    if !l.textures.is_empty() {
                        lib.push(l.clone());
                    }
                    if !l.objects.is_empty() {
                        geo.push((n.clone(), l));
                    }
                }
                Err(e) => {
                    bad += 1;
                    println!("undecodable {n}: {e}");
                }
            }
        }
        println!("named .psx: {ok} decode, {bad} fail; {} geometry, {} texture libraries", geo.len(), lib.len());
        assert!(ok >= 100 && bad <= 5, "ok {ok} bad {bad}");
        let lib_refs: Vec<&level::Level> = lib.iter().collect();
        for name in ["skmall.psx", "skdown.psx", "skjam.psx", "hawk2.psx"] {
            let (_, l) = geo.iter().find(|(n, _)| n.eq_ignore_ascii_case(name)).unwrap_or_else(|| panic!("{name}"));
            let s = scene::build_scene(&[l], &lib_refs);
            println!("{name}: {} vertices, {} textures, {} unresolved faces", s.vertices.len(), s.textures.len(), s.unresolved_faces);
            assert!(s.vertices.len() > 1000, "{name}");
            assert_eq!(s.unresolved_faces, 0, "{name}");
        }
    }
    assert!(seen, "no THPS2 disc");
}

/// Every THPS2 `.trg` decodes with the node decoder (two layouts for rails, trick targets and
/// pickups, two THPS2-only commands; ADR-023), and the start-up resolution finds a start, rails,
/// props and pickups in the main levels.
#[test]
#[ignore]
fn thps2_trg_decodes_and_resolves() {
    use thps_extract::{setup, trgnode};
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id != GAME_THPS2 {
            continue;
        }
        seen = true;
        let r = PackReader::open(&bytes).unwrap();
        let (mut files, mut starts) = (0, 0);
        for n in r.names() {
            if !n.to_ascii_lowercase().ends_with(".trg") {
                continue;
            }
            files += 1;
            let (_, data) = r.get(&n).unwrap().unwrap();
            let f = trgnode::decode(data).unwrap_or_else(|e| panic!("{n}: {e}"));
            assert_eq!(f.nodes.last(), Some(&trgnode::Node::End), "{n}");
            let s = setup::build_setup(&f, None);
            println!(
                "{n}: {} nodes, start {}, rails {}, props {} (+{} hidden), pickups {}, spool {:?}, prop file {:?}",
                f.nodes.len(),
                s.start.is_some(),
                s.rails.len(),
                s.props.len(),
                s.hidden_props,
                s.pickups.len(),
                s.spool_in,
                s.prop_file
            );
            starts += s.start.is_some() as usize;
        }
        assert_eq!(files, 25);
        assert!(starts >= 10, "only {starts} levels resolve a start");
        // Compact-layout levels get static rails; the Mall keeps its pulsed `RailDef` chains.
        for (name, min_rails) in [("skven_t.trg", 80), ("skbul_t.trg", 80), ("skmall_t.trg", 60), ("skware_t.trg", 15)] {
            let (_, data) = r.get(name).unwrap().unwrap();
            let s = setup::build_setup(&trgnode::decode(data).unwrap(), None);
            assert!(s.rails.len() >= min_rails, "{name}: {} rails", s.rails.len());
        }
    }
    assert!(seen, "no THPS2 disc");
}

/// The Hangar vertical slice on the THPS2 disc (ADR-052): the level file set is in the archive, the
/// geometry and libraries build a fully textured scene, and the `.trg` resolves a start with rails,
/// props and pickups.
#[test]
#[ignore]
fn thps2_hangar_slice() {
    use thps_extract::{level, scene, setup, trgnode};
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id != GAME_THPS2 {
            continue;
        }
        seen = true;
        let r = PackReader::open(&bytes).unwrap();
        let names = r.names();
        for want in ["skhan.psx", "skhan_l.psx", "skhan_o.psx", "skhan_l2.psx", "skhan_o2.psx", "skhan_2.psx", "skhan_t.trg", "hangar.vab"] {
            assert!(names.iter().any(|n| n.eq_ignore_ascii_case(want)), "missing {want}");
        }
        let get = |n: &str| r.get(n).unwrap().unwrap().1.to_vec();
        let geo = level::decode(&get("skhan.psx")).unwrap();
        let libs: Vec<_> = ["skhan_l.psx", "skhan_o.psx", "skhan_l2.psx", "skhan_o2.psx"]
            .iter()
            .map(|n| level::decode(&get(n)).unwrap())
            .collect();
        let lib_refs: Vec<_> = libs.iter().collect();
        let sc = scene::build_scene(&[&geo], &lib_refs);
        println!("skhan: {} vertices, {} textures, {} unresolved", sc.vertices.len(), sc.textures.len(), sc.unresolved_faces);
        assert!(sc.vertices.len() > 10000);
        assert_eq!(sc.unresolved_faces, 0);
        let f = trgnode::decode(&get("skhan_t.trg")).unwrap();
        assert_eq!(f.nodes.len(), 713);
        let st = setup::build_setup(&f, None);
        assert!(st.start.is_some());
        // 38 props and 13 pickups from the start-up pulse; the trigger regions' pulse chains also reach 24 more props (25 region/prop pairs) and
        // 6 more pickups (ADR-079), kept as pending props and trigger spawns.
        assert_eq!((st.rails.len(), st.props.iter().filter(|p| !p.pending).count(), st.pickups.len()), (53, 38, 13));
        assert_eq!((st.props.iter().filter(|p| p.pending).count(), st.trigger_props.len(), st.trigger_spawns.len()), (24, 25, 6));  // one prop is created by two regions
    }
    assert!(seen, "no THPS2 disc");
}

/// What the trigger regions of every THPS 2 level create (ADR-079): the pickups and props that only a region's pulse chain
/// reaches. Bull Ring 4 pickups, Hangar 6 pickups and 25 props, Jam 3 pickups, San Francisco 5 props, Roswell 1 prop; no
/// other level has any.
#[test]
#[ignore]
fn thps2_trigger_created_objects() {
    use thps_extract::{setup, trgnode};
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id != GAME_THPS2 {
            continue;
        }
        seen = true;
        let r = PackReader::open(&bytes).unwrap();
        let mut got = std::collections::BTreeMap::new();
        for name in r.names().into_iter().filter(|n| n.ends_with("_t.trg") && !n.starts_with("hashed/")) {
            let f = trgnode::decode(r.get(&name).unwrap().unwrap().1).unwrap();
            let st = setup::build_setup(&f, None);
            if !st.trigger_spawns.is_empty() || !st.trigger_props.is_empty() {
                got.insert(name, (st.trigger_spawns.len(), st.trigger_props.len()));
            }
        }
        let want: std::collections::BTreeMap<String, (usize, usize)> = [("skbul_t.trg", (4, 0)), ("skhan_t.trg", (6, 25)), ("skjam_t.trg", (3, 0)), ("sksf_t.trg", (0, 5)), ("skros_t.trg", (0, 1))]
            .iter()
            .map(|(k, v)| (k.to_string(), *v))
            .collect();
        assert_eq!(got, want);
    }
    assert!(seen, "no THPS2 disc");
}

/// THPS3 and THPS4 share THPS2's hash-keyed archive and name hash, and their levels decode with the
/// same decoders (ADR-025): every named `.psx`/`.trg` decodes, textures resolve, collision builds.
#[test]
#[ignore]
fn thps3_thps4_levels_decode() {
    use thps_extract::{level, scene, setup, trgnode};
    let mut games = 0;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        // (game id, a main level: geometry, libraries, trg)
        let (geo, libs, trg): (&str, [&str; 2], &str) = match rep.game_id {
            3 => ("aaair.psx", ["aaair_l.psx", "aaair_o.psx"], "aaair_t.trg"),
            4 => ("a1col_g.psx", ["a1col_l.psx", "a1col_o.psx"], "a1col_t.trg"),
            _ => continue,
        };
        games += 1;
        let r = PackReader::open(&bytes).unwrap();
        let (mut psx_ok, mut trg_ok) = (0, 0);
        for n in r.names() {
            if n.starts_with("hashed/") {
                continue;
            }
            let low = n.to_ascii_lowercase();
            let Ok(Some((e, data))) = r.get(&n) else { continue };
            if low.ends_with(".psx") && &e.asset_type.to_le_bytes() == b"PSX4" {
                level::decode(data).unwrap_or_else(|e| panic!("{n}: {e}"));
                psx_ok += 1;
            } else if low.ends_with("_t.trg") {
                let f = trgnode::decode(data).unwrap_or_else(|e| panic!("{n}: {e}"));
                assert!(setup::build_setup(&f, None).start.is_some(), "{n}: no start");
                trg_ok += 1;
            }
        }
        println!("game {}: {psx_ok} psx, {trg_ok} trg decode", rep.game_id);
        assert!(psx_ok >= 100 && trg_ok >= 9, "game {}: {psx_ok} psx, {trg_ok} trg", rep.game_id);
        let get = |n: &str| level::decode(r.get(n).unwrap().unwrap_or_else(|| panic!("missing {n}")).1).unwrap();
        let (g, l0, l1) = (get(geo), get(libs[0]), get(libs[1]));
        let sc = scene::build_scene(&[&g], &[&l0, &l1]);
        println!("{geo}: {} vertices, {} textures, {} unresolved", sc.vertices.len(), sc.textures.len(), sc.unresolved_faces);
        assert!(sc.vertices.len() > 5000);
        assert_eq!(sc.unresolved_faces, 0, "{geo}");
        assert!(thps_extract::collision::build(&[&g]).unwrap().faces.len() > 4000);
        assert!(r.get(trg).unwrap().is_some());
    }
    assert_eq!(games, 2, "need both a THPS3 and a THPS4 disc");
}

/// Spider-Man (USA) is the THPS1 engine: name-keyed `CD.HED`, the same `.PSX` levels. Its `.TRG`
/// files are a newer version (stored as BLOB for now). Every level decodes, textures resolve and
/// the collision mesh builds (ADR-026).
#[test]
#[ignore]
fn spiderman_levels_decode() {
    use thps_extract::{collision, level, scene};
    let mut seen = false;
    for img in images() {
        let mut d = open(&img);
        let Ok((bytes, rep)) = pack_disc(&mut d, &Options::default()) else { continue };
        if rep.game_id != thps_extract::pipeline::GAME_SPIDERMAN {
            continue;
        }
        seen = true;
        let r = PackReader::open(&bytes).unwrap();
        let (mut psx, mut geo) = (0, 0);
        for n in r.names() {
            if n.contains('/') || !n.to_ascii_lowercase().ends_with(".psx") {
                continue;
            }
            let (e, data) = r.get(&n).unwrap().unwrap();
            if &e.asset_type.to_le_bytes() != b"PSX4" {
                continue;
            }
            let l = level::decode(data).unwrap_or_else(|e| panic!("{n}: {e}"));
            psx += 1;
            if n.to_ascii_lowercase().ends_with("_g.psx") && !l.objects.is_empty() {
                collision::build(&[&l]).unwrap_or_else(|e| panic!("{n}: collision {e}"));
                geo += 1;
            }
        }
        println!("spiderman: {psx} psx decode, {geo} geometry files build collision");
        assert!(psx >= 250 && geo >= 60, "{psx} {geo}");
        let get = |n: &str| level::decode(r.get(n).unwrap().unwrap().1).unwrap();
        let (g, l, o) = (get("l1a1_g.psx"), get("l1a1_l.psx"), get("l1a1_o.psx"));
        let sc = scene::build_scene(&[&g], &[&l, &o]);
        assert!(sc.vertices.len() > 10_000);
        assert_eq!(sc.unresolved_faces, 0);
    }
    assert!(seen, "no Spider-Man disc");
}

/// ADR-092: THPS 2-4's `COMPILED.XA` (eight interleaved stereo channels) is split into songs by `--music`: 24 / 20 / 16 of them, each a
/// single-channel raw-sector asset that decodes to stereo 37.8 kHz, with an index; the cooked 2048-byte blob is not kept. Without `--music`
/// the file stays as the plain blob it always was.
#[test]
#[ignore]
fn thps2_to_4_compiled_xa_is_split_into_songs() {
    let mut seen = 0;
    for img in images() {
        let mut d = open(&img);
        let opts = Options { audio_streams: true, ..Options::default() };
        let (bytes, rep) = pack_disc(&mut d, &opts).unwrap();
        let want = match rep.game_id {
            2 => 24,
            3 => 20,
            4 => 16,
            _ => continue,
        };
        seen += 1;
        let r = PackReader::open(&bytes).unwrap();
        let songs: Vec<String> = r.names().into_iter().filter(|n| n.starts_with("music/") && n.ends_with(".xa")).collect();
        assert_eq!(songs.len(), want, "game {}", rep.game_id);
        assert!(r.get("disc/compiled.xa").unwrap().is_none(), "the cooked blob is replaced");
        let (_, idx) = r.get("music/songs.txt").unwrap().unwrap();
        assert_eq!(String::from_utf8_lossy(idx).lines().count(), want);
        for n in &songs {
            let (e, data) = r.get(n).unwrap().unwrap();
            assert_eq!(&e.asset_type.to_le_bytes(), b"STRX");
            let dec = thps_extract::xa::decode_audio(data, None).unwrap();
            assert!(dec.stereo && dec.rate == 37800 && dec.frames() as f64 / 37800.0 > 80.0, "{n}");
        }
        // without --music: untouched
        let (plain, _) = pack_disc(&mut open(&img), &Options::default()).unwrap();
        let rp = PackReader::open(&plain).unwrap();
        assert!(rp.get("disc/compiled.xa").unwrap().is_some() && rp.get("music/01.xa").unwrap().is_none());
    }
    assert!(seen >= 1, "no THPS 2-4 disc under THPS_TEST_DISCS_DIR");
}
