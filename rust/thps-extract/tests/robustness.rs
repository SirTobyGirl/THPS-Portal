//! Deterministic mutation test: every parser must return Ok/Err on corrupted input, never panic
//! or allocate unboundedly. (Cheap stand-in for a fuzzer; real fuzzing can follow in a later phase.)

use thps_extract::{cdwad, fnt, pre, psx, trg, vab};

struct Lcg(u64);
impl Lcg {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        self.0 >> 33
    }
}

fn mutate(src: &[u8], rng: &mut Lcg) -> Vec<u8> {
    let mut v = src.to_vec();
    match rng.next() % 4 {
        0 => {
            // truncate
            let n = (rng.next() as usize) % (v.len() + 1);
            v.truncate(n);
        }
        1 => {
            // flip a few bytes
            for _ in 0..1 + rng.next() % 4 {
                if !v.is_empty() {
                    let i = rng.next() as usize % v.len();
                    v[i] ^= (rng.next() & 0xFF) as u8;
                }
            }
        }
        2 => {
            // overwrite a u32 with an extreme value
            if v.len() >= 4 {
                let i = rng.next() as usize % (v.len() - 3);
                let val = [0u32, 1, 0x7FFF_FFFF, 0x8000_0000, 0xFFFF_FFFF, 0xFFFF_FFF0][rng.next() as usize % 6];
                v[i..i + 4].copy_from_slice(&val.to_le_bytes());
            }
        }
        _ => {
            // random garbage of similar length
            for b in v.iter_mut() {
                *b = rng.next() as u8;
            }
        }
    }
    v
}

#[test]
fn parsers_never_panic_on_mutated_input() {
    let psx_b = psx::build(2, &[vec![0; 40], vec![1; 28]], &[(psx::PKT_HIER, vec![0; 6]), (psx::PKT_RGBS, vec![7; 12])], &[0; 20]);
    let trg_b = trg::build(&[&[1, 2, 3], &[4, 5], &[6]]);
    let fnt_b = fnt::build(5, 64);
    let vab_b = vab::build(2, &[vec![1; 32], vec![2; 16]]);
    let pre_b = pre::build(&[("a.bmp", b"12345"), ("b.fnt", b"xyz")]);
    let hed_b = cdwad::build_hed(&[("a.psx", 0, 10), ("b.pre", 2048, 99)]);
    let mut rng = Lcg(0xC0FFEE);
    for _ in 0..20_000 {
        let _ = psx::parse(&mutate(&psx_b, &mut rng));
        let _ = trg::parse(&mutate(&trg_b, &mut rng));
        let _ = fnt::parse(&mutate(&fnt_b, &mut rng));
        let _ = pre::parse(&mutate(&pre_b, &mut rng));
        let _ = cdwad::parse_hed(&mutate(&hed_b, &mut rng));
        if let Ok(i) = vab::parse(&mutate(&vab_b, &mut rng)) {
            assert!(i.vag_ranges.len() <= 255);
        }
        let _ = vab::decode_adpcm(&mutate(&vab_b, &mut rng));
    }
}
