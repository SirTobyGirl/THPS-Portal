//! Level start-up resolution from a decoded `.TRG` (spec section 5): runs the `AutoExec` list,
//! picks the restart node, applies its environment commands and propagates the start-up pulse
//! to find which props, pickups, rails and lights exist when play begins.
//!
//! Nothing here simulates gameplay; object scripts are only scanned (see `trgnode`).

use crate::trgnode::{cmd, Cmd, GlowParams, Node, TrgFile};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Environment {
    pub fog_near: u16,
    pub fog_range: u16,
    pub fog_shift: i16,
    /// bit 31 set = fade-to-colour off; otherwise `0x00BBGGRR` (+ bit 25 = subtractive).
    pub fade_color: u32,
    /// `0xFFFF_FFFF` = no background clear; otherwise `0x00RRGGBB`.
    pub sky_color: u32,
    pub sort_bias_1: i16,
    pub sort_bias_2: i16,
    pub reverb: u16,
}

impl Default for Environment {
    /// Engine defaults before any level command (spec 5.1 / 5.2).
    fn default() -> Self {
        Self {
            fog_near: 6000,
            fog_range: 2048,
            fog_shift: fog_shift(2048),
            fade_color: 0x8000_0000,
            sky_color: 0,
            sort_bias_1: 0,
            sort_bias_2: 0,
            reverb: 0,
        }
    }
}

/// `log2(4096 / range)` by the spec's loop (positive when range < 4096).
pub fn fog_shift(range: u16) -> i16 {
    let mut r = range as i32;
    if r == 0 {
        return 0;
    }
    let mut s = 0i16;
    while r < 4096 {
        r <<= 1;
        s += 1;
    }
    while r > 4096 {
        r >>= 1;
        s -= 1;
    }
    s
}

impl Environment {
    pub fn apply(&mut self, c: &Cmd) {
        let w = |i: usize| c.nums.get(i).copied().unwrap_or(0);
        match c.op {
            cmd::SET_FOG => {
                self.fog_near = w(1) as u16;
                self.fog_range = w(2) as u16;
                self.fog_shift = fog_shift(self.fog_range);
            }
            cmd::SET_FADE => self.fade_color = w(0) as u32,
            cmd::SET_SKY => self.sky_color = w(0) as u32,
            cmd::SORT_BIAS_1 => self.sort_bias_1 = w(0) as i16,
            cmd::SORT_BIAS_2 => self.sort_bias_2 = w(0) as i16,
            cmd::SET_REVERB => self.reverb = w(0) as u16,
            _ => {}
        }
    }

