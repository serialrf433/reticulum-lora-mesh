//! Watches the mesh for the operator: a node gone silent, a battery running low, noise well above
//! what a node usually has, and a lost gateway. Each trouble is told once, and once when it is over.
//!
//! Only what was heard in this run of the gateway counts. Old figures from the history, and time
//! the computer slept or a firmware image kept the channel, must not raise an alarm.

use serde::Serialize;
use std::collections::BTreeMap;

use crate::gateway::{NodeView, Snapshot};
use crate::settings::Settings;

pub const SILENT: &str = "silent";
pub const BATT: &str = "battery";
pub const NOISE: &str = "noise";
pub const GATEWAY: &str = "gateway";

/// Unanswered questions in a row before a node counts as silent
const MISSED: u32 = 3;
/// A node nobody routes to any more is not asked, so silence has to count alone; but not for one
/// that was gone long before
const GONE_BEFORE: u64 = 3 * 86400;
/// Noisy readings in a row before it is told
const NOISY: u32 = 3;
/// The gateway may be away this long: a restart, or a cable moved
const GATEWAY_S: u64 = 300;
/// Percent above the limit before a battery counts as recovered
const RECOVERED: u32 = 10;

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct News {
    /// The node, or "" for the gateway connection
    pub id: String,
    pub kind: String,
    /// The trouble is over
    pub over: bool,
    pub text: String,
}

#[derive(Default)]
pub struct Watch {
    /// (node, kind) of every trouble told and not over
    active: BTreeMap<(String, String), ()>,
    /// When this run of the gateway began, and how long it has been listening since
    since: u64,
    listening: u64,
    last: u64,
    down: Option<u64>,
    noisy: BTreeMap<String, (u64, u32)>,
}

pub fn minutes(s: u64) -> String {
    let m = s / 60;
    match m {
        0..=119 => format!("{m} minutes"),
        120..=2879 => format!("{} hours", m / 60),
        _ => format!("{} days", m / 1440),
    }
}

fn name(v: &NodeView) -> String {
    v.status.as_ref().and_then(|s| s.name.clone()).filter(|n| !n.is_empty()).unwrap_or_else(|| v.id.chars().take(8).collect())
}

fn heard(v: &NodeView) -> u64 {
    let b = v.batt.as_ref().zip(v.batt_ts).map_or(0, |(b, ts)| ts.saturating_sub(b.age_s as u64));
    v.status_ts.unwrap_or(0).max(b)
}

impl Watch {
    /// `open`: the troubles still open when the app last ran, so they are not told again
    pub fn new(open: Vec<(String, String)>) -> Watch {
        Watch { active: open.into_iter().map(|k| (k, ())).collect(), ..Default::default() }
    }

    fn set(&mut self, out: &mut Vec<News>, id: &str, kind: &str, bad: bool, over: bool, text: impl Fn(bool) -> String) {
        let key = (id.to_string(), kind.to_string());
        let open = self.active.contains_key(&key);
        if bad && !open {
            self.active.insert(key, ());
            out.push(News { id: id.into(), kind: kind.into(), over: false, text: text(false) });
        } else if over && open {
            self.active.remove(&key);
            out.push(News { id: id.into(), kind: kind.into(), over: true, text: text(true) });
        }
    }

