//! Name recovery for hash-keyed archives (THPS2 `CD.HED`, ADR-022).
//!
//! The archive stores only a hash per file. Names are recovered black-box from the user's own disc:
//! every printable string in the executable and in the archive's own members is a candidate (as is
//! its base name), and level-style stems from those strings are combined with the level suffixes
//! and extensions seen on disc. A candidate is accepted only when its hash is one the archive
//! actually contains **and** the member's leading bytes fit the extension (`.psx` level header,
//! `_TRG`, `pBAV`, `BM`, `#ifn` for `.psh`). The content check matters: the stem x suffix x
//! extension product is millions of candidates against ~1700 wanted 32-bit hashes, so a few pure
//! hash collisions (junk names such as `vvvvvyx_O.trg`) are expected without it (THPS4 showed two).

use crate::cdwad::hash_name;
use std::collections::{HashMap, HashSet};

const MIN_LEN: usize = 3;
const MAX_LEN: usize = 64;
const SUFFIXES: [&str; 4] = ["", "_L", "_T", "_O"];
// Only extensions whose content can be checked are generated from stems (see `content_fits`).
const EXTENSIONS: [&str; 6] = [".psx", ".psh", ".trg", ".vab", ".bin", ".fnt"];

/// Printable ASCII runs of `MIN_LEN..=MAX_LEN` bytes found in `data`, added to `out`.
pub fn collect_strings(data: &[u8], out: &mut HashSet<String>) {
    let mut start = None;
    for (i, &b) in data.iter().enumerate().chain(std::iter::once((data.len(), &0u8))) {
        let printable = (0x20..0x7F).contains(&b);
        match (printable, start) {
            (true, None) => start = Some(i),
            (false, Some(s)) => {
                let n = i - s;
                if (MIN_LEN..=MAX_LEN).contains(&n) {
                    out.insert(String::from_utf8_lossy(&data[s..i]).into_owned());
                }
                start = None;
            }
            _ => {}
        }
    }
}

/// Candidate names from a user-supplied list: one per line, blank lines and `#` comments skipped, trailing CR / spaces trimmed.
/// The list only supplies candidates; `recover` keeps a name when its hash equals an entry's.
pub fn parse_name_list(text: &str) -> Vec<String> {
    text.lines().map(str::trim).filter(|l| !l.is_empty() && !l.starts_with('#')).map(str::to_string).collect()
}

/// Returns `hash -> name` for every wanted hash that a candidate derived from `strings` reproduces.
pub fn recover(wanted: &HashMap<u32, [u8; 4]>, strings: &HashSet<String>) -> HashMap<u32, String> {
    let mut found: HashMap<u32, String> = HashMap::new();
    // `checked`: stem-built candidates (millions) must fit the content; strings found verbatim in
    // the data (tens of thousands) are trusted, so e.g. data files named `*.bin` still resolve.
    let try_name = |name: &str, checked: bool, found: &mut HashMap<u32, String>| {
        let h = hash_name(name);
        if let Some(head) = wanted.get(&h) {
            if !checked || content_fits(name, head) {
                found.entry(h).or_insert_with(|| name.to_string());
            }
        }
    };
    let mut stems: HashSet<&str> = HashSet::new();
    for s in strings {
        let base = s.rsplit(['\\', '/']).next().unwrap_or(s);
        if base.contains('.') {
            try_name(s, false, &mut found);
            try_name(base, false, &mut found);
            try_name(base.trim_start_matches(['@', ' ']), false, &mut found);
        }
        // Level-style stems: a short alphanumeric word, with a trailing level suffix removed.
        if (MIN_LEN..=12).contains(&s.len()) && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') {
            let stem = [("_L"), ("_T"), ("_O"), ("_l"), ("_t"), ("_o")]
                .iter()
                .find_map(|suf| s.strip_suffix(suf))
                .unwrap_or(s);
            if !stem.is_empty() {
                stems.insert(stem);
            }
        }
    }
    for stem in stems {
        for suf in SUFFIXES {
            for ext in EXTENSIONS {
                try_name(&format!("{stem}{suf}{ext}"), true, &mut found);
            }
        }
    }
    found
}

