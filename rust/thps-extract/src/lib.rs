//! thps-extract: PS1 disc reader and asset extractors that feed `.thpkg` packages.
//!
//! Nothing here embeds game data; every test uses synthetic fixtures (`fixtures`) or
//! user-supplied discs gated behind `THPS_TEST_DISCS_DIR` (ADR-010).

pub mod anim;
pub mod bmp;
pub mod cdwad;
pub mod classify;
pub mod collision;
pub mod exe;
pub mod fixtures;
pub mod fnt;
pub mod iso;
pub mod level;
pub mod library;
pub mod names;
pub mod p2lv;
pub mod pipeline;
pub mod pre;
pub mod psx;
pub mod rec;
pub mod scene;
pub mod setup;
pub mod tricks2;
pub mod trg;
pub mod trgnode;
pub mod vab;
pub mod xa;

use std::fmt;

#[derive(Debug)]
pub enum Error {
    Io(std::io::Error),
    /// Structurally invalid input. The string names the format and the failed check.
    Format(String),
    /// A valid-looking structure that this crate deliberately does not handle.
    Unsupported(String),
    Pack(thpkg_core::pack::PackError),
}

pub type Result<T> = std::result::Result<T, Error>;

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Error::Io(e) => write!(f, "io: {e}"),
            Error::Format(s) => write!(f, "format: {s}"),
            Error::Unsupported(s) => write!(f, "unsupported: {s}"),
            Error::Pack(e) => write!(f, "pack: {e}"),
        }
    }
}
impl std::error::Error for Error {}
impl From<std::io::Error> for Error {
    fn from(e: std::io::Error) -> Self {
        Error::Io(e)
    }
}
impl From<thpkg_core::pack::PackError> for Error {
    fn from(e: thpkg_core::pack::PackError) -> Self {
        Error::Pack(e)
    }
}

pub(crate) fn fmt_err<T>(msg: impl Into<String>) -> Result<T> {
    Err(Error::Format(msg.into()))
}

/// Bounds-checked little-endian reads. Return `None` instead of panicking.
pub(crate) fn u16le(b: &[u8], o: usize) -> Option<u16> {
    Some(u16::from_le_bytes(b.get(o..o.checked_add(2)?)?.try_into().ok()?))
}
pub(crate) fn u32le(b: &[u8], o: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(o..o.checked_add(4)?)?.try_into().ok()?))
}