    /// `fog_max` (also the far clip plane in the original).
    pub fn fog_far(&self) -> u32 {
        self.fog_near as u32 + self.fog_range as u32
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct Start {
    pub node: u32,
    pub name: String,
    /// Integer world units, PS1 space (+Y down).
    pub pos: [i32; 3],
    /// Raw angles from the node.
    pub angles: [i16; 3],
    /// `AdjustStartFacing`: `(angles.yaw + 0x800) & 0xFFF` (4096 = 360 degrees).
    pub facing_yaw: u16,
    /// Unit facing vector in the XZ plane (`front = (-sin, -cos)`), identical in PS1 and Y-up space.
    pub front_xz: [f32; 2],
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PropInstance {
    pub node: u32,
    pub model_hash: u32,
    pub pos: [i32; 3],
    pub angles: [i16; 3],
    pub bouncy: u16,
    /// Created by a trigger region later, not by the start-up pulse (ADR-079): drawn hidden and non-solid until the region fires.
    pub pending: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PickupInstance {
    pub node: u32,
    pub pickup_type: u16,
    pub pos: [i32; 3],
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RailChain {
    pub start_node: u32,
    /// 0 concrete, 1 metal, 2 wood (start node only; -1 clamps to 0).
    pub surface: u8,
    pub points: Vec<[i32; 3]>,
    /// Linked `TrickTarget`/`GoalTarget` node of a `RailDef`.
    pub trick_target: Option<u32>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct GlowInstance {
    pub node: u32,
    pub pos: [i32; 3],
    pub params: GlowParams,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum EmitterKind {
    Spark,
    WaterLevel,
    TvMonitor,
}

/// Script-agent driven effect anchored at a node position.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Emitter {
    pub node: u32,
    pub kind: EmitterKind,
    pub pos: [i32; 3],
}

/// A `CameraPoint` node (registered for every such node at load, in node order).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct CameraPointInstance {
    pub node: u32,
    pub pos: [i32; 3],
    pub cam_type: i16,
    pub cam_param: i16,
}

#[derive(Debug, Clone, Default)]
pub struct LevelSetup {
    pub spool_in: Vec<String>,
    pub spool_env: Vec<String>,
    pub prop_file: Option<String>,
    pub game_level: Option<u16>,
    pub start: Option<Start>,
    pub env: Environment,
    pub props: Vec<PropInstance>,
    /// Spawned `PlatformProp` nodes that never become visible (no model hash / display-on).
    pub hidden_props: u32,
    pub pickups: Vec<PickupInstance>,
    pub rails: Vec<RailChain>,
    pub glows: Vec<GlowInstance>,
    pub emitters: Vec<Emitter>,
    /// Every `CameraPoint` node, in node order (the original registers up to 70 of them).
    pub camera_points: Vec<CameraPointInstance>,
    /// Number of nodes that were instantiated (created at start or pulsed), by node index.
    pub spawned: Vec<bool>,
    /// Model checksums hidden by the start-up pulse (`SET_VISIBLE 0` on linked static objects). Hidden
    /// objects are neither drawn nor collidable until a trigger shows them again (1P: flag bits 0x41).
    pub hidden_models: Vec<u32>,
    /// Visibility commands of trigger regions: crossing a region whose model checksum is `trigger_hash`
    /// shows (`vis` 1) or hides (0) the static object with checksum `target_hash` (1P bits 0x41).
    pub trigger_vis: Vec<TriggerVis>,
    /// `SEND_KILL_LOUDLY` of trigger regions: shatters the linked glass pane (`target_hash`, a static
    /// object checksum) or bounces the linked dynamic prop (`target_node`, `u32::MAX` when none).
    pub trigger_kills: Vec<TriggerKill>,
    /// `GAP_POLY_HIT` of trigger regions: the polygon with checksum `trigger_hash` arms the gap
    /// `gap_id` that completes at the polygon `target_hash` (0 = this polygon only completes gaps).
    pub gap_polys: Vec<GapPoly>,
    /// Pickups the start-up pulse does not reach but a trigger region's `SEND_PULSE` chain does (ADR-079): crossing the region
    /// whose model checksum is `trigger_hash` creates them.
    pub trigger_spawns: Vec<TriggerSpawn>,
    /// Platform props (object type 402 with a model) the start-up pulse does not reach but a trigger region's pulse chain does.
    pub trigger_props: Vec<TriggerProp>,
    /// Goal targets (career spec 2): type 203 actors whose script carries the goal-counter command 0x42C0 (the Warehouse's boxes).
    pub goal_targets: Vec<GoalTarget>,
    /// Goal objects (node type 14): the model checksums of objects the skater must do a trick on.
    pub goal_objects: Vec<u32>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TriggerKill {
    pub trigger_hash: u32,
    pub target_hash: u32,
    pub target_node: u32,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct GoalTarget {
    pub node: u32,
    pub pos: [i32; 3],
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TriggerSpawn {
    pub trigger_hash: u32,
    pub node: u32,
    pub pickup_type: u16,
    pub pos: [i32; 3],
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TriggerProp {
    pub trigger_hash: u32,
    pub node: u32,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct GapPoly {
    pub trigger_hash: u32,
    pub target_hash: u32,
    pub gap_id: u16,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TriggerVis {
    pub trigger_hash: u32,
    pub vis: u16,
    pub target_hash: u32,
}

pub fn adjust_start_facing(yaw: i16) -> (u16, [f32; 2]) {
    let eff = ((yaw as u16).wrapping_add(0x800)) & 0xFFF;
    let a = eff as f32 * std::f32::consts::TAU / 4096.0;
    (eff, [-a.sin(), -a.cos()])
}

fn find_restart(f: &TrgFile, name: &str) -> Option<usize> {
    f.nodes
        .iter()
        .position(|n| matches!(n, Node::Restart { name: nm, .. } if nm.eq_ignore_ascii_case(name)))
}

struct Pulser<'a> {
    f: &'a TrgFile,
    seen: Vec<bool>,
    /// Node indices in the order they were first pulsed.
    order: Vec<usize>,
}

impl Pulser<'_> {
    fn pulse(&mut self, i: usize) {
        if self.seen[i] {
            return;
        }
        self.seen[i] = true;
        self.order.push(i);
        let node = &self.f.nodes[i];
        let follow = match node {
            Node::Point { .. } => true,
            Node::Trigger { cmds, .. } => cmds.iter().any(|c| c.op == cmd::SEND_PULSE),
            Node::Actor { script: Some(s), .. } => s.pulses_links,
            _ => false,
        };
        if follow {
            for &l in node.links() {
                self.pulse(l as usize);
            }
        }
    }
}

/// Resolves what exists at the start of play for the 1-player start (`restart_name` overrides the
/// restart picked by the `AutoExec` list).
pub fn build_setup(f: &TrgFile, restart_name: Option<&str>) -> LevelSetup {
    let mut s = LevelSetup { spawned: vec![false; f.nodes.len()], ..Default::default() };
    let mut restart = restart_name.map(str::to_owned);

    // AutoExec (1P): every AutoExec1P in node order.
    for n in &f.nodes {
        let Node::AutoExec { two_player: false, cmds } = n else { continue };
        for c in cmds {
            let first = c.strs.first().cloned();
            match c.op {
                cmd::SET_RESTART if restart.is_none() => restart = first,
                cmd::SPOOL_IN => s.spool_in.extend(first),
                cmd::SPOOL_ENV => s.spool_env.extend(first),
                cmd::SET_PROP_FILE => s.prop_file = first,
                cmd::SET_GAME_LEVEL => s.game_level = c.nums.first().map(|&v| v as u16),
                _ => s.env.apply(c),
            }
        }
    }

    for (i, n) in f.nodes.iter().enumerate() {
        if let Node::Camera { pos, cam_type, cam_param, .. } = n {
            s.camera_points.push(CameraPointInstance { node: i as u32, pos: *pos, cam_type: *cam_type, cam_param: *cam_param });
        }
    }

    let mut pulser = Pulser { f, seen: vec![false; f.nodes.len()], order: Vec::new() };

    // Static node pass: nodes created at start.
    let mut created: Vec<usize> = Vec::new();
    for (i, n) in f.nodes.iter().enumerate() {
        let at_start = match n {
            Node::Actor { type_id: 1, flags, .. } => flags.contains(&1),
            Node::Pickup { spawn_at_start, .. } => *spawn_at_start == 1,
            Node::Glow { on: true, .. } => true,
            _ => false,
        };
        if at_start {
            created.push(i);
        }
    }

    // Restart node: placement, environment, start-up pulse.
    if let Some(ri) = restart.as_deref().and_then(|r| find_restart(f, r)) {
        if let Node::Restart { links, pos, angles, name, cmds } = &f.nodes[ri] {
            let (facing_yaw, front_xz) = adjust_start_facing(angles[1]);
            s.start = Some(Start { node: ri as u32, name: name.clone(), pos: *pos, angles: *angles, facing_yaw, front_xz });
            for c in cmds {
                match c.op {
                    cmd::SPOOL_ENV => s.spool_env.extend(c.strs.first().cloned()),
                    cmd::SEND_PULSE => {
                        for &l in links {
                            pulser.pulse(l as usize);
                        }
                    }
                    _ => s.env.apply(c),
                }
            }
        }
    }

    // Everything created at start or pulsed exists; at-start actors that pulse (agents) propagate too.
    for &i in &created {
        pulser.pulse(i);
    }
    let mut live = pulser.order.clone();
    live.sort_unstable();
    for &i in &live {
        s.spawned[i] = true;
    }
    // Visibility at the start of play: only the restart node's own trigger chain counts (in pulse order).
    // Script runners that flicker lights swap visible/hidden copies of nearby geometry later; their
    // pulses are run-time events, not part of the initial state.
    if let Some(Start { node, .. }) = &s.start {
        if let Node::Restart { links, .. } = &f.nodes[*node as usize] {
            let mut vis: std::collections::HashMap<u32, bool> = std::collections::HashMap::new();
            let mut queue: std::collections::VecDeque<usize> = links.iter().map(|&l| l as usize).collect();
            let mut seen = vec![false; f.nodes.len()];
            while let Some(i) = queue.pop_front() {
                if i >= f.nodes.len() || std::mem::replace(&mut seen[i], true) {
                    continue;
                }
                let Node::Trigger { links, cmds, .. } = &f.nodes[i] else { continue };
                for c in cmds.iter().filter(|c| c.op == cmd::SET_VISIBLE) {
                    let show = c.nums.first().copied().unwrap_or(1) != 0;
                    for &l in links {
                        if let Some(Node::Destructible { hash, .. }) = f.nodes.get(l as usize) {
                            vis.insert(*hash, show);
                        }
                    }
                }
                if cmds.iter().any(|c| c.op == cmd::SEND_PULSE) {
                    queue.extend(links.iter().map(|&l| l as usize));
                }
            }
            s.hidden_models = vis.into_iter().filter(|(_, v)| !v).map(|(h, _)| h).collect();
        }
    }
    s.hidden_models.sort_unstable();
    s.hidden_models.dedup();

    // Career goals: targets (type 203 actors carrying 0x42C0) and goal objects (node type 14).
    for (i, n) in f.nodes.iter().enumerate() {
        match n {
            Node::Actor { obj_type: 203, pos, script: Some(sc), .. } if sc.goal_counter => s.goal_targets.push(GoalTarget { node: i as u32, pos: *pos }),
            Node::TrickTarget { goal: true, hash, .. } => s.goal_objects.push(*hash),
            _ => {}
        }
    }

    // Trigger regions (nodes with a model checksum): their visibility commands act on linked static objects.
    for n in &f.nodes {
        let Node::Trigger { links, cmds, hash, .. } = n else { continue };
        if *hash == 0 {
            continue;
        }
        for c in cmds.iter().filter(|c| c.op == cmd::SET_VISIBLE) {
            let vis = c.nums.first().copied().unwrap_or(1) as u16;
            for &l in links {
                if let Some(Node::Destructible { hash: th, .. }) = f.nodes.get(l as usize) {
                    s.trigger_vis.push(TriggerVis { trigger_hash: *hash, vis, target_hash: *th });
                }
            }
        }
        // SEND_KILL_LOUDLY of this region or of any trigger node its pulses reach (the box stacks pulse a
        // hash-less node that kills each box).
        let mut stack = vec![n];
        let mut seen: Vec<*const Node> = Vec::new();
        while let Some(node) = stack.pop() {
            if seen.contains(&(node as *const Node)) {
                continue;
            }
            seen.push(node as *const Node);
            if let Node::Pickup { pickup_type, pos, .. } = node {
                // A pulse reaches a pickup this region owns: it is created when the region fires (unless the start-up already made it).
                if let Some(idx) = f.nodes.iter().position(|m| std::ptr::eq(m, node)) {
                    if !s.spawned[idx] && !s.trigger_spawns.iter().any(|t| t.trigger_hash == *hash && t.node == idx as u32) {
                        s.trigger_spawns.push(TriggerSpawn { trigger_hash: *hash, node: idx as u32, pickup_type: *pickup_type, pos: *pos });
                    }
                }
                continue;
            }
            if let Node::Actor { obj_type: 402, script: Some(sc), .. } = node {
                if sc.model_hash.is_some() {
                    if let Some(idx) = f.nodes.iter().position(|m| std::ptr::eq(m, node)) {
                        if !s.spawned[idx] && !s.trigger_props.iter().any(|t| t.trigger_hash == *hash && t.node == idx as u32) {
                            s.trigger_props.push(TriggerProp { trigger_hash: *hash, node: idx as u32 });
                        }
                    }
                }
                continue;
            }
            let Node::Trigger { links: tl, cmds: tc, .. } = node else { continue };
            if tc.iter().any(|c| c.op == cmd::SEND_KILL_LOUDLY) {
                for &l in tl {
                    match f.nodes.get(l as usize) {
                        Some(Node::Destructible { hash: th, .. }) => s.trigger_kills.push(TriggerKill { trigger_hash: *hash, target_hash: *th, target_node: u32::MAX }),
                        Some(Node::Actor { .. }) => s.trigger_kills.push(TriggerKill { trigger_hash: *hash, target_hash: 0, target_node: l as u32 }),
                        _ => {}
                    }
                }
            }
            if tc.iter().any(|c| c.op == cmd::SEND_PULSE) {
                stack.extend(tl.iter().filter_map(|&l| f.nodes.get(l as usize)));
            }
        }
        for c in cmds.iter().filter(|c| c.op == cmd::GAP_POLY_HIT) {
            if let (Some(&t), Some(&g)) = (c.nums.first(), c.nums.get(1)) {
                s.gap_polys.push(GapPoly { trigger_hash: *hash, target_hash: t as u32, gap_id: g as u16 });
            }
        }
    }

    // Props a trigger region creates later: part of the level, hidden until the region fires (ADR-079).
    for t in s.trigger_props.clone() {
        if let Node::Actor { obj_type: 402, pos, angles, script: Some(sc), .. } = &f.nodes[t.node as usize] {
            if let Some(h) = sc.model_hash {
                if !s.props.iter().any(|p| p.node == t.node) {
                    s.props.push(PropInstance { node: t.node, model_hash: h, pos: *pos, angles: *angles, bouncy: sc.bouncy.unwrap_or(0), pending: true });
                }
            }
        }
    }
    for &i in &live {
        let id = i as u32;
        match &f.nodes[i] {
            Node::Actor { obj_type: 402, pos, angles, script: Some(sc), .. } => match sc.model_hash {
                Some(h) => s.props.push(PropInstance { node: id, model_hash: h, pos: *pos, angles: *angles, bouncy: sc.bouncy.unwrap_or(0), pending: false }),
                None => s.hidden_props += 1,
            },
            Node::Actor { obj_type: 203, pos, script: Some(sc), .. } => {
                if sc.sparks {
                    s.emitters.push(Emitter { node: id, kind: EmitterKind::Spark, pos: *pos });
                }
                if sc.sets_water_level {
                    s.emitters.push(Emitter { node: id, kind: EmitterKind::WaterLevel, pos: *pos });
                }
                if sc.starts_fmv {
                    s.emitters.push(Emitter { node: id, kind: EmitterKind::TvMonitor, pos: *pos });
                }
            }
            Node::Pickup { pickup_type, pos, .. } => s.pickups.push(PickupInstance { node: id, pickup_type: *pickup_type, pos: *pos }),
            Node::Glow { pos, params, .. } => s.glows.push(GlowInstance { node: id, pos: *pos, params: params.clone() }),
            Node::Rail { .. } => {
                if let Some(r) = build_rail(f, i) {
                    s.rails.push(r);
                }
            }
            _ => {}
        }
    }

    // Compact-layout levels (no `RailDef` nodes at all) are not reached by the start-up pulse:
    // every chain head is a rail that exists from the start (INFERRED, ADR-023: otherwise 100+
    // rail nodes per level would be unreachable). A head is a rail point no other rail links to.
    if !f.nodes.iter().any(|n| matches!(n, Node::Rail { def: true, .. })) {
        let mut linked = vec![false; f.nodes.len()];
        for n in &f.nodes {
            if let Node::Rail { links, .. } = n {
                for &l in links {
                    linked[l as usize] = true;
                }
            }
        }
        for (i, was_linked) in linked.iter().enumerate() {
            if matches!(f.nodes[i], Node::Rail { .. }) && !was_linked && !s.rails.iter().any(|r| r.start_node as usize == i) {
                if let Some(r) = build_rail(f, i) {
                    s.rails.push(r);
                }
            }
        }
    }
    s
}

/// Walks a rail chain from its start node (spec 3.1 `NextRailNode`), with a cycle guard.
pub fn build_rail(f: &TrgFile, start: usize) -> Option<RailChain> {
    let Node::Rail { def, surface, .. } = &f.nodes[start] else { return None };
    let mut points = Vec::new();
    let mut trick_target = None;
    let mut cur = start;
    let mut visited = vec![false; f.nodes.len()];
    loop {
        if visited[cur] {
            break;
        }
        visited[cur] = true;
        let Node::Rail { def: d, links, pos, .. } = &f.nodes[cur] else { break };
        points.push(*pos);
        // A `RailDef` holds one rail point and one trick/goal target, in either order. The compact
        // THPS2 layout has no `RailDef`: its first point has the same two links, so a point follows
        // its first link that is itself a rail point (a THPS1 point has exactly one link). ADR-023.
        let is_rail = |l: &u16| matches!(f.nodes[*l as usize], Node::Rail { .. });
        if cur == start && (*d || links.len() > 1) {
            trick_target = links.iter().find(|l| !is_rail(l)).map(|&l| l as u32);
        }
        let next = if *d {
            links.iter().find(|l| matches!(f.nodes[**l as usize], Node::Rail { def: false, .. })).copied()
        } else {
            links.iter().find(|l| is_rail(l)).copied()
        };
        match next {
            Some(n) => cur = n as usize,
            None => break,
        }
    }
    let _ = def;
    Some(RailChain { start_node: start as u32, surface: (*surface).max(0) as u8, points, trick_target })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::trgnode;

    #[test]
    fn fog_shift_matches_spec_table() {
        assert_eq!([fog_shift(512), fog_shift(1024), fog_shift(2048), fog_shift(4096)], [3, 2, 1, 0]);
        assert_eq!(fog_shift(8192), -1);
    }

    #[test]
    fn facing_matches_spec_examples() {
        let (eff, f) = adjust_start_facing(2048);
        assert_eq!(eff, 0);
        assert!((f[0]).abs() < 1e-6 && (f[1] + 1.0).abs() < 1e-6, "{f:?}"); // -Z
        let (eff, f) = adjust_start_facing(0);
        assert_eq!(eff, 2048);
        assert!((f[1] - 1.0).abs() < 1e-5, "{f:?}"); // +Z
        assert_eq!(adjust_start_facing(2049).0, 1);
    }

    #[test]
    fn resolves_synthetic_level() {
        let f = trgnode::decode(&trgnode::build_synthetic("Lib_O", 0xAABB_CCDD)).unwrap();
        let s = build_setup(&f, None);
        assert_eq!(s.spool_in, vec!["Lib_O"]);
        assert_eq!(s.prop_file.as_deref(), Some("Lib_O"));
        let st = s.start.as_ref().unwrap();
        assert_eq!((st.name.as_str(), st.pos, st.facing_yaw), ("Start", [100, -50, 200], 1));
        assert_eq!((s.env.fog_near, s.env.fog_range, s.env.fog_shift), (20000, 512, 3));
        assert_eq!(s.env.sky_color, 0x00FF_8040);
        assert_eq!((s.env.sort_bias_1, s.env.sort_bias_2), (512, 1000));
        assert_eq!(s.props.len(), 1);
        assert_eq!((s.props[0].model_hash, s.props[0].bouncy, s.props[0].node), (0xAABB_CCDD, 5, 3));
        // Hub pulses 3, 4, 6: rail 4 is a RailDef chain 4 -> 5 -> 6 with trick target 7; 6 alone is a
        // second (one-point) chain because it was pulsed directly.
        assert_eq!(s.rails.len(), 2);
        let r = &s.rails[0];
        assert_eq!((r.start_node, r.surface, r.points.len(), r.trick_target), (4, 1, 3, Some(7)));
        assert_eq!(s.rails[1].points, vec![[100, 0, 100]]);
        // Pickup 8 is created at start.
        assert_eq!(s.pickups.len(), 1);
        assert!(s.spawned[8] && !s.spawned[7]);
    }

    #[test]
    fn restart_override_and_missing_restart() {
        let f = trgnode::decode(&trgnode::build_synthetic("Lib_O", 0xAABB_CCDD)).unwrap();
        assert!(build_setup(&f, Some("nope")).start.is_none());
        assert!(build_setup(&f, Some("START")).start.is_some());
    }

    /// Compact THPS2 levels have no `RailDef`: chain heads are static rails whose first point links
    /// to a trick target and to the next point (ADR-023).
    #[test]
    fn compact_levels_get_static_rails_with_trick_targets() {
        let b = trgnode::build_file(&[
            &|w| {
                w.u16(4).u16(trgnode::END_LIST);
            },
            &|w| {
                w.u16(10).links(&[3, 2]).pos([0, 0, 0]);
                w.u16(1);
            },
            &|w| {
                w.u16(10).links(&[]).pos([4096, 0, 0]);
                w.u16(1);
            },
            &|w| {
                w.u16(12).links(&[1]);
                w.u32a_for_test(0xAABB_CCDD);
            },
            &|w| {
                w.u16(255);
            },
        ]);
        let f = trgnode::decode(&b).unwrap();
        let s = build_setup(&f, None);
        assert_eq!(s.rails.len(), 1);
        assert_eq!(s.rails[0].start_node, 1);
        assert_eq!(s.rails[0].points, vec![[0, 0, 0], [4096, 0, 0]]);
        assert_eq!(s.rails[0].trick_target, Some(3));
    }
}
