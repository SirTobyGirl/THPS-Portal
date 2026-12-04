//! ISO9660 reader over raw PS1 disc images (2352-byte Mode 1/Mode 2 sectors or 2048-byte cooked).

use crate::{fmt_err, u32le, Error, Result};
use std::collections::HashSet;
use std::io::{Read, Seek, SeekFrom};

const USER: u64 = 2048;
const RAW: u64 = 2352;
const MAX_FILE: u64 = 1 << 30;
const MAX_DIR: u64 = 16 << 20;
const MAX_DEPTH: usize = 8;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct IsoFile {
    /// Path without leading '/', version suffix (";1") stripped, original case.
    pub path: String,
    pub lba: u32,
    pub size: u32,
}

pub struct Disc<R> {
    r: R,
    stride: u64,
    data_off: u64,
    sectors: u64,
}

impl<R: Read + Seek> Disc<R> {
    pub fn open(mut r: R) -> Result<Self> {
        let len = r.seek(SeekFrom::End(0))?;
        // Raw 2352: look for the CD sync pattern at sector 16.
        if len >= 17 * RAW {
            let mut h = [0u8; 16];
            r.seek(SeekFrom::Start(16 * RAW))?;
            r.read_exact(&mut h)?;
            if h[0] == 0 && h[1..11].iter().all(|&b| b == 0xFF) && h[11] == 0 {
                let data_off = match h[15] {
                    1 => 16,
                    2 => 24, // Mode 2 Form 1 (user data after 8-byte subheader)
                    m => return fmt_err(format!("iso: unknown sector mode {m}")),
                };
                let d = Disc { r, stride: RAW, data_off, sectors: len / RAW };
                return d.check_pvd();
            }
        }
        if len >= 17 * USER {
            let d = Disc { r, stride: USER, data_off: 0, sectors: len / USER };
            return d.check_pvd();
        }
        fmt_err("iso: image too small")
    }

    fn check_pvd(mut self) -> Result<Self> {
        let pvd = self.read_sectors(16, 1)?;
        if pvd[0] != 1 || &pvd[1..6] != b"CD001" {
            return fmt_err("iso: no ISO9660 primary volume descriptor at LBA 16");
        }
        Ok(self)
    }

    pub fn sector_count(&self) -> u64 {
        self.sectors
    }
    pub fn is_raw(&self) -> bool {
        self.stride == RAW
    }

    /// Reads `count` sectors of 2048-byte user data.
    pub fn read_sectors(&mut self, lba: u64, count: u64) -> Result<Vec<u8>> {
        let end = lba.checked_add(count).ok_or_else(|| Error::Format("iso: lba overflow".into()))?;
        if end > self.sectors {
            return fmt_err(format!("iso: read past end of image (lba {lba} + {count} > {})", self.sectors));
        }
        let mut out = Vec::with_capacity((count * USER) as usize);
        let mut buf = vec![0u8; (self.stride * 256) as usize];
        let mut cur = lba;
        while cur < end {
            let n = (end - cur).min(256);
            let chunk = &mut buf[..(n * self.stride) as usize];
            self.r.seek(SeekFrom::Start(cur * self.stride))?;
            self.r.read_exact(chunk)?;
            for i in 0..n {
                let s = (i * self.stride + self.data_off) as usize;
                out.extend_from_slice(&chunk[s..s + USER as usize]);
            }
            cur += n;
        }
        Ok(out)
    }

    /// Reads whole raw 2352-byte sectors (for XA/MDEC `.STR` streams). Raw images only.
    pub fn read_raw_sectors(&mut self, lba: u64, count: u64) -> Result<Vec<u8>> {
        if !self.is_raw() {
            return Err(Error::Unsupported("raw sector access needs a 2352-byte image".into()));
        }
        let end = lba.checked_add(count).ok_or_else(|| Error::Format("iso: lba overflow".into()))?;
        if end > self.sectors {
            return fmt_err("iso: raw read past end of image");
        }
        let mut out = vec![0u8; (count * RAW) as usize];
        self.r.seek(SeekFrom::Start(lba * RAW))?;
        self.r.read_exact(&mut out)?;
        Ok(out)
    }

