//! Full `.TRG` node decoder (clean-room, from the clean-room format spec sections 1-4).
//!
//! Every node is decoded within its span `[node_offsets[i], node_offsets[i+1])`; no read can leave
//! it. Trigger command lists are decoded into [`Cmd`]s. Object scripts are scanned (not executed)
//! into a [`ScriptSummary`] holding what level setup needs (model hash, bouncy type, pulses...).

use crate::trg;
use crate::{fmt_err, Result};

pub const END_LIST: u16 = 0xFFFF;
pub const OP_DONE: u16 = 0x4100;

pub mod cmd {
    pub const SEND_PULSE: u16 = 0x0003;
    pub const SEND_KILL_LOUDLY: u16 = 0x000C;
    pub const SET_VISIBLE: u16 = 0x000D;
    pub const GAP_POLY_HIT: u16 = 0x00C9;
    pub const SET_FOG: u16 = 0x0068;
    pub const SET_FADE: u16 = 0x00C8;
    pub const SET_SKY: u16 = 0x00CA;
    pub const SORT_BIAS_1: u16 = 0x00A6;
    pub const SORT_BIAS_2: u16 = 0x00A9;
    pub const SPOOL_IN: u16 = 0x007E;
    pub const SPOOL_ENV: u16 = 0x0080;
    pub const SET_RESTART: u16 = 0x008C;
    pub const SET_RESTART_2P: u16 = 0x00B2;
    pub const SET_PROP_FILE: u16 = 0x008E;
    pub const SET_GAME_LEVEL: u16 = 0x0093;
    pub const SET_REVERB: u16 = 0x009D;
}

