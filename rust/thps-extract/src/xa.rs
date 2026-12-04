//! CD-ROM XA ADPCM audio (ADR-091): the music of THPS 1 lives in the audio sectors of the band `.STR` files (video interleaved).
//! `decode_audio` walks the raw 2352-byte sectors of a stream (`STRX` assets), takes the audio sectors of one channel and decodes their
//! sound groups to 16-bit PCM. Clean-room: from the public CD-XA format description (sector sub-header, 18 sound groups of 128 bytes,
//! four filters), checked against an independent decoder on the user's own disc data.
use crate::{fmt_err, Result};

pub const RAW_SECTOR: usize = 2352;
const SUBHEADER: usize = 16; // sync (12) + header (4); the sub-header follows
const DATA: usize = 24; // after the sub-header (8 bytes: file, channel, submode, coding, twice)
const GROUPS: usize = 18;
const GROUP: usize = 128;

/// One decoded stream: interleaved PCM (L R L R for stereo, one sample per frame for mono).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Decoded {
    pub channel: u8,
    pub rate: u32,
    pub stereo: bool,
    pub pcm: Vec<i16>,
}

impl Decoded {
    pub fn frames(&self) -> usize {
        self.pcm.len() / if self.stereo { 2 } else { 1 }
    }
}

/// Keeps only the Form 2 audio sectors of a raw stream (the video and any data sectors are dropped): the music without the film. The result
/// is still a raw sector stream, so `decode_audio` reads it exactly as it reads the original (a stream with no audio gives an empty vec).
pub fn audio_only(raw: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    for s in raw.as_chunks::<RAW_SECTOR>().0 {
        if s[SUBHEADER + 2] & 0x04 != 0 && s[SUBHEADER + 2] & 0x20 != 0 {
            out.extend_from_slice(s);
        }
    }
    out
}

/// How many audio sectors each (channel, coding) has in a raw stream, in channel order: `(channel, coding, sectors)`.
pub fn survey(raw: &[u8]) -> Vec<(u8, u8, usize)> {
    let mut v: Vec<(u8, u8, usize)> = Vec::new();
    for s in raw.as_chunks::<RAW_SECTOR>().0 {
        if s[SUBHEADER + 2] & 0x04 == 0 || s[SUBHEADER + 2] & 0x20 == 0 {
            continue; // not a Form 2 audio sector
        }
        let (ch, coding) = (s[SUBHEADER + 1], s[SUBHEADER + 3]);
        match v.iter_mut().find(|e| e.0 == ch && e.1 == coding) {
            Some(e) => e.2 += 1,
            None => v.push((ch, coding, 1)),
        }
    }
    v.sort_unstable();
    v
}

const FILTERS: [(i32, i32); 4] = [(0, 0), (60, 0), (115, -52), (98, -55)];

#[derive(Clone, Copy, Default)]
struct History {
    old: i32,
    older: i32,
}

/// One block (28 samples) of one sound group: the shared per-channel history carries on.
fn decode_block(group: &[u8], block: usize, h: &mut History, out: &mut [i16; 28]) {
    // Sound parameters: blocks 0..3 at bytes 0..3, blocks 4..7 at bytes 8..11 (each set is stored twice).
    let param = group[(block & 3) + ((block >> 2) << 3)];
    let mut shift = (param & 0x0F) as i32;
    if shift > 12 {
        shift = 9;
    }
    let (f0, f1) = FILTERS[((param >> 4) & 3) as usize];
    for (w, o) in out.iter_mut().enumerate() {
        let byte = group[16 + w * 4 + (block >> 1)];
        let nib = if block & 1 == 0 { byte & 0x0F } else { byte >> 4 };
        let raw = ((nib as i16) << 12) >> shift; // sign-extend the nibble in the top of a 16-bit word, then scale
        let s = (raw as i32 + ((h.old * f0 + h.older * f1 + 32) >> 6)).clamp(-32768, 32767);
        h.older = h.old;
        h.old = s;
        *o = s as i16;
    }
}

