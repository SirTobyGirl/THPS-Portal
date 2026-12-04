//! Maps disc file names to `.thpkg` asset FourCCs (ADR-010).

pub const PSX4: [u8; 4] = *b"PSX4";
pub const PSX6: [u8; 4] = *b"PSX6";
pub const TRG2: [u8; 4] = *b"TRG2";
pub const FNT4: [u8; 4] = *b"FNT4";
pub const VAB7: [u8; 4] = *b"VAB7";
pub const BMP8: [u8; 4] = *b"BMP8";
pub const REC1: [u8; 4] = *b"REC1";
pub const TEXT: [u8; 4] = *b"TEXT";
pub const STRX: [u8; 4] = *b"STRX";
pub const EXEC: [u8; 4] = *b"EXEC";
pub const BLOB: [u8; 4] = *b"BLOB";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Psx,
    Trg,
    Fnt,
    Vab,
    /// Archive: expanded into members at pack time, not stored itself.
    Pre,
    Passthrough([u8; 4]),
}

pub fn classify(name: &str) -> Kind {
    let lower = name.to_ascii_lowercase();
    let ext = lower.rsplit_once('.').map(|(_, e)| e).unwrap_or("");
    match ext {
        "psx" => Kind::Psx,
        "trg" => Kind::Trg,
        "fnt" => Kind::Fnt,
        "vab" => Kind::Vab,
        "pre" => Kind::Pre,
        "bmp" => Kind::Passthrough(BMP8),
        "rec" => Kind::Passthrough(REC1),
        "txt" => Kind::Passthrough(TEXT),
        "str" => Kind::Passthrough(STRX),
        _ => Kind::Passthrough(BLOB),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn by_extension_case_insensitive() {
        assert_eq!(classify("SKMALL.PSX"), Kind::Psx);
        assert_eq!(classify("a.Pre"), Kind::Pre);
        assert_eq!(classify("noext"), Kind::Passthrough(BLOB));
        assert_eq!(classify("x.zlb"), Kind::Passthrough(BLOB));
        assert_eq!(classify("title_h.bmp"), Kind::Passthrough(BMP8));
    }
}