    pub fn read_file(&mut self, f: &IsoFile) -> Result<Vec<u8>> {
        self.read_file_range(f, 0, f.size as u64)
    }

    /// Reads `len` bytes at byte offset `off` within the file.
    pub fn read_file_range(&mut self, f: &IsoFile, off: u64, len: u64) -> Result<Vec<u8>> {
        let end = off.checked_add(len).ok_or_else(|| Error::Format("iso: range overflow".into()))?;
        if end > f.size as u64 {
            return fmt_err(format!("iso: range {off}+{len} exceeds file '{}' size {}", f.path, f.size));
        }
        if len > MAX_FILE {
            return fmt_err("iso: refusing to read more than 1 GiB at once");
        }
        if len == 0 {
            return Ok(Vec::new());
        }
        let first = off / USER;
        let last = (end - 1) / USER;
        let data = self.read_sectors(f.lba as u64 + first, last - first + 1)?;
        let s = (off - first * USER) as usize;
        Ok(data[s..s + len as usize].to_vec())
    }

    /// Lists every file reachable from the root directory (depth-limited, loop-safe).
    pub fn list_files(&mut self) -> Result<Vec<IsoFile>> {
        let pvd = self.read_sectors(16, 1)?;
        let root = &pvd[156..190];
        let lba = u32le(root, 2).unwrap();
        let size = u32le(root, 10).unwrap();
        let mut out = Vec::new();
        let mut seen = HashSet::new();
        self.walk(lba, size, String::new(), 0, &mut seen, &mut out)?;
        Ok(out)
    }

    fn walk(
        &mut self,
        lba: u32,
        size: u32,
        prefix: String,
        depth: usize,
        seen: &mut HashSet<u32>,
        out: &mut Vec<IsoFile>,
    ) -> Result<()> {
        if depth > MAX_DEPTH {
            return fmt_err("iso: directory nesting too deep");
        }
        if !seen.insert(lba) {
            return fmt_err("iso: directory loop");
        }
        if size as u64 > MAX_DIR {
            return fmt_err("iso: directory too large");
        }
        let dir = self.read_sectors(lba as u64, (size as u64).div_ceil(USER))?;
        let dir = &dir[..size as usize];
        let mut i = 0usize;
        while i < dir.len() {
            let len = dir[i] as usize;
            if len == 0 {
                i = (i / USER as usize + 1) * USER as usize; // records never span sectors
                continue;
            }
            if len < 34 || i + len > dir.len() {
                return fmt_err("iso: malformed directory record");
            }
            let rec = &dir[i..i + len];
            i += len;
            let nlen = rec[32] as usize;
            if 33 + nlen > len {
                return fmt_err("iso: directory record name overruns record");
            }
            let raw_name = &rec[33..33 + nlen];
            if raw_name == [0] || raw_name == [1] {
                continue; // "." and ".."
            }
            let name = String::from_utf8_lossy(raw_name).into_owned();
            let name = name.split(';').next().unwrap_or("").to_string();
            let extent = u32le(rec, 2).unwrap();
            let esize = u32le(rec, 10).unwrap();
            let path = if prefix.is_empty() { name } else { format!("{prefix}/{name}") };
            if rec[25] & 2 != 0 {
                self.walk(extent, esize, path, depth + 1, seen, out)?;
            } else {
                let needed = (esize as u64).div_ceil(USER);
                if extent as u64 + needed > self.sectors {
                    return fmt_err(format!("iso: file '{path}' extends past end of image"));
                }
                out.push(IsoFile { path, lba: extent, size: esize });
            }
        }
        Ok(())
    }
}