/// Decodes the audio sectors of `channel` (`None`: the channel with the most audio sectors) of a raw stream. 4-bit audio only (what the
/// game uses); a stream with 8-bit audio or no audio is an error.
pub fn decode_audio(raw: &[u8], channel: Option<u8>) -> Result<Decoded> {
    if !raw.len().is_multiple_of(RAW_SECTOR) {
        return fmt_err("xa: stream is not a whole number of raw sectors");
    }
    let table = survey(raw);
    let ch = match channel {
        Some(c) => c,
        None => match table.iter().max_by_key(|e| e.2) {
            Some(e) => e.0,
            None => return fmt_err("xa: no audio sectors"),
        },
    };
    let mut out = Vec::new();
    let mut fmt: Option<(bool, u32)> = None;
    let mut hist = [History::default(); 2];
    for s in raw.as_chunks::<RAW_SECTOR>().0 {
        let (submode, coding) = (s[SUBHEADER + 2], s[SUBHEADER + 3]);
        if submode & 0x04 == 0 || submode & 0x20 == 0 || s[SUBHEADER + 1] != ch {
            continue;
        }
        if coding & 0x10 != 0 {
            return fmt_err("xa: 8-bit audio is not supported");
        }
        let (stereo, rate) = (coding & 1 != 0, if coding & 4 != 0 { 18900 } else { 37800 });
        match fmt {
            None => fmt = Some((stereo, rate)),
            Some(f) if f != (stereo, rate) => return fmt_err("xa: the audio format changes inside the channel"),
            _ => {}
        }
        for g in 0..GROUPS {
            let group = &s[DATA + g * GROUP..DATA + (g + 1) * GROUP];
            let mut blk = [[0i16; 28]; 8];
            for (b, out_block) in blk.iter_mut().enumerate() {
                let c = if stereo { b & 1 } else { 0 };
                decode_block(group, b, &mut hist[c], out_block);
            }
            if stereo {
                for pair in blk.as_chunks::<2>().0 {
                    for (l, r) in pair[0].iter().zip(pair[1].iter()) {
                        out.push(*l);
                        out.push(*r);
                    }
                }
            } else {
                for b in blk.iter() {
                    out.extend_from_slice(b);
                }
            }
        }
    }
    let Some((stereo, rate)) = fmt else { return fmt_err("xa: no audio in that channel") };
    Ok(Decoded { channel: ch, rate, stereo, pcm: out })
}

/// How `split_songs` finds the songs of a multi-channel music file (ADR-092). All times are seconds of one channel's audio.
#[derive(Debug, Clone, Copy)]
pub struct SplitParams {
    /// A sector-sized window whose loudest sample is below this counts as silence (the padding between songs decodes to exactly 0).
    pub silence_peak: i16,
    /// Silence at least this long inside a slot separates two songs.
    pub gap: f64,
    /// A sound run shorter than this is not a song (clicks, fragments of a fade).
    pub min_song: f64,
    /// A silence this long that ends in sound counts towards a slot boundary.
    pub slot_silence: f64,
    /// Silence ends of this many different channels within `cluster` seconds make a slot boundary.
    pub slot_channels: usize,
    pub cluster: f64,
}

impl Default for SplitParams {
    fn default() -> Self {
        SplitParams { silence_peak: 64, gap: 2.0, min_song: 10.0, slot_silence: 1.0, slot_channels: 3, cluster: 1.5 }
    }
}

/// One song of a multi-channel XA music file: the stretch `[first, last)` of the channel's own audio sectors, in `slot` (a fixed-length
/// stretch of the file all channels share).
#[derive(Debug, Clone, PartialEq)]
pub struct Song {
    pub slot: usize,
    pub channel: u8,
    pub first: usize,
    pub last: usize,
    pub start_secs: f64,
    pub secs: f64,
}