    /// `wanted`: the operator wants a gateway. `usual`: a node's usual noise, when known.
    pub fn check(&mut self, s: &Snapshot, cfg: &Settings, wanted: bool, usual: &dyn Fn(&str) -> Option<i32>, now: u64) -> Vec<News> {
        let mut out = Vec::new();
        let passed = now.saturating_sub(self.last);
        self.last = now;
        // removed nodes and alerts turned off: closed without a word
        self.active.retain(|(id, kind), _| {
            !s.removed.contains_key(id)
                && match kind.as_str() {
                    SILENT => cfg.alert_silent,
                    BATT => cfg.alert_batt,
                    NOISE => cfg.alert_noise,
                    _ => true,
                }
        });

        if !s.running {
            self.since = 0;
            let from = *self.down.get_or_insert(now);
            if !wanted {
                self.down = None;
                self.active.remove(&(String::new(), GATEWAY.to_string()));
            } else if passed > 120 {
                self.down = Some(now); // the computer slept
            } else if now - from >= GATEWAY_S {
                self.set(&mut out, "", GATEWAY, true, false, |_| "The gateway is not connected: the mesh is not being watched.".into());
            }
            return out;
        }
        self.down = None;
        self.set(&mut out, "", GATEWAY, false, true, |_| "The gateway is connected again.".into());
        if self.since == 0 || passed > 120 {
            // a new run, or the computer slept: start counting afresh
            self.since = now;
            self.listening = 0;
            self.noisy.clear();
        } else {
            self.listening += passed;
        }
        if s.fw.as_ref().is_some_and(|f| matches!(f.phase.as_str(), "starting" | "erasing" | "sending")) {
            self.listening = 0; // no questions are asked while an image goes out
        }

        let limit = cfg.silent_min as u64 * 60;
        for v in s.nodes.values() {
            let n = name(v);
            let h = heard(v);
            if cfg.alert_silent && !v.is_gateway && h > 0 {
                let quiet = now.saturating_sub(h);
                let asked = v.missed_in_row >= MISSED;
                let unreachable = v.hops.is_none() && quiet < GONE_BEFORE;
                let bad = self.listening >= limit && quiet >= limit && (asked || unreachable);
                self.set(&mut out, &v.id, SILENT, bad, h >= self.since && v.missed_in_row == 0, |over| {
                    if over { format!("{n} answers again.") } else { format!("{n} has not been heard for {}.", minutes(quiet)) }
                });
            }
            let since = self.since;
            let fresh = |ts: Option<u64>| ts.is_some_and(|t| t >= since);
            if cfg.alert_batt {
                let st = v.status.as_ref().filter(|_| fresh(v.status_ts));
                let pct = st.and_then(|s| s.batt_pct.zip(s.batt_mv)).or_else(|| v.batt.as_ref().filter(|b| v.batt_ts.is_some_and(|t| t.saturating_sub(b.age_s as u64) >= since)).and_then(|b| b.pct.zip(b.mv)));
                if let Some((p, mv)) = pct.filter(|(_, mv)| *mv > 0) {
                    self.set(&mut out, &v.id, BATT, p <= cfg.batt_pct, p >= cfg.batt_pct + RECOVERED, |over| {
                        let f = format!("{p}% ({:.2} V)", mv as f64 / 1000.0);
                        if over { format!("{n}: the battery is back at {f}.") } else { format!("{n}: the battery is down to {f}.") }
                    });
                }
            }
            if cfg.alert_noise && fresh(v.status_ts) {
                let Some(dbm) = v.status.as_ref().and_then(|s| s.noise_dbm) else { continue };
                let Some(base) = usual(&v.id) else { continue };
                let ts = v.status_ts.unwrap_or(0);
                let high = dbm >= base + cfg.noise_db as i32;
                let e = self.noisy.entry(v.id.clone()).or_default();
                if ts > e.0 {
                    *e = (ts, if high { e.1 + 1 } else { 0 });
                }
                let bad = e.1 >= NOISY;
                self.set(&mut out, &v.id, NOISE, bad, dbm < base + cfg.noise_db as i32 / 2, |over| {
                    if over { format!("{n}: the noise is back to {dbm} dBm.") } else { format!("{n} measures {dbm} dBm of noise, usually {base}. It hears only strong nodes now.") }
                });
            }
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::console::RemoteStatus;

    const T0: u64 = 1_000_000;

    struct Mesh {
        s: Snapshot,
        w: Watch,
        cfg: Settings,
        now: u64,
        wanted: bool,
    }
    impl Mesh {
        fn new() -> Mesh {
            let mut s = Snapshot { running: true, ..Default::default() };
            let st = RemoteStatus { id: "A".into(), name: Some("Ridge".into()), batt_mv: Some(3900), batt_pct: Some(70), noise_dbm: Some(-110), ..Default::default() };
            s.nodes.insert("A".into(), NodeView { id: "A".into(), status: Some(st), status_ts: Some(T0), hops: Some(1), ..Default::default() });
            Mesh { s, w: Watch::default(), cfg: Settings::default(), now: T0, wanted: true }
        }
        fn node(&mut self) -> &mut NodeView {
            self.s.nodes.get_mut("A").unwrap()
        }
        /// Let `min` minutes pass, looking every 10 s; an answering node answers every 5 minutes
        fn pass(&mut self, min: u64, answers: bool) -> Vec<String> {
            let mut out = vec![];
            for _ in 0..min * 6 {
                self.now += 10;
                let now = self.now;
                if now % 300 == 0 {
                    let v = self.node();
                    if answers {
                        v.missed_in_row = 0;
                        v.status_ts = Some(now);
                    } else {
                        v.missed_in_row += 1;
                    }
                }
                out.extend(self.w.check(&self.s, &self.cfg, self.wanted, &|_| Some(-110), now).into_iter().map(|n| n.text));
            }
            out
        }
    }

    #[test]
    fn a_silent_node_is_told_once_and_when_it_is_back() {
        let mut m = Mesh::new();
        assert!(m.pass(60, true).is_empty());
        assert!(m.pass(25, false).is_empty(), "not yet");
        assert_eq!(m.pass(120, false), ["Ridge has not been heard for 30 minutes."]);
        assert_eq!(m.pass(60, true), ["Ridge answers again."]);
    }

    #[test]
    fn a_node_that_lost_its_route_is_silent_too_but_not_one_long_gone() {
        let mut m = Mesh::new();
        m.node().hops = None;
        assert_eq!(m.pass(60, false).len(), 1);
        let mut m = Mesh::new();
        m.node().hops = None;
        m.node().status_ts = Some(T0 - 10 * 86400);
        m.now = T0 + 7; // no answers are simulated
        assert!(m.pass(120, false).is_empty());
    }

    #[test]
    fn starting_the_app_does_not_raise_old_troubles() {
        let mut m = Mesh::new();
        m.node().status_ts = Some(T0 - 3600);
        m.node().status.as_mut().unwrap().batt_pct = Some(5);
        m.node().status.as_mut().unwrap().noise_dbm = Some(-70);
        assert!(m.pass(3, true).is_empty(), "figures from the history"); // the first answer comes after that
        // and one told before is not told again
        let mut m = Mesh::new();
        m.w = Watch::new(vec![("A".into(), SILENT.into())]);
        m.node().status_ts = Some(T0 - 3600);
        assert!(m.pass(120, false).is_empty());
        assert_eq!(m.pass(10, true), ["Ridge answers again."]);
    }

    #[test]
    fn sleep_of_the_computer_and_a_firmware_transfer_are_not_silence() {
        let mut m = Mesh::new();
        m.pass(60, true);
        m.now += 8 * 3600;
        m.node().missed_in_row = 5;
        assert!(m.pass(20, false).is_empty());
        let mut m = Mesh::new();
        m.pass(10, true);
        m.node().missed_in_row = 3;
        m.s.fw = Some(crate::fwup::View { phase: "sending".into(), ..Default::default() });
        m.now += 1; // no more questions
        assert!(m.pass(90, false).is_empty());
    }

    #[test]
    fn a_low_battery_is_told_once_though_it_wavers() {
        let mut m = Mesh::new();
        m.pass(10, true);
        let set = |m: &mut Mesh, p, mv| {
            let s = m.node().status.as_mut().unwrap();
            (s.batt_pct, s.batt_mv) = (Some(p), Some(mv));
        };
        set(&mut m, 20, 3600);
        assert_eq!(m.pass(10, true), ["Ridge: the battery is down to 20% (3.60 V)."]);
        for p in [22, 19, 25, 18] {
            set(&mut m, p, 3610);
            assert!(m.pass(6, true).is_empty());
        }
        set(&mut m, 40, 3750);
        assert_eq!(m.pass(6, true), ["Ridge: the battery is back at 40% (3.75 V)."]);
        // no battery on the board
        set(&mut m, 0, 0);
        assert!(m.pass(6, true).is_empty());
    }

    #[test]
    fn noise_has_to_stay_high() {
        let mut m = Mesh::new();
        m.pass(10, true);
        let set = |m: &mut Mesh, d| m.node().status.as_mut().unwrap().noise_dbm = Some(d);
        set(&mut m, -80);
        assert!(m.pass(8, true).is_empty(), "one or two readings");
        set(&mut m, -109);
        assert!(m.pass(10, true).is_empty());
        set(&mut m, -77);
        assert_eq!(m.pass(20, true), ["Ridge measures -77 dBm of noise, usually -110. It hears only strong nodes now."]);
        set(&mut m, -108);
        assert_eq!(m.pass(6, true), ["Ridge: the noise is back to -108 dBm."]);
    }

    #[test]
    fn a_lost_gateway_is_told_after_five_minutes_unless_stopped() {
        let mut m = Mesh::new();
        m.pass(10, true);
        m.s.running = false;
        assert!(m.pass(4, false).is_empty());
        assert_eq!(m.pass(60, false).len(), 1);
        m.s.running = true;
        assert_eq!(m.pass(1, true), ["The gateway is connected again."]);
        m.s.running = false;
        m.wanted = false;
        assert!(m.pass(60, false).is_empty());
    }

    #[test]
    fn removed_nodes_and_alerts_turned_off_are_quiet() {
        let mut m = Mesh::new();
        m.pass(10, true);
        m.pass(60, false);
        m.s.removed.insert("A".into(), 1);
        let v = m.s.nodes.remove("A").unwrap();
        assert!(m.w.check(&m.s, &m.cfg, true, &|_| None, m.now + 10).is_empty());
        assert!(m.w.active.is_empty());
        m.s.removed.clear();
        m.s.nodes.insert("A".into(), v);
        m.cfg.alert_silent = false;
        assert!(m.pass(120, false).is_empty());
    }
}