/// Whether a member that starts with `head` can carry the extension of `name`. Extensions without a
/// reliable magic are accepted (they are only reachable through names found verbatim in the data).
pub fn content_fits(name: &str, head: &[u8; 4]) -> bool {
    let ext = name.rsplit_once('.').map(|(_, e)| e.to_ascii_lowercase()).unwrap_or_default();
    match ext.as_str() {
        "psx" => head == &[4, 0, 2, 0],
        "trg" => head == b"_TRG",
        "vab" => head == b"pBAV",
        "bmp" => head.starts_with(b"BM"),
        "psh" => head == b"#ifn",
        // Front-end code overlays start with a MIPS `lui` (`xx xx rr 3c`); fonts with a small count.
        "bin" => head[3] == 0x3c,
        "fnt" => head[1..] == [0, 0, 0],
        _ => true,
    }
}

/// File extension guessed from a member's leading bytes, for members whose name is unknown.
pub fn extension_from_magic(data: &[u8]) -> &'static str {
    match data.get(..4) {
        Some([b'B', b'M', ..]) => "bmp",
        Some(b"_TRG") => "trg",
        Some(b"pBAV") => "vab",
        Some([4, 0, 2, 0]) => "psx",
        Some(b"#ifn") | Some(b"#def") => "txt",
        _ => "dat",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn recovers_direct_and_stem_names() {
        let wanted: HashMap<u32, [u8; 4]> = [
            ("tankbka1.bmp", *b"BM8D"),
            ("SkMall_T.trg", *b"_TRG"),
            ("hawk2_L.psx", [4, 0, 2, 0]),
            ("nothere.bin", [0; 4]),
            // Right hash, wrong content: must be rejected (a hash collision with a junk name).
            ("junk_t.trg", *b"BM8D"),
        ]
        .iter()
        .map(|(n, h)| (hash_name(n), *h))
        .collect();
        let mut strings = HashSet::new();
        collect_strings(b"\x00\x01@b tankbka1.bmp\x00xx\x00c:\\psx\\tankbka1.bmp\x00SkMall_T\x00hawk2_L\x00junk_t\x00", &mut strings);
        assert!(strings.contains("SkMall_T") && strings.contains("hawk2_L"));
        let got = recover(&wanted, &strings);
        assert_eq!(got.get(&hash_name("tankbka1.bmp")).map(String::as_str), Some("tankbka1.bmp"));
        assert_eq!(got.get(&hash_name("SkMall_T.trg")).map(String::as_str), Some("SkMall_T.trg"));
        assert_eq!(got.get(&hash_name("hawk2_L.psx")).map(String::as_str), Some("hawk2_L.psx"));
        assert!(!got.contains_key(&hash_name("nothere.bin")));
        assert!(!got.contains_key(&hash_name("junk_t.trg")), "content check rejects a mismatching extension");
    }

    #[test]
    fn a_supplied_name_list_names_entries_by_hash_only() {
        let wanted: HashMap<u32, [u8; 4]> = [("ACCREDIT.BMP", *b"BM8D"), ("1P.TXT", [0; 4])].iter().map(|(n, h)| (hash_name(n), *h)).collect();
        let list = "# a comment\r\nACCREDIT.BMP\r\n\n  1P.TXT  \n#thps2files\nnotinthisarchive.bmp\n";
        let names = parse_name_list(list);
        assert_eq!(names, vec!["ACCREDIT.BMP", "1P.TXT", "notinthisarchive.bmp"]);
        let got = recover(&wanted, &names.into_iter().collect());
        assert_eq!(got.len(), 2);  // the foreign name matches nothing and is dropped
        assert_eq!(got.get(&hash_name("1P.TXT")).map(String::as_str), Some("1P.TXT"));
    }

    #[test]
    fn magic_extensions() {
        assert_eq!(extension_from_magic(b"BM8D...."), "bmp");
        assert_eq!(extension_from_magic(&[4, 0, 2, 0, 9]), "psx");
        assert_eq!(extension_from_magic(b"_TRG\x02"), "trg");
        assert_eq!(extension_from_magic(b"zz"), "dat");
    }
}