/// Splits a raw multi-channel XA music file (THPS 2-4's `COMPILED.XA`: eight interleaved stereo channels) into songs. Each channel is cut into
/// fixed-length slots (found where several channels leave their silence together) and a slot holds one or two songs padded with silence, so a
/// song is a run of sound inside a slot, separated by silences of `gap` or more; runs shorter than `min_song` are dropped. The result is
/// ordered by slot, channel, start.
pub fn split_songs(raw: &[u8], p: &SplitParams) -> Result<Vec<Song>> {
    let table = survey(raw);
    let mut channels: Vec<u8> = table.iter().map(|e| e.0).collect();
    channels.dedup();
    if channels.is_empty() {
        return fmt_err("xa: no audio sectors");
    }
    // per channel: the loudest sample of every sector-sized window
    let mut peaks: Vec<Vec<i16>> = Vec::new();
    let mut spw = 0.0; // seconds per window
    for &c in &channels {
        let d = decode_audio(raw, Some(c))?;
        let n = table.iter().filter(|e| e.0 == c).map(|e| e.2).sum::<usize>();
        let per = d.pcm.len() / n.max(1);
        if per == 0 {
            return fmt_err("xa: empty channel");
        }
        spw = per as f64 / (if d.stereo { 2.0 } else { 1.0 }) / d.rate as f64;
        peaks.push(d.pcm.chunks(per).map(|w| w.iter().map(|s| s.saturating_abs()).max().unwrap_or(0)).collect());
    }
    let n = peaks.iter().map(Vec::len).min().unwrap_or(0);
    let win = |secs: f64| ((secs / spw).ceil() as usize).max(1);
    let silent = |ci: usize, k: usize| peaks[ci][k] < p.silence_peak;

    // slot boundaries: where silences of several channels end within a second or so of each other
    let mut ends: Vec<(usize, usize)> = Vec::new(); // (window, channel index)
    for ci in 0..channels.len() {
        let mut k = 0;
        while k < n {
            if silent(ci, k) {
                let mut j = k;
                while j < n && silent(ci, j) {
                    j += 1;
                }
                if j < n && j - k >= win(p.slot_silence) {
                    ends.push((j, ci));
                }
                k = j;
            } else {
                k += 1;
            }
        }
    }
    ends.sort_unstable();
    let mut bounds = vec![0usize];
    let mut i = 0;
    while i < ends.len() {
        let mut j = i + 1;
        while j < ends.len() && ends[j].0 - ends[j - 1].0 <= win(p.cluster) {
            j += 1;
        }
        let mut who: Vec<usize> = ends[i..j].iter().map(|e| e.1).collect();
        who.sort_unstable();
        who.dedup();
        if who.len() >= p.slot_channels {
            bounds.push(ends[i + (j - i) / 2].0); // the middle of the cluster
        }
        i = j;
    }
    bounds.push(n);
    bounds.dedup();

    // songs: sound runs inside each slot of each channel
    let mut songs = Vec::new();
    for (slot, w) in bounds.windows(2).enumerate() {
        for (ci, &channel) in channels.iter().enumerate() {
            let (lo, hi) = (w[0], w[1]);
            let mut k = lo;
            while k < hi {
                if silent(ci, k) {
                    k += 1;
                    continue;
                }
                // a run starts at k: it goes on until a silence of `gap` windows (or the slot's end)
                let (mut last_sound, mut j) = (k, k);
                while j < hi && j - last_sound < win(p.gap) {
                    if !silent(ci, j) {
                        last_sound = j;
                    }
                    j += 1;
                }
                let (first, last) = (k, last_sound + 1);
                if (last - first) as f64 * spw >= p.min_song {
                    songs.push(Song { slot, channel, first, last, start_secs: first as f64 * spw, secs: (last - first) as f64 * spw });
                }
                k = j;
            }
        }
    }
    Ok(songs)
}

