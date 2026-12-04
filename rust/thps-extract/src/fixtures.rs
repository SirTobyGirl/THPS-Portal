//! Synthetic disc images for tests. Contains no game data.

use crate::{cdwad, pre};

const USER: usize = 2048;
const RAW: usize = 2352;

fn put_sector(img: &mut Vec<u8>, raw: bool, lba: usize, data: &[u8]) {
    assert!(data.len() <= USER);
    let stride = if raw { RAW } else { USER };
    if img.len() < (lba + 1) * stride {
        img.resize((lba + 1) * stride, 0);
    }
    let base = lba * stride;
    if raw {
        img[base] = 0;
        for b in &mut img[base + 1..base + 11] {
            *b = 0xFF;
        }
        img[base + 11] = 0;
        img[base + 15] = 2; // Mode 2; Form 1 subheader left zero
        img[base + 24..base + 24 + data.len()].copy_from_slice(data);
    } else {
        img[base..base + data.len()].copy_from_slice(data);
    }
}

fn dir_record(name: &[u8], extent: u32, size: u32, is_dir: bool) -> Vec<u8> {
    let mut len = 33 + name.len();
    if len % 2 == 1 {
        len += 1;
    }
    let mut r = vec![0u8; len];
    r[0] = len as u8;
    r[2..6].copy_from_slice(&extent.to_le_bytes());
    r[6..10].copy_from_slice(&extent.to_be_bytes());
    r[10..14].copy_from_slice(&size.to_le_bytes());
    r[14..18].copy_from_slice(&size.to_be_bytes());
    r[25] = if is_dir { 2 } else { 0 };
    r[32] = name.len() as u8;
    r[33..33 + name.len()].copy_from_slice(name);
    r
}

/// Builds an ISO9660 image. Paths may contain one `/` (single subdirectory level).
/// `raw` selects 2352-byte Mode 2 sectors instead of cooked 2048-byte sectors.
pub fn build_disc(files: &[(&str, Vec<u8>)], raw: bool) -> Vec<u8> {
    let mut img = Vec::new();
    let mut next = 24usize; // data area starts at LBA 24
    // Place file data.
    let mut placed: Vec<(String, u32, u32)> = Vec::new();
    for (path, data) in files {
        let lba = next;
        for (i, chunk) in data.chunks(USER).enumerate() {
            put_sector(&mut img, raw, lba + i, chunk);
        }
        next += data.len().div_ceil(USER).max(1);
        placed.push((path.to_string(), lba as u32, data.len() as u32));
    }
    // Subdirectories (one level) get their own directory sector.
    let mut subdirs: Vec<(String, usize)> = Vec::new();
    for (p, _, _) in &placed {
        if let Some((d, _)) = p.split_once('/') {
            if !subdirs.iter().any(|(n, _)| n == d) {
                subdirs.push((d.to_string(), 0));
            }
        }
    }
    for s in subdirs.iter_mut() {
        s.1 = next;
        next += 1;
    }
    let root_lba = 18usize;
    let mut root = Vec::new();
    root.extend(dir_record(&[0], root_lba as u32, USER as u32, true));
    root.extend(dir_record(&[1], root_lba as u32, USER as u32, true));
    for (d, lba) in &subdirs {
        root.extend(dir_record(d.as_bytes(), *lba as u32, USER as u32, true));
        let mut sub = Vec::new();
        sub.extend(dir_record(&[0], *lba as u32, USER as u32, true));
        sub.extend(dir_record(&[1], root_lba as u32, USER as u32, true));
        for (p, l, s) in &placed {
            if let Some((pd, name)) = p.split_once('/') {
                if pd == d {
                    sub.extend(dir_record(format!("{name};1").as_bytes(), *l, *s, false));
                }
            }
        }
        assert!(sub.len() <= USER);
        put_sector(&mut img, raw, *lba, &sub);
    }
    for (p, l, s) in &placed {
        if !p.contains('/') {
            root.extend(dir_record(format!("{p};1").as_bytes(), *l, *s, false));
        }
    }
    assert!(root.len() <= USER, "fixture root directory too large");
    put_sector(&mut img, raw, root_lba, &root);
    // Primary volume descriptor.
    let mut pvd = vec![0u8; USER];
    pvd[0] = 1;
    pvd[1..6].copy_from_slice(b"CD001");
    pvd[6] = 1;
    pvd[156..156 + 34].copy_from_slice(&dir_record(&[0], root_lba as u32, USER as u32, true)[..34]);
    put_sector(&mut img, raw, 16, &pvd);
    let mut term = vec![0u8; USER];
    term[0] = 255;
    term[1..6].copy_from_slice(b"CD001");
    put_sector(&mut img, raw, 17, &term);
    // Pad to the full extent.
    let stride = if raw { RAW } else { USER };
    if img.len() < next * stride {
        img.resize(next * stride, 0);
    }
    img
}

/// A THPS1-shaped disc: `SYSTEM.CNF`, an executable stub, `CD.HED`/`CD.WAD` with a PRE,
/// PSX, TRG, FNT and VAB member (plus a duplicate name), and a stream file.
pub fn build_thps1_like(raw: bool) -> Vec<u8> {
    use crate::{fnt, psx, trg, vab};
    let inner_pre = pre::build(&[("bar1.bmp", b"BM-one"), ("mainf.fnt", &fnt::build(3, 16))]);
    let members: Vec<(&str, Vec<u8>)> = vec![
        ("level.pre", inner_pre),
        ("lvl.psx", psx::build(1, &[vec![0; 28]], &[(psx::PKT_HIER, vec![0; 4])], &[0; 8])),
        ("lvl_t.trg", trg::build(&[&[1, 2, 3], &[4]])),
        ("start.fnt", fnt::build(2, 8)),
        ("skate.vab", vab::build(1, &[vec![0u8; 16], vec![0u8; 32]])),
        ("title.bmp", b"BM-title".to_vec()),
        ("title.bmp", b"BM-dupe".to_vec()),
        ("demoa.rec", vec![5; 20]),
    ];
    let mut wad = Vec::new();
    let mut hed_entries: Vec<(&str, u32, u32)> = Vec::new();
    for (n, d) in &members {
        while wad.len() % USER != 0 {
            wad.push(0);
        }
        hed_entries.push((n, wad.len() as u32, d.len() as u32));
        wad.extend_from_slice(d);
    }
    let hed = cdwad::build_hed(&hed_entries);
    build_disc(
        &[
            ("SYSTEM.CNF", b"BOOT = cdrom:\\SLUS_008.60;1\r\nTCB = 4\r\n".to_vec()),
            ("SLUS_008.60", vec![0x11; 64]),
            ("CD.HED", hed),
            ("CD.WAD", wad),
            ("INTRO.STR", vec![0x22; 3000]),
        ],
        raw,
    )
}
