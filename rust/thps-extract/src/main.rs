//! CLI: `thps-extract pack|list|info`.

use std::path::Path;
use std::process::ExitCode;
use thps_extract::pipeline::{pack_disc, Options};
use thpkg_core::pack::PackReader;

fn usage() -> ExitCode {
    eprintln!(
        "usage:\n  thps-extract pack <disc.bin|.img|.cue> -o <out.thpkg> [--strict] [--music] [--with-streams]\n  \
         thps-extract info <disc.bin|.img|.cue>\n  thps-extract cat <disc> <path on disc> <out file>\n  thps-extract get <file.thpkg> <asset> <out file>\n  thps-extract list <file.thpkg>\n  thps-extract level <file.thpkg> <path.psx>\n  thps-extract tricks2 <thps2.thpkg> [skater]\n  thps-extract make-fixture <out.thpkg>   (synthetic test package, no game data)"
    );
    ExitCode::from(2)
}

use thps_extract::library::open_disc;

fn run(args: &[String]) -> Result<(), String> {
    match args.first().map(String::as_str) {
        Some("pack") => {
            let input = args.get(1).ok_or("missing disc path")?;
            let mut out = None;
            let mut opts = Options::default();
            let mut i = 2;
            while i < args.len() {
                match args[i].as_str() {
                    "-o" => {
                        out = args.get(i + 1).cloned();
                        i += 1;
                    }
                    "--strict" => opts.strict = true,
                    "--with-streams" => opts.with_streams = true,
                    "--music" => opts.audio_streams = true,
                    "--names" => {
                        opts.names_file = args.get(i + 1).map(std::path::PathBuf::from);
                        i += 1;
                    }
                    other => return Err(format!("unknown option {other}")),
                }
                i += 1;
            }
            let out = out.ok_or("missing -o <out.thpkg>")?;
            let mut disc = open_disc(Path::new(input))?;
            let (bytes, rep) = pack_disc(&mut disc, &opts).map_err(|e| e.to_string())?;
            PackReader::open(&bytes).map_err(|c| format!("self-check failed: code {c}"))?;
            std::fs::write(&out, &bytes).map_err(|e| format!("{out}: {e}"))?;
            for w in &rep.warnings {
                eprintln!("warning: {w}");
            }
            println!(
                "wrote {out}: {} assets, {} bytes, game_id {} (boot {})",
                rep.assets,
                bytes.len(),
                rep.game_id,
                rep.boot_file.as_deref().unwrap_or("?")
            );
            Ok(())
        }
        Some("info") => {
            let mut disc = open_disc(Path::new(args.get(1).ok_or("missing disc path")?))?;
            for f in disc.list_files().map_err(|e| e.to_string())? {
                println!("{:>10}  lba {:>7}  {}", f.size, f.lba, f.path);
            }
            Ok(())
        }
        Some("cat") => {
            let mut disc = open_disc(Path::new(args.get(1).ok_or("missing disc path")?))?;
            let name = args.get(2).ok_or("missing file path on disc")?;
            let out = args.get(3).ok_or("missing output path")?;
            let f = disc
                .list_files()
                .map_err(|e| e.to_string())?
                .into_iter()
                .find(|f| f.path.eq_ignore_ascii_case(name))
                .ok_or_else(|| format!("{name}: not on disc"))?;
            let data = disc.read_file(&f).map_err(|e| e.to_string())?;
            std::fs::write(out, data).map_err(|e| format!("{out}: {e}"))
        }
        Some("list") => {
            let path = args.get(1).ok_or("missing package path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            println!("game_id {} entries {}", r.header.game_id, r.len());
            for n in r.names() {
                if let Ok(Some((e, p))) = r.get(&n) {
                    println!("{}  {:>10}  {}", String::from_utf8_lossy(&e.asset_type.to_le_bytes()), p.len(), n);
                }
            }
            Ok(())
        }
        Some("level") => {
            let path = args.get(1).ok_or("missing package path")?;
            let name = args.get(2).ok_or("missing asset path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            let (_, data) = r.get(name).map_err(|c| format!("asset error {c}"))?.ok_or("asset not found")?;
            let l = thps_extract::level::decode(data).map_err(|e| e.to_string())?;
            let faces: usize = l.models.iter().map(|m| m.faces.len()).sum();
            let verts: usize = l.models.iter().map(|m| m.vertices.len()).sum();
            let drawable: usize = l.models.iter().flat_map(|m| &m.faces).filter(|f| f.is_drawable()).count();
            println!("{name}: {} objects, {} models, {verts} vertices, {faces} faces ({drawable} drawable)", l.objects.len(), l.models.len());
            println!("  textures {} (checksums {}), pal16 {}, pal256 {}, RGBs {}, HIER {}", l.textures.len(), l.tex_checksums.len(), l.pal16.len(), l.pal256.len(), l.rgbs.len(), l.hier.len());
            if let Some(z) = &l.zone_grid {
                println!("  zone grid {}x{} cell {} (Q20.12)", z.width, z.height, z.cell_size());
            }
            if args.iter().any(|a| a == "--collision") {
                match thps_extract::collision::build(&[&l]) {
                    Ok(m) => println!("  collision: {} faces", m.faces.len()),
                    Err(e) => println!("  collision: REJECTED {e}"),
                }
            }
            if args.get(3).map(String::as_str) == Some("--checksums") {
                for c in &l.tex_checksums {
                    println!("tex {c:08x}");
                }
            }
            for v in thps_extract::level::check_invariants(data, &l) {
                println!("  invariant: {v}");
            }
            Ok(())
        }
        Some("trg") => {
            let path = args.get(1).ok_or("missing package path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            let wanted: Vec<String> = match args.get(2).filter(|a| !a.starts_with("--")) {
                Some(n) => vec![n.clone()],
                None => r.names().into_iter().filter(|n| n.to_ascii_lowercase().ends_with(".trg")).collect(),
            };
            for name in wanted {
                let (_, data) = r.get(&name).map_err(|c| format!("asset error {c}"))?.ok_or("asset not found")?;
                match thps_extract::trgnode::decode(data) {
                    Ok(f) => {
                        let mut hist = std::collections::BTreeMap::<u16, usize>::new();
                        for n in &f.nodes {
                            *hist.entry(n.type_id()).or_default() += 1;
                        }
                        println!("{name}: ok, {} nodes, types {hist:?}", f.nodes.len());
                        if args.iter().any(|a| a == "--setup") {
                            let s = thps_extract::setup::build_setup(&f, None);
                            let spawned: usize = s.spawned.iter().filter(|&&b| b).count();
                            println!(
                                "  start {:?} spawned {spawned} rails {} props {} pickups {}",
                                s.start.as_ref().map(|st| st.name.as_str()),
                                s.rails.len(),
                                s.props.len(),
                                s.pickups.len()
                            );
                            if let Some(t) = args.iter().position(|a| a == "--node").and_then(|i| args.get(i + 1)).and_then(|v| v.parse::<usize>().ok()) {
                                println!("  node {t}: {:?}", f.nodes.get(t));
                            }
                            if let Some(t) = args.iter().position(|a| a == "--links-to").and_then(|i| args.get(i + 1)).and_then(|v| v.parse::<u16>().ok()) {
                                for (i, n) in f.nodes.iter().enumerate() {
                                    if n.links().contains(&t) {
                                        let d = format!("{n:?}");
                                        println!("  node {i} links to {t}: {}", &d[..d.len().min(110)]);
                                    }
                                }
                            }
                            for n in &f.nodes {
                                if let thps_extract::trgnode::Node::Restart { name, links, cmds, .. } = n {
                                    let ops: Vec<String> = cmds.iter().map(|c| format!("{:#x}", c.op)).collect();
                                    println!("  restart {name}: links {links:?} cmds {ops:?}");
                                }
                            }
                        }
                    }
                    Err(e) => println!("{name}: FAIL {e}"),
                }
            }
            Ok(())
        }
        Some("get") => {
            let path = args.get(1).ok_or("missing package path")?;
            let name = args.get(2).ok_or("missing asset path")?;
            let out = args.get(3).ok_or("missing output path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            let (_, data) = r.get(name).map_err(|c| format!("asset error {c}"))?.ok_or("asset not found")?;
            std::fs::write(out, data).map_err(|e| format!("{out}: {e}"))
        }
        Some("xa-songs") => {
            // Research tool: the songs `pack --music` finds in a multi-channel XA music file (THPS 2-4's COMPILED.XA).
            let mut disc = open_disc(Path::new(args.get(1).ok_or("missing disc path")?))?;
            let name = args.get(2).ok_or("missing file path on disc")?;
            let f = disc
                .list_files()
                .map_err(|e| e.to_string())?
                .into_iter()
                .find(|f| f.path.eq_ignore_ascii_case(name))
                .ok_or_else(|| format!("{name}: not on disc"))?;
            let raw = disc.read_raw_sectors(f.lba as u64, (f.size as u64).div_ceil(2048)).map_err(|e| e.to_string())?;
            let songs = thps_extract::xa::split_songs(&raw, &Default::default()).map_err(|e| e.to_string())?;
            let mut total = 0.0;
            for (i, s) in songs.iter().enumerate() {
                println!("{:>2}  slot {} ch {}  at {:>6.1} s  {:>6.1} s", i + 1, s.slot, s.channel, s.start_secs, s.secs);
                total += s.secs;
            }
            println!("{} songs, {:.1} minutes", songs.len(), total / 60.0);
            Ok(())
        }
        Some("xa-wav") => {
            // Research tool: decode every audio channel of one raw disc file to `<outdir>/chN.wav` (16-bit PCM).
            let mut disc = open_disc(Path::new(args.get(1).ok_or("missing disc path")?))?;
            let name = args.get(2).ok_or("missing file path on disc")?;
            let outdir = Path::new(args.get(3).ok_or("missing output directory")?);
            let f = disc
                .list_files()
                .map_err(|e| e.to_string())?
                .into_iter()
                .find(|f| f.path.eq_ignore_ascii_case(name))
                .ok_or_else(|| format!("{name}: not on disc"))?;
            let raw = disc.read_raw_sectors(f.lba as u64, (f.size as u64).div_ceil(2048)).map_err(|e| e.to_string())?;
            std::fs::create_dir_all(outdir).map_err(|e| e.to_string())?;
            for (ch, coding, n) in thps_extract::xa::survey(&raw) {
                let d = thps_extract::xa::decode_audio(&raw, Some(ch)).map_err(|e| e.to_string())?;
                let chans: u16 = if d.stereo { 2 } else { 1 };
                let mut w = Vec::with_capacity(44 + d.pcm.len() * 2);
                let data_len = (d.pcm.len() * 2) as u32;
                w.extend_from_slice(b"RIFF");
                w.extend_from_slice(&(36 + data_len).to_le_bytes());
                w.extend_from_slice(b"WAVEfmt ");
                w.extend_from_slice(&16u32.to_le_bytes());
                w.extend_from_slice(&1u16.to_le_bytes());
                w.extend_from_slice(&chans.to_le_bytes());
                w.extend_from_slice(&d.rate.to_le_bytes());
                w.extend_from_slice(&(d.rate * 2 * chans as u32).to_le_bytes());
                w.extend_from_slice(&(2 * chans).to_le_bytes());
                w.extend_from_slice(&16u16.to_le_bytes());
                w.extend_from_slice(b"data");
                w.extend_from_slice(&data_len.to_le_bytes());
                for s in &d.pcm {
                    w.extend_from_slice(&s.to_le_bytes());
                }
                let p = outdir.join(format!("ch{ch}.wav"));
                std::fs::write(&p, w).map_err(|e| e.to_string())?;
                println!("ch {ch} coding {coding:02x}: {n} sectors, {} Hz {}, {:.1} s -> {}", d.rate, if d.stereo { "stereo" } else { "mono" }, d.frames() as f64 / d.rate as f64, p.display());
            }
            Ok(())
        }
        Some("tricks2") => {
            // THPS 2's trick scripts and per-skater bindings from a package's `tricks.bin` (ADR-066).
            let path = args.get(1).ok_or("missing package path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            let (_, data) = r.get("tricks.bin").map_err(|c| format!("asset error {c}"))?.ok_or("tricks.bin not in this package (THPS 2 only)")?;
            let t = thps_extract::tricks2::parse(data).map_err(|e| e.to_string())?;
            println!("{} named scripts, {} skater lists", t.scripts.len(), t.skaters.len());
            let skater: Option<usize> = args.get(2).and_then(|a| a.parse().ok());
            for (i, s) in t.scripts.iter().enumerate() {
                println!("script {i:3} @{:#06x} {:<28} score {:?} anim {:?} speed {:?}", s.offset, s.name, s.score, s.anim, s.speed);
            }
            if let Some(k) = skater {
                for b in t.skaters.get(k).ok_or("skater index out of range")? {
                    let name = b.script.map(|i| t.scripts[i].name.as_str()).unwrap_or("?");
                    println!("skater {k}: cond {:?} entry {:#06x} flags {:#06x} -> {name}", b.cond, b.entry, b.flags);
                }
            }
            Ok(())
        }
        Some("anims") => {
            let path = args.get(1).ok_or("missing package path")?;
            let name = args.get(2).ok_or("missing asset path")?;
            let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
            let r = PackReader::open(&bytes).map_err(|c| format!("invalid package: code {c}"))?;
            let (_, data) = r.get(name).map_err(|c| format!("asset error {c}"))?.ok_or("asset not found")?;
            let counts = thps_extract::exe::anim_frame_counts(data).map_err(|e| e.to_string())?;
            println!("{name}: {} animations, {} frames in total", counts.len(), counts.iter().map(|&c| c as usize).sum::<usize>());
            println!("{counts:?}");
            // Decode every animation and check the stream boundaries (spec invariant: each animation
            // ends exactly where the next one starts).
            let (models, payload, _) = thps_extract::anim::character_packet(data).map_err(|e| e.to_string())?;
            let n = counts.len();
            let (mut ok, mut bad, mut lo, mut hi) = (0, 0, i16::MAX, i16::MIN);
            for a in 0..n {
                let off = |i: usize| u32::from_le_bytes(payload[4 + i * 8..8 + i * 8].try_into().unwrap()) as usize;
                match thps_extract::anim::decode_animation(payload, a, models) {
                    Ok(an) => {
                        let end = if a + 1 < n { off(a + 1) } else { payload.len() };
                        if off(a) + an.consumed == end || (a + 1 == n && end - (off(a) + an.consumed) < 4) {
                            ok += 1;
                        } else {
                            bad += 1;
                            println!("  anim {a}: consumed {} but next starts {} later", an.consumed, end as i64 - off(a) as i64);
                        }
                        for f in &an.frames {
                            for b in f {
                                for &r in &b[..3] {
                                    lo = lo.min(r);
                                    hi = hi.max(r);
                                }
                            }
                        }
                    }
                    Err(e) => {
                        bad += 1;
                        println!("  anim {a}: {e}");
                    }
                }
            }
            println!("decoded {ok}/{n} animations cleanly ({bad} bad), {models} bones, rotation range {lo}..{hi}");
            Ok(())
        }
        Some("make-fixture") => {
            let out = args.get(1).ok_or("missing output path")?;
            let mut b = thpkg_core::pack::PackBuilder::new(1);
            let psx = thps_extract::level::build_synthetic();
            let hash = thps_extract::level::decode(&psx).map_err(|e| e.to_string())?.model_checksums[0];
            b.add("test.psx", *b"PSX4", psx).map_err(|e| e.to_string())?;
            b.add("test_t.trg", *b"TRG2", thps_extract::trgnode::build_synthetic("test", hash)).map_err(|e| e.to_string())?;
            let bytes = b.finish().map_err(|e| e.to_string())?;
            std::fs::write(out, bytes).map_err(|e| format!("{out}: {e}"))?;
            Ok(())
        }
        _ => Err(String::new()),
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match run(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(m) if m.is_empty() => usage(),
        Err(m) => {
            eprintln!("error: {m}");
            ExitCode::FAILURE
        }
    }
}