/// The raw sectors of one song: the channel's audio sectors `[first, last)` (with a little silence before, so the decoder's history starts
/// from nothing), as a raw sector stream `decode_audio` reads like any other.
pub fn song_sectors(raw: &[u8], song: &Song) -> Vec<u8> {
    let mut out = Vec::new();
    let mut k = 0usize;
    let lead = song.first.saturating_sub(2);
    for s in raw.as_chunks::<RAW_SECTOR>().0 {
        if s[SUBHEADER + 2] & 0x04 == 0 || s[SUBHEADER + 2] & 0x20 == 0 || s[SUBHEADER + 1] != song.channel {
            continue;
        }
        if k >= lead && k < song.last {
            out.extend_from_slice(s);
        }
        k += 1;
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sector(channel: u8, submode: u8, coding: u8, groups: &[[u8; GROUP]]) -> Vec<u8> {
        let mut s = vec![0u8; RAW_SECTOR];
        s[SUBHEADER + 1] = channel;
        s[SUBHEADER + 2] = submode;
        s[SUBHEADER + 3] = coding;
        s[SUBHEADER + 4 + 1] = channel;
        s[SUBHEADER + 4 + 2] = submode;
        s[SUBHEADER + 4 + 3] = coding;
        for (g, grp) in groups.iter().enumerate() {
            s[DATA + g * GROUP..DATA + (g + 1) * GROUP].copy_from_slice(grp);
        }
        s
    }

    fn group(params: [u8; 8], nibbles: impl Fn(usize, usize) -> u8) -> [u8; GROUP] {
        let mut g = [0u8; GROUP];
        g[..4].copy_from_slice(&params[..4]);
        g[4..8].copy_from_slice(&params[..4]);
        g[8..12].copy_from_slice(&params[4..]);
        g[12..16].copy_from_slice(&params[4..]);
        for w in 0..28 {
            for b in 0..8 {
                let n = nibbles(b, w) & 0x0F;
                let idx = 16 + w * 4 + (b >> 1);
                g[idx] |= if b & 1 == 0 { n } else { n << 4 };
            }
        }
        g
    }

    #[test]
    fn mono_group_decodes_filter_zero_samples_in_block_order() {
        // filter 0, shift 12: a sample is its signed nibble; block b of word w carries the value (b + w) & 7 (positive)
        let g = group([0x0C; 8], |b, w| ((b + w) & 7) as u8);
        let mut raw = sector(3, 0x64, 0x00, &vec![g; GROUPS]); // real-time | form 2 | audio, mono 37.8 kHz 4-bit
        raw.extend(sector(0, 0x62, 0, &[])); // a video sector of another channel is ignored
        let d = decode_audio(&raw, None).unwrap();
        assert_eq!((d.channel, d.rate, d.stereo), (3, 37800, false));
        assert_eq!(d.pcm.len(), 18 * 224);
        assert_eq!(&d.pcm[0..4], &[0, 1, 2, 3]); // block 0, words 0..3
        assert_eq!(d.pcm[28], 1); // block 1 starts at word 0 with (1 + 0)
        assert_eq!(d.pcm[28 * 7 + 27], ((7 + 27) & 7) as i16);
    }

    #[test]
    fn stereo_alternates_blocks_between_the_channels_and_filters_use_the_history() {
        // even blocks left, odd right; shift 12; filter 1 (60/64 of the previous sample): a constant nibble 4 grows 4, 7, 10, ...
        let g = group([0x1C; 8], |b, _| if b & 1 == 0 { 4 } else { 0xC }); // left +4, right -4
        let raw = sector(1, 0x64, 0x01, &[g]);
        let d = decode_audio(&raw, Some(1)).unwrap();
        assert!(d.stereo && d.rate == 37800 && d.pcm.len() == GROUPS * 4 * 28 * 2); // the other 17 groups of the sector are silent
        assert_eq!((d.pcm[0], d.pcm[1]), (4, -4)); // first frame: left 4, right -4
        // second: 4 + (4 * 60 + 32) >> 6 = 4 + 4 = 8
        assert_eq!((d.pcm[2], d.pcm[3]), (8, -8));
        // history carries across blocks: the left channel's block 2 continues from block 0's last sample
        let last_left = d.pcm[(27 * 2) as usize];
        assert!(last_left > 4);
        assert!(d.pcm[(28 * 2) as usize] >= last_left, "block 2 continues the left history, it does not restart");
    }

    #[test]
    fn audio_only_drops_video_and_decodes_the_same() {
        let g = group([0x0C; 8], |b, w| ((b * 3 + w) & 7) as u8);
        let mut raw = Vec::new();
        for i in 0..6 {
            raw.extend(sector(0, 0x62, 0, &[]));                       // video (form 2, bit 0x02): dropped
            raw.extend(sector(1, 0x64, 0x00, &[g]));                   // audio
            if i % 2 == 0 {
                raw.extend(sector(1, 0x08, 0x00, &[]));                // data: dropped
            }
        }
        let slim = audio_only(&raw);
        assert_eq!(slim.len(), 6 * RAW_SECTOR);
        assert_eq!(decode_audio(&slim, None).unwrap(), decode_audio(&raw, None).unwrap());
        assert!(audio_only(&sector(0, 0x62, 0, &[])).is_empty());
        assert!(audio_only(&[1, 2, 3]).is_empty());
    }

    #[test]
    fn survey_picks_the_busiest_channel_and_rates_follow_the_coding_byte() {
        let g = group([0x0C; 8], |_, _| 1);
        let mut raw = Vec::new();
        for _ in 0..3 {
            raw.extend(sector(2, 0x64, 0x05, &[g])); // stereo, 18.9 kHz
        }
        raw.extend(sector(5, 0x64, 0x01, &[g]));
        assert_eq!(survey(&raw), vec![(2, 5, 3), (5, 1, 1)]);
        let d = decode_audio(&raw, None).unwrap();
        assert_eq!((d.channel, d.rate, d.stereo), (2, 18900, true));
        assert!(decode_audio(&raw[..100], None).is_err());
        assert!(decode_audio(&sector(0, 0x62, 0, &[]), None).is_err(), "no audio sectors");
        assert!(decode_audio(&sector(1, 0x64, 0x10, &[g]), None).is_err(), "8-bit audio");
    }

    // A synthetic multi-channel music file: `plan[c]` lists the (first, last) windows of sound per channel; every window is one stereo sector.
    fn music_file(windows: usize, plan: &[&[(usize, usize)]]) -> Vec<u8> {
        let loud = group([0x00; 8], |_, _| 3); // shift 0: every sample is 3 << 12, far above the silence threshold
        let quiet = group([0x0C; 8], |_, _| 0);
        let mut raw = Vec::new();
        for k in 0..windows {
            for (c, runs) in plan.iter().enumerate() {
                let on = runs.iter().any(|&(a, b)| k >= a && k < b);
                raw.extend(sector(c as u8, 0x64, 0x01, &vec![if on { loud } else { quiet }; GROUPS]));
            }
        }
        raw
    }

    fn test_params() -> SplitParams {
        // one window is 2016 / 37800 = 0.0533 s: a gap of 10 windows, songs of 20 or more, slot silences of 8 or more
        SplitParams { silence_peak: 64, gap: 0.5, min_song: 1.0, slot_silence: 0.4, slot_channels: 2, cluster: 0.3 }
    }

    #[test]
    fn songs_are_the_sound_runs_of_each_slot_and_slots_split_songs_that_touch() {
        // slot 0 is windows 0..200, slot 1 is 200..400. Channel 0: one song across the boundary (no silence there) that must split in two.
        // Channels 1 and 2 start their second song together at 200 after a silence (that is what marks the boundary).
        // Channel 1 also has a 5-window dropout (a dip inside a song, shorter than the gap) and a 10-window fragment (too short).
        let raw = music_file(
            400,
            &[
                &[(0, 400)],
                &[(0, 60), (65, 120), (140, 150), (200, 390)],
                &[(10, 100), (200, 380)],
            ],
        );
        let songs = split_songs(&raw, &test_params()).unwrap();
        let got: Vec<(usize, u8, usize, usize)> = songs.iter().map(|s| (s.slot, s.channel, s.first, s.last)).collect();
        assert_eq!(got, vec![(0, 0, 0, 200), (0, 1, 0, 120), (0, 2, 10, 100), (1, 0, 200, 400), (1, 1, 200, 390), (1, 2, 200, 380)]);
        assert!((songs[0].secs - 200.0 * 2016.0 / 37800.0).abs() < 1e-9);
        assert!((songs[2].start_secs - 10.0 * 2016.0 / 37800.0).abs() < 1e-9);
    }

    #[test]
    fn a_song_extracted_by_its_sectors_decodes_like_the_whole_channel_part() {
        let raw = music_file(120, &[&[(0, 50), (70, 120)], &[(0, 120)], &[(0, 120)]]);
        let songs = split_songs(&raw, &SplitParams { slot_channels: 5, ..test_params() }).unwrap();
        let second = songs.iter().find(|s| s.channel == 0 && s.first >= 60).unwrap();
        assert_eq!((second.first, second.last), (70, 120));
        let bytes = song_sectors(&raw, second);
        assert_eq!(bytes.len(), (120 - 68) * RAW_SECTOR, "two sectors of lead-in silence, then the song");
        let d = decode_audio(&bytes, None).unwrap();
        assert_eq!((d.channel, d.stereo, d.rate), (0, true, 37800));
        let whole = decode_audio(&raw, Some(0)).unwrap();
        let per = 2016 * 2;
        assert_eq!(&d.pcm[2 * per..], &whole.pcm[70 * per..]);
    }

    #[test]
    fn a_file_with_no_sound_has_no_songs_and_no_audio_is_an_error() {
        let raw = music_file(60, &[&[], &[]]);
        assert!(split_songs(&raw, &test_params()).unwrap().is_empty());
        assert!(split_songs(&sector(0, 0x62, 0, &[]), &test_params()).is_err());
    }
}