/// One decoded trigger command. `nums` are the raw 16-bit operand words (or one 32-bit value for
/// `u32` operands, or the flattened box coordinates); `strs` are string operands.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Cmd {
    pub op: u16,
    pub nums: Vec<i64>,
    pub strs: Vec<String>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct ScriptSummary {
    /// First `VarModelHash` set before the first `OpDone`.
    pub model_hash: Option<u32>,
    /// `OpDisplayOn` executed before the first `OpDone` (unhides without a model hash).
    pub display_on: bool,
    /// Last `OpSetBouncy` type before the first `OpDone`.
    pub bouncy: Option<u16>,
    /// Pulses its links (`OpPulseLinks`/`OpPulseNode`) before the first `OpDone`.
    pub pulses_links: bool,
    /// The script contains the goal-counter command 0x42C0 (a hit on this node counts toward the 5-target goal).
    pub goal_counter: bool,
    pub sparks: bool,
    pub sets_water_level: bool,
    pub starts_fmv: bool,
    /// Every opcode/variable word seen (whole script, including statements after the first `OpDone`).
    pub opcodes: Vec<u16>,
    /// First opcode the scanner has no operand layout for (the scan stops there).
    pub unknown: Option<u16>,
    /// The scan consumed the node to its end (< 4 bytes of padding left) without an unknown opcode.
    pub clean: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct GlowParams {
    pub clip_dist: u16,
    pub inner_radius: u16,
    pub fringe_radius: u16,
    pub wobble_amp: u16,
    pub inner_rgb: [u8; 3],
    pub fringe_rgb: [u8; 3],
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Node {
    Actor {
        /// 1 = `ActorNode`, 7 = `SeededActorNode`.
        type_id: u16,
        obj_type: u16,
        seed: u16,
        links: Vec<u16>,
        flags: Vec<u8>,
        pos: [i32; 3],
        angles: [i16; 3],
        script: Option<ScriptSummary>,
    },
    Destructible { type_id: u16, links: Vec<u16>, hash: u32 },
    Point { links: Vec<u16>, pos: [i32; 3] },
    AutoExec { two_player: bool, cmds: Vec<Cmd> },
    Pickup { pickup_type: u16, links: Vec<u16>, pos: [i32; 3], spawn_at_start: u16, no_gravity: u16, lifetime: u16, sentinel: u16 },
    Trigger { links: Vec<u16>, hash: u32, cmds: Vec<Cmd> },
    Restart { links: Vec<u16>, pos: [i32; 3], angles: [i16; 3], name: String, cmds: Vec<Cmd> },
    /// `RailPoint` (10) or `RailDef` (11, `def == true`).
    Rail { def: bool, links: Vec<u16>, pos: [i32; 3], angles: [i16; 3], surface: i16, sentinel: u16 },
    /// `TrickTarget` (12) or `GoalTarget` (14, `goal == true`).
    TrickTarget { goal: bool, links: Vec<u16>, hash: u32, sentinel: u16 },
    Camera { links: Vec<u16>, pos: [i32; 3], cam_type: i16, cam_param: i16 },
    /// `GlowLightOn` (500, `on == true`) or `GlowLightOff` (501).
    Glow { on: bool, pos: [i32; 3], params: GlowParams },
    ScriptPoint { links: Vec<u16>, pos: [i32; 3], angles: [i16; 3], script: ScriptSummary },
    CameraPath { links: Vec<u16>, pos: [i32; 3] },
    End,
}

impl Node {
    pub fn type_id(&self) -> u16 {
        match self {
            Node::Actor { type_id, .. } | Node::Destructible { type_id, .. } => *type_id,
            Node::Point { .. } => 3,
            Node::AutoExec { two_player, .. } => if *two_player { 15 } else { 4 },
            Node::Pickup { .. } => 5,
            Node::Trigger { .. } => 6,
            Node::Restart { .. } => 8,
            Node::Rail { def, .. } => if *def { 11 } else { 10 },
            Node::TrickTarget { goal, .. } => if *goal { 14 } else { 12 },
            Node::Camera { .. } => 13,
            Node::Glow { on, .. } => if *on { 500 } else { 501 },
            Node::ScriptPoint { .. } => 1000,
            Node::CameraPath { .. } => 1001,
            Node::End => 255,
        }
    }

    pub fn links(&self) -> &[u16] {
        match self {
            Node::Actor { links, .. }
            | Node::Destructible { links, .. }
            | Node::Point { links, .. }
            | Node::Pickup { links, .. }
            | Node::Trigger { links, .. }
            | Node::Restart { links, .. }
            | Node::Rail { links, .. }
            | Node::TrickTarget { links, .. }
            | Node::Camera { links, .. }
            | Node::ScriptPoint { links, .. }
            | Node::CameraPath { links, .. } => links,
            Node::AutoExec { .. } | Node::Glow { .. } | Node::End => &[],
        }
    }

    pub fn pos(&self) -> Option<[i32; 3]> {
        match self {
            Node::Actor { pos, .. }
            | Node::Point { pos, .. }
            | Node::Pickup { pos, .. }
            | Node::Restart { pos, .. }
            | Node::Rail { pos, .. }
            | Node::Camera { pos, .. }
            | Node::Glow { pos, .. }
            | Node::ScriptPoint { pos, .. }
            | Node::CameraPath { pos, .. } => Some(*pos),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TrgFile {
    pub nodes: Vec<Node>,
    /// Bytes between the end of each node's last decoded field and the next node's offset.
    pub slack: Vec<usize>,
}

// ---------------------------------------------------------------------------------------------
// Bounded cursor

struct Cur<'a> {
    b: &'a [u8],
    p: usize,
    end: usize,
}

impl<'a> Cur<'a> {
    fn need(&self, n: usize) -> Result<()> {
        if self.p + n > self.end {
            return fmt_err(format!("trg: read of {n} bytes at {:#x} overruns node end {:#x}", self.p, self.end));
        }
        Ok(())
    }
    fn align4(&mut self) {
        self.p = (self.p + 3) & !3;
    }
    fn u16(&mut self) -> Result<u16> {
        self.need(2)?;
        let v = u16::from_le_bytes([self.b[self.p], self.b[self.p + 1]]);
        self.p += 2;
        Ok(v)
    }
    fn i16(&mut self) -> Result<i16> {
        Ok(self.u16()? as i16)
    }
    fn peek_u16(&self) -> Option<u16> {
        (self.p + 2 <= self.end).then(|| u16::from_le_bytes([self.b[self.p], self.b[self.p + 1]]))
    }
    fn u8(&mut self) -> Result<u8> {
        self.need(1)?;
        self.p += 1;
        Ok(self.b[self.p - 1])
    }
    fn u32a(&mut self) -> Result<u32> {
        self.align4();
        self.need(4)?;
        let v = u32::from_le_bytes(self.b[self.p..self.p + 4].try_into().unwrap());
        self.p += 4;
        Ok(v)
    }
    fn i32a(&mut self) -> Result<i32> {
        Ok(self.u32a()? as i32)
    }
    fn pos(&mut self) -> Result<[i32; 3]> {
        Ok([self.i32a()?, self.i32a()?, self.i32a()?])
    }
    fn angles(&mut self) -> Result<[i16; 3]> {
        Ok([self.i16()?, self.i16()?, self.i16()?])
    }
    fn links(&mut self) -> Result<Vec<u16>> {
        let n = self.u16()? as usize;
        (0..n).map(|_| self.u16()).collect()
    }
    /// NUL-terminated string, then pad to an even offset.
    fn str_(&mut self) -> Result<String> {
        let start = self.p;
        let nul = self.b[start..self.end]
            .iter()
            .position(|&c| c == 0)
            .ok_or_else(|| crate::Error::Format(format!("trg: unterminated string at {start:#x}")))?;
        let s = String::from_utf8_lossy(&self.b[start..start + nul]).into_owned();
        self.p = start + nul + 1;
        self.p += self.p & 1;
        if self.p > self.end {
            // The pad byte may legitimately be the last byte of a node only if present.
            self.p = self.end;
        }
        Ok(s)
    }
}

// ---------------------------------------------------------------------------------------------
// Trigger command lists

fn read_words(c: &mut Cur, cmd: &mut Cmd, n: usize) -> Result<()> {
    for _ in 0..n {
        cmd.nums.push(c.u16()? as i64);
    }
    Ok(())
}

fn read_boxlist(c: &mut Cur, cmd: &mut Cmd) -> Result<()> {
    loop {
        match c.peek_u16() {
            Some(0x00FF) => {
                c.p += 2;
                return Ok(());
            }
            None => return fmt_err("trg: boxlist missing 0x00FF terminator"),
            _ => {}
        }
        for _ in 0..6 {
            cmd.nums.push(c.i32a()? as i64);
        }
    }
}

fn read_cmd(c: &mut Cur, op: u16) -> Result<Cmd> {
    let mut cmd = Cmd { op, nums: Vec::new(), strs: Vec::new() };
    match op {
        0x0003 | 0x0004 | 0x0005 | 0x000A | 0x000B | 0x000C | 0x0081 | 0x0095 | 0x0098 | 0x009E | 0x00AF | 0x0066
        | 0x0067 | 0x0088 | 0x0089 | 0x00AD
        // THPS4-only commands without operands (ADR-025; widths INFERRED from the nodes that use them).
        | 0x012C | 0x012E => {}
        0x000D | 0x0086 | 0x0094 | 0x0083 | 0x0084 | 0x0093 | 0x0097 | 0x00A3 | 0x00B1 | 0x00AA | 0x0069 | 0x006A
        | 0x008A | 0x0096 | 0x009B | 0x009C | 0x009D | 0x0099 | 0x009A | 0x00A4 | 0x00A5 | 0x00A0 | 0x00A1 | 0x00A8
        | 0x00AC | 0x00A6 | 0x00A9
        // THPS2-only commands, one word each (ADR-023). Names and meanings from the community format notes (ADR-079), checked
        // on the disc: 0x0086 SetInitialPulses (operand 1, or 0xFFFF in every Command node that has it), 0x00CB SetCareerFlag
        // and 0x00CC IfCareerFlag (operands 4 and 5 in the Philadelphia Command nodes, which also hold 0x0095 EndIf).
        | 0x00CB | 0x00CC | 0x00CD | 0x012D => read_words(c, &mut cmd, 1)?,
        0x00AE | 0x008B | 0x0082 | 0x0087 | 0x008F | 0x0090..=0x0092 | 0x00A7 => read_words(c, &mut cmd, 2)?,
        0x0068 => read_words(c, &mut cmd, 3)?,
        // 0x00C8 SetFadeColor and 0x00CA SetSkyColor: a colour as two words, high word first (checked: Marseille's fade 0x5B4363 and
        // sky 0x564152 are exactly the values the viewer applies), then 0x00AB BackgroundCreate below.
        0x00C8 | 0x00CA => {
            let hi = c.u16()? as i64;
            let lo = c.u16()? as i64;
            cmd.nums.push((hi << 16) + lo);
        }
        0x007E | 0x007F | 0x0080 | 0x008C | 0x00B0 | 0x00B2 | 0x008E | 0x0077 | 0x00A2 | 0x009F => cmd.strs.push(c.str_()?),
        0x0002 => loop {
            if c.p >= c.end {
                return fmt_err("trg: strlist overruns node");
            }
            if c.b[c.p] == 0 {
                c.need(2)?;
                c.p += 2;
                break;
            }
            cmd.strs.push(c.str_()?);
        },
        0x0085 => read_boxlist(c, &mut cmd)?,
        0x008D => {
            read_words(c, &mut cmd, 2)?;
            read_boxlist(c, &mut cmd)?;
        }
        // 0x00AB BackgroundCreate: the sky model's checksum (a u32) and three words that are 0 in every file (INFERRED: angles).
        0x00AB => {
            cmd.nums.push(c.u32a()? as i64);
            read_words(c, &mut cmd, 3)?;
        }
        0x00C9 => {
            cmd.nums.push(c.u32a()? as i64);
            read_words(c, &mut cmd, 1)?;
        }
        _ => return fmt_err(format!("trg: unknown trigger command {op:#06x} at {:#x}", c.p - 2)),
    }
    Ok(cmd)
}

fn read_cmd_list(c: &mut Cur) -> Result<Vec<Cmd>> {
    let mut v = Vec::new();
    loop {
        let op = c.u16()?;
        if op == END_LIST {
            return Ok(v);
        }
        v.push(read_cmd(c, op)?);
    }
}

// ---------------------------------------------------------------------------------------------
// Object scripts

struct ScriptScan<'a, 'b> {
    c: &'b mut Cur<'a>,
    sum: ScriptSummary,
    done_seen: bool,
}

impl ScriptScan<'_, '_> {
    fn unk(&mut self, w: u16) -> Result<()> {
        self.sum.unknown.get_or_insert(w);
        fmt_err(format!("trg: unknown script word {w:#06x}"))
    }

    /// Variable `Get` operands (the word `w` has bit 0x2000 set).
    fn get_operands(&mut self, w: u16) -> Result<()> {
        match w {
            0x2120 | 0x2129 => {
                self.c.u16()?;
            }
            0x212B => self.v16()?,
            _ => {}
        }
        Ok(())
    }

    /// `v16`: variable-or-literal.
    fn v16(&mut self) -> Result<()> {
        let w = self.c.u16()?;
        if w & 0x2000 != 0 {
            self.get_operands(w)?;
        }
        Ok(())
    }

    /// `sv16`: like `v16` but negative literals (bit 15) are literals.
    fn sv16(&mut self) -> Result<()> {
        let w = self.c.u16()?;
        if w & 0x8000 == 0 && w & 0x2000 != 0 {
            self.get_operands(w)?;
        }
        Ok(())
    }

    fn words(&mut self, n: usize) -> Result<()> {
        for _ in 0..n {
            self.c.u16()?;
        }
        Ok(())
    }

    fn set_variable(&mut self, w: u16) -> Result<()> {
        match w {
            0x2100 | 0x2101 | 0x2114 | 0x2115 | 0x2121 | 0x2122 | 0x2123 | 0x2124 | 0x212C | 0x212D | 0x212E | 0x2131 => self.words(1),
            0x2120 => {
                self.c.u16()?;
                self.sv16()
            }
            0x2125 => self.words(2),
            0x2127 | 0x2128 | 0x2134 | 0x2137 => {
                for _ in 0..3 {
                    self.sv16()?;
                }
                Ok(())
            }
            0x212F => {
                let h = self.c.u32a()?;
                if !self.done_seen && self.sum.model_hash.is_none() {
                    self.sum.model_hash = Some(h);
                }
                Ok(())
            }
            0x2135 => self.c.u32a().map(|_| ()),
            0x2140..=0x2142 => self.sv16(),
            _ => self.unk(w),
        }
    }

    fn op(&mut self, w: u16) -> Result<()> {
        let live = !self.done_seen;
        match w {
            OP_DONE => {
                self.done_seen = true;
                Ok(())
            }
            0x4105 | 0x4107 | 0x4120 | 0x4180 | 0x4240 | 0x4281 | 0x4300 | 0x4203 | 0x4204 | 0x4205 | 0x4226 | 0x4301
            | 0x4506 | 0x4509 | 0x42A3 | 0x4295 | 0x429D | 0x429F => {
                if w == 0x4203 && live {
                    self.sum.display_on = true;
                }
                Ok(())
            }
            0x4294 => {
                self.sum.starts_fmv |= live;
                Ok(())
            }
            0x429E => {
                self.sum.sets_water_level |= live;
                Ok(())
            }
            0x4101 | 0x4102 | 0x4104 | 0x4115 | 0x4116 | 0x4202 | 0x4227 | 0x4303 | 0x4305 | 0x4507 | 0x4296 | 0x4297
            | 0x4299 | 0x42A2 | 0x4700 | 0x4290 | 0x4291 => self.words(1),
            0x42C0 => {
                // The 5-target goal counter (career spec 2): the operand is ignored, every hit counts one.
                self.sum.goal_counter |= live;
                self.words(1)
            }
            0x4292 => {
                self.sum.sparks |= live;
                self.words(1)
            }
            0x4309 => {
                let t = self.c.u16()?;
                if live {
                    self.sum.bouncy = Some(t);
                }
                Ok(())
            }
            0x4201 | 0x4304 | 0x4306 | 0x4307 | 0x4308 | 0x4508 => self.words(2),
            0x4302 => self.words(3),
            0x4106 | 0x4221 | 0x4280 | 0x4298 | 0x42B1 | 0x42B3 => self.v16(),
            0x42B2 | 0x42B4 => {
                self.sum.pulses_links |= live;
                self.v16()
            }
            0x4503 => self.sv16(),
            0x4112..=0x4114 => {
                self.v16()?;
                self.v16()
            }
            0x4110 | 0x4111 => {
                let var = self.c.u16()?;
                self.get_operands(var)?;
                self.v16()
            }
            0x4200 | 0x42B0 => self.c.str_().map(|_| ()),
            0x4220 | 0x4222 => {
                for _ in 0..3 {
                    self.c.i32a()?;
                }
                Ok(())
            }
            0x4293 => self.c.u32a().map(|_| ()),
            0x429C => self.words(5),
            0x42A0 => {
                self.v16()?;
                self.words(3)
            }
            0x429B | 0x42A1 => self.words(6),
            0x4504 => self.words(10),
            0x429A | 0x42A6 => {
                if w == 0x429A {
                    self.v16()?;
                }
                let kind = self.c.u16()?;
                if kind == 2 {
                    self.sv16()?;
                    self.words(2)?;
                }
                Ok(())
            }
            _ => self.unk(w),
        }
    }
}

fn scan_script(c: &mut Cur) -> ScriptSummary {
    let start_end = c.end;
    let mut s = ScriptScan { c, sum: ScriptSummary::default(), done_seen: false };
    let mut failed = false;
    while s.c.p + 2 <= start_end {
        let w = match s.c.u16() {
            Ok(w) => w,
            Err(_) => {
                failed = true;
                break;
            }
        };
        let r = if w & 0x4000 != 0 {
            s.sum.opcodes.push(w);
            s.op(w)
        } else if w & 0x2000 != 0 {
            s.sum.opcodes.push(w);
            s.set_variable(w)
        } else {
            Ok(())
        };
        if r.is_err() {
            failed = true;
            break;
        }
    }
    // A script may legitimately end without OpDone (an endless OpGotoBreak loop).
    s.sum.clean = !failed && start_end - s.c.p < 4;
    s.sum
}

// ---------------------------------------------------------------------------------------------

fn decode_node(b: &[u8], start: usize, end: usize) -> Result<(Node, usize)> {
    let mut c = Cur { b, p: start, end };
    let t = c.u16()?;
    let node = match t {
        1 | 7 => {
            let obj_type = c.u16()?;
            let seed = c.u16()?;
            let links = c.links()?;
            let mut flags = Vec::new();
            loop {
                let f = c.u8()?;
                if f == 0xFF {
                    break;
                }
                flags.push(f);
            }
            let pos = c.pos()?;
            let angles = c.angles()?;
            // Disc-vs-spec: vehicles (213..216) carry a trailing script too ([0x0000, OpDone]).
            let script = Some(scan_script(&mut c));
            Node::Actor { type_id: t, obj_type, seed, links, flags, pos, angles, script }
        }
        2 | 9 => {
            let links = c.links()?;
            Node::Destructible { type_id: t, links, hash: c.u32a()? }
        }
        3 => {
            let links = c.links()?;
            Node::Point { links, pos: c.pos()? }
        }
        4 | 15 => Node::AutoExec { two_player: t == 15, cmds: read_cmd_list(&mut c)? },
        5 => {
            let pickup_type = c.u16()?;
            let links = c.links()?;
            let pos = c.pos()?;
            let spawn_at_start = c.u16()?;
            let no_gravity = c.u16()?;
            // Compact THPS2 layout: one 0xFFFF word where THPS1 has lifetime + sentinel (both 0xFFFF
            // there), so the lifetime is taken to be the sentinel (INFERRED, ADR-023).
            let (lifetime, sentinel) = if c.end - c.p >= 4 {
                (c.u16()?, c.u16()?)
            } else {
                let s = c.u16()?;
                (s, s)
            };
            Node::Pickup { pickup_type, links, pos, spawn_at_start, no_gravity, lifetime, sentinel }
        }
        6 => {
            let links = c.links()?;
            let hash = c.u32a()?;
            Node::Trigger { links, hash, cmds: read_cmd_list(&mut c)? }
        }
        8 => {
            let links = c.links()?;
            let pos = c.pos()?;
            let angles = c.angles()?;
            let name = c.str_()?;
            Node::Restart { links, pos, angles, name, cmds: read_cmd_list(&mut c)? }
        }
        10 | 11 => {
            let links = c.links()?;
            let pos = c.pos()?;
            // THPS1-era layout: angles, surface, sentinel (10 bytes after the position). Later THPS2
            // levels use a compact layout with only the surface (2 bytes); the span decides (ADR-023).
            if c.end - c.p >= 10 {
                let angles = c.angles()?;
                Node::Rail { def: t == 11, links, pos, angles, surface: c.i16()?, sentinel: c.u16()? }
            } else {
                Node::Rail { def: t == 11, links, pos, angles: [0; 3], surface: c.i16()?, sentinel: 0 }
            }
        }
        12 | 14 => {
            let links = c.links()?;
            let hash = c.u32a()?;
            // The sentinel word is absent from the compact THPS2 layout (ADR-023).
            let sentinel = if c.end - c.p >= 2 { c.u16()? } else { 0 };
            Node::TrickTarget { goal: t == 14, links, hash, sentinel }
        }
        13 => {
            let links = c.links()?;
            let pos = c.pos()?;
            Node::Camera { links, pos, cam_type: c.i16()?, cam_param: c.i16()? }
        }
        500 | 501 => {
            let pos = c.pos()?;
            let mut w = [0u16; 10];
            for x in &mut w {
                *x = c.u16()?;
            }
            let lo = |v: u16| (v & 0xFF) as u8;
            Node::Glow {
                on: t == 500,
                pos,
                params: GlowParams {
                    clip_dist: w[0],
                    inner_radius: w[1],
                    fringe_radius: w[2],
                    wobble_amp: w[3],
                    inner_rgb: [lo(w[4]), lo(w[5]), lo(w[6])],
                    fringe_rgb: [lo(w[7]), lo(w[8]), lo(w[9])],
                },
            }
        }
        1000 => {
            let links = c.links()?;
            let pos = c.pos()?;
            let angles = c.angles()?;
            Node::ScriptPoint { links, pos, angles, script: scan_script(&mut c) }
        }
        1001 => {
            let links = c.links()?;
            Node::CameraPath { links, pos: c.pos()? }
        }
        255 => Node::End,
        _ => return fmt_err(format!("trg: unknown node type {t} at {start:#x}")),
    };
    // Script-bearing nodes consume the whole span by construction; report slack for the rest.
    let used = if matches!(&node, Node::Actor { script: Some(_), .. } | Node::ScriptPoint { .. }) { end } else { c.p };
    Ok((node, end - used))
}

/// Decodes every node of a `.TRG` file.
pub fn decode(b: &[u8]) -> Result<TrgFile> {
    let info = trg::parse(b)?;
    let n = info.node_offsets.len();
    let mut nodes = Vec::with_capacity(n);
    let mut slack = Vec::with_capacity(n);
    for i in 0..n {
        let start = info.node_offsets[i] as usize;
        let end = if i + 1 < n { info.node_offsets[i + 1] as usize } else { b.len() };
        let (node, s) = decode_node(b, start, end).map_err(|e| crate::Error::Format(format!("node {i}: {e}")))?;
        nodes.push(node);
        slack.push(s);
    }
    for (i, node) in nodes.iter().enumerate() {
        if let Some(&bad) = node.links().iter().find(|&&l| l as usize >= n) {
            return fmt_err(format!("trg: node {i} links to {bad} (node_count {n})"));
        }
    }
    Ok(TrgFile { nodes, slack })
}

// ---------------------------------------------------------------------------------------------
// Synthetic builder (tests and fixtures)

/// Little helper to hand-assemble node bodies at a known file offset.
#[derive(Default)]
pub struct NodeWriter {
    pub bytes: Vec<u8>,
    /// Absolute file offset of `bytes[0]` (alignment is relative to file byte 0).
    pub base: usize,
}

impl NodeWriter {
    pub fn at(base: usize) -> Self {
        Self { bytes: Vec::new(), base }
    }
    fn here(&self) -> usize {
        self.base + self.bytes.len()
    }
    pub fn u16(&mut self, v: u16) -> &mut Self {
        self.bytes.extend_from_slice(&v.to_le_bytes());
        self
    }
    pub fn u8(&mut self, v: u8) -> &mut Self {
        self.bytes.push(v);
        self
    }
    pub fn align4(&mut self) -> &mut Self {
        while !self.here().is_multiple_of(4) {
            self.bytes.push(0);
        }
        self
    }
    pub fn i32a(&mut self, v: i32) -> &mut Self {
        self.align4();
        self.bytes.extend_from_slice(&v.to_le_bytes());
        self
    }
    #[cfg(test)]
    pub fn u32a_for_test(&mut self, v: u32) -> &mut Self {
        self.i32a(v as i32)
    }
    pub fn pos(&mut self, p: [i32; 3]) -> &mut Self {
        for v in p {
            self.i32a(v);
        }
        self
    }
    pub fn links(&mut self, l: &[u16]) -> &mut Self {
        self.u16(l.len() as u16);
        for &x in l {
            self.u16(x);
        }
        self
    }
    pub fn string(&mut self, s: &str) -> &mut Self {
        self.bytes.extend_from_slice(s.as_bytes());
        self.bytes.push(0);
        if !self.here().is_multiple_of(2) {
            self.bytes.push(0);
        }
        self
    }
}

/// Assembles a `.TRG` from closures that write each node given its absolute file offset.
pub fn build_file(nodes: &[&dyn Fn(&mut NodeWriter)]) -> Vec<u8> {
    let table_end = 12 + nodes.len() * 4;
    let mut bodies: Vec<Vec<u8>> = Vec::new();
    let mut off = table_end;
    let mut offsets = Vec::new();
    for f in nodes {
        let mut w = NodeWriter::at(off);
        f(&mut w);
        if !w.bytes.len().is_multiple_of(2) {
            w.bytes.push(0);
        }
        offsets.push(off);
        off += w.bytes.len();
        bodies.push(w.bytes);
    }
    let mut v = b"_TRG".to_vec();
    v.extend_from_slice(&2u32.to_le_bytes());
    v.extend_from_slice(&(nodes.len() as u16).to_le_bytes());
    v.extend_from_slice(&0u16.to_le_bytes());
    for o in offsets {
        v.extend_from_slice(&(o as u32).to_le_bytes());
    }
    for b in bodies {
        v.extend_from_slice(&b);
    }
    v
}

/// Synthetic Warehouse-shaped file (no game data): autoexec, restart -> hub -> prop + rail chain,
/// pickup, end. The prop uses `model_hash`; the prop library is named `prop_file`.
pub fn build_synthetic(prop_file: &str, model_hash: u32) -> Vec<u8> {
    build_file(&[
        // 0: AutoExec1P: SetRestart "Start", SpoolIn "Lib_O", SetPropFile "Lib_O"
        &|w| {
            w.u16(4);
            w.u16(0x008C).string("Start");
            w.u16(0x007E).string(prop_file);
            w.u16(0x008E).string(prop_file);
            w.u16(END_LIST);
        },
        // 1: Restart "Start" at (100,-50,200), yaw 2049; fog 10,20000,512; sky; pulse -> 2
        &|w| {
            w.u16(8).links(&[2]).pos([100, -50, 200]);
            w.u16(0).u16(2049).u16(0).string("Start");
            w.u16(0x0068).u16(10).u16(20000).u16(512);
            w.u16(0x00CA).u16(0x00FF).u16(0x8040);
            w.u16(0x00A6).u16(512).u16(0x00A9).u16(1000);
            w.u16(0x0003).u16(END_LIST);
        },
        // 2: Actor 203 hub (script: OpPulseLinks VarMyNode) -> 3, 4, 6
        &|w| {
            w.u16(1).u16(203).u16(0).links(&[3, 4, 6]).u8(1).u8(2).u8(0xFF);
            w.pos([0, 0, 0]);
            w.u16(0).u16(0).u16(0);
            w.u16(0x42B2).u16(0x212A).u16(OP_DONE);
        },
        // 3: Actor 402 prop: VarModelHash 0xAABBCCDD; SetBouncy 5; Done
        &|w| {
            w.u16(1).u16(402).u16(0).links(&[]).u8(0xFF);
            w.pos([10, -20, 30]);
            w.u16(0).u16(1024).u16(0);
            w.u16(0x212F).i32a(model_hash as i32);
            w.u16(0x4309).u16(5).u16(OP_DONE);
        },
        // 4: RailDef (links: 5 rail, 7 trick target), surface 1
        &|w| {
            w.u16(11).links(&[5, 7]).pos([0, 0, 0]);
            w.u16(0).u16(0).u16(0).u16(1).u16(0xFFFF);
        },
        // 5: RailPoint -> 6
        &|w| {
            w.u16(10).links(&[6]).pos([100, 0, 0]);
            w.u16(0).u16(0).u16(0).u16(0).u16(0xFFFF);
        },
        // 6: RailPoint end
        &|w| {
            w.u16(10).links(&[]).pos([100, 0, 100]);
            w.u16(0).u16(0).u16(0).u16(0).u16(0xFFFF);
        },
        // 7: TrickTarget
        &|w| {
            w.u16(12).links(&[]);
            w.align4().bytes.extend_from_slice(&0x1234_5678u32.to_le_bytes());
            w.u16(0xFFFF);
        },
        // 8: Pickup 'S' spawn_at_start
        &|w| {
            w.u16(5).u16(5).links(&[]).pos([1, 2, 3]);
            w.u16(1).u16(1).u16(0xFFFF).u16(0xFFFF);
        },
        // 9: End
        &|w| {
            w.u16(255);
        },
    ])
}


#[cfg(test)]
mod tests {
    use super::*;

    pub fn sample() -> Vec<u8> {
        build_synthetic("Lib_O", 0xAABB_CCDD)
    }

    #[test]
    fn decodes_every_node_kind_and_alignment() {
        let b = sample();
        let f = decode(&b).unwrap();
        assert_eq!(f.nodes.len(), 10);
        match &f.nodes[1] {
            Node::Restart { name, pos, angles, cmds, links } => {
                assert_eq!((name.as_str(), *pos, angles[1], links.as_slice()), ("Start", [100, -50, 200], 2049, &[2u16][..]));
                assert_eq!(cmds[0], Cmd { op: 0x68, nums: vec![10, 20000, 512], strs: vec![] });
                assert_eq!(cmds[1].nums, vec![0x00FF_8040]);
                assert_eq!(cmds.last().unwrap().op, cmd::SEND_PULSE);
            }
            n => panic!("{n:?}"),
        }
        match &f.nodes[3] {
            Node::Actor { obj_type: 402, pos, angles, script: Some(s), .. } => {
                assert_eq!((*pos, angles[1]), ([10, -20, 30], 1024));
                assert_eq!((s.model_hash, s.bouncy, s.unknown, s.clean), (Some(0xAABB_CCDD), Some(5), None, true));
            }
            n => panic!("{n:?}"),
        }
        match &f.nodes[2] {
            Node::Actor { script: Some(s), flags, .. } => {
                assert!(s.pulses_links && s.clean);
                assert_eq!(flags, &vec![1, 2]);
            }
            n => panic!("{n:?}"),
        }
        assert!(matches!(&f.nodes[4], Node::Rail { def: true, surface: 1, .. }));
        assert!(matches!(&f.nodes[7], Node::TrickTarget { hash: 0x1234_5678, goal: false, .. }));
        assert!(matches!(&f.nodes[8], Node::Pickup { pickup_type: 5, spawn_at_start: 1, .. }));
        assert_eq!(f.nodes[9], Node::End);
        assert!(f.slack.iter().all(|&s| s < 4), "{:?}", f.slack);
    }

    /// Compact THPS2 layouts (ADR-023): rail without angles/sentinel, trick target and pickup without
    /// the trailing word, plus the THPS2-only commands.
    #[test]
    fn decodes_compact_thps2_layouts() {
        let b = build_file(&[
            &|w| {
                w.u16(10).links(&[1]).pos([2040, -553, -887]);
                w.u16(2);
            },
            &|w| {
                w.u16(12).links(&[0]);
                w.u32a_for_test(0x6065_9ef4);
            },
            &|w| {
                w.u16(5).u16(0x21).links(&[]).pos([36763, -595, 6245]);
                w.u16(0).u16(1).u16(0xFFFF);
            },
            &|w| {
                w.u16(6).links(&[]);
                w.u32a_for_test(0);
                w.u16(0x00CB).u16(4).u16(0x00CC).u16(5).u16(0x00CD).u16(7).u16(0x012C).u16(0x012D).u16(9).u16(0x012E).u16(0x0003).u16(END_LIST);
            },
            &|w| {
                w.u16(255);
            },
        ]);
        let f = decode(&b).unwrap();
        assert!(matches!(&f.nodes[0], Node::Rail { def: false, links, pos: [2040, -553, -887], angles: [0, 0, 0], surface: 2, sentinel: 0 } if links == &[1]));
        assert!(matches!(&f.nodes[1], Node::TrickTarget { goal: false, hash: 0x6065_9ef4, sentinel: 0, .. }));
        assert!(matches!(&f.nodes[2], Node::Pickup { pickup_type: 0x21, spawn_at_start: 0, no_gravity: 1, lifetime: 0xFFFF, sentinel: 0xFFFF, .. }));
        match &f.nodes[3] {
            Node::Trigger { cmds, .. } => {
                assert_eq!(cmds.iter().map(|c| (c.op, c.nums.clone())).collect::<Vec<_>>(), vec![(0xCB, vec![4]), (0xCC, vec![5]), (0xCD, vec![7]), (0x12C, vec![]), (0x12D, vec![9]), (0x12E, vec![]), (3, vec![])]);
            }
            n => panic!("{n:?}"),
        }
    }

    #[test]
    fn truncations_and_garbage_never_panic() {
        let b = sample();
        for n in 0..b.len() {
            let _ = decode(&b[..n]);
        }
        let mut c = b.clone();
        for i in 12 + 40..c.len() {
            let keep = c[i];
            c[i] = 0xF7;
            let _ = decode(&c);
            c[i] = keep;
        }
    }

    #[test]
    fn rejects_out_of_range_link_and_unknown_node() {
        let b = build_file(&[&|w| {
            w.u16(3).links(&[9]).pos([0, 0, 0]);
        }, &|w| {
            w.u16(255);
        }]);
        assert!(decode(&b).is_err());
        let b = build_file(&[&|w| {
            w.u16(77);
        }]);
        assert!(decode(&b).is_err());
    }

    #[test]
    fn unknown_command_is_an_error_unknown_script_op_is_flagged() {
        let b = build_file(&[&|w| {
            w.u16(4).u16(0x7777).u16(END_LIST);
        }]);
        assert!(decode(&b).is_err());
        let b = build_file(&[&|w| {
            w.u16(1).u16(203).u16(0).links(&[]).u8(0xFF).pos([0; 3]);
            w.u16(0).u16(0).u16(0).u16(0x4FFF).u16(OP_DONE);
        }]);
        let f = decode(&b).unwrap();
        match &f.nodes[0] {
            Node::Actor { script: Some(s), .. } => assert_eq!((s.unknown, s.clean), (Some(0x4FFF), false)),
            n => panic!("{n:?}"),
        }
    }
}

