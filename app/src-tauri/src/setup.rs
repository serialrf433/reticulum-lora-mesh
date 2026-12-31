//! Sets up a new node over its USB console: name, role and the key that may control it. The same
//! commands as the web page's; each must be answered as the firmware answers it.

use serde::{Deserialize, Serialize};

use crate::sign;

#[derive(Deserialize, Clone, Debug)]
pub struct Plan {
    /// Empty: leave the name as it is
    pub name: String,
    /// "companion", "repeater", or "" to leave it
    pub role: String,
    /// Have the node trust this app's controller key
    pub trust: bool,
}

#[derive(Serialize, Clone, Debug, PartialEq, Default)]
pub struct Done {
    pub id: String,
    /// Bluetooth PIN of a companion, to pair a phone
    pub pin: Option<String>,
    pub warning: Option<String>,
}

/// The node's console: send a line, get what it printed
pub trait Console {
    fn ask(&mut self, line: &str) -> Result<String, String>;
    /// Take the console back from RNode mode
    fn wake(&mut self) -> Result<String, String>;
}

struct Step {
    what: &'static str,
    line: String,
    /// One of these must start a line of the answer
    want: &'static [&'static str],
}

fn find<'a>(out: &'a str, want: &[&str]) -> Option<&'a str> {
    out.lines().map(str::trim).find(|l| want.iter().any(|w| l.starts_with(w)))
}

fn steps(p: &Plan, key: Option<&str>) -> Result<Vec<Step>, String> {
    let mut s = Vec::new();
    let name = p.name.trim();
    if !name.is_empty() {
        sign::name_value(name)?;
        s.push(Step { what: "the name", line: format!("name {name}"), want: &["name set: "] });
    }
    if p.trust {
        let k = key.ok_or("Load the controller key first")?;
        s.push(Step { what: "the controller key", line: format!("ctrlkey {}", k.to_ascii_uppercase()), want: &["ctrlkey set"] });
    }
    const BLE: &[&str] = &["BLE name=", "unknown cmd: ble"];
    match p.role.as_str() {
        "" => {}
        "companion" => {
            s.push(Step { what: "the role", line: "sleep off".into(), want: &["sleep off"] });
            s.push(Step { what: "Bluetooth", line: "ble on".into(), want: BLE });
            // last: from here on USB belongs to RNode mode until it is taken back
            s.push(Step { what: "Reticulum mode", line: "kiss auto".into(), want: &["KISS ON (persisted)"] });
        }
        "repeater" => {
            s.push(Step { what: "Reticulum mode", line: "kiss off".into(), want: &["KISS off"] });
            s.push(Step { what: "Bluetooth", line: "ble off".into(), want: BLE });
            s.push(Step { what: "sleep", line: "sleep on".into(), want: &["sleep on"] });
        }
        r => return Err(format!("Unknown role {r}")),
    }
    if s.is_empty() {
        return Err("Nothing to set: give a name, a role or the key".into());
    }
    Ok(s)
}

/// Run the plan and restart the node. `told` hears what is being done.
pub fn run(c: &mut dyn Console, p: &Plan, key: Option<&str>, told: &mut dyn FnMut(&str)) -> Result<Done, String> {
    let todo = steps(p, key)?;
    told("Reading the node");
    let info = crate::console::parse(&c.ask("info")?).ok_or("No mesh node answered on this port. Is this firmware on it?")?;
    let mut done = Done { id: info.id, ..Default::default() };
    for s in &todo {
        told(&format!("Setting {}", s.what));
        let mut last = String::new();
        let mut ok = None;
        // a busy node can lose a line: once more is harmless, every step sets a fixed value
        for _ in 0..2 {
            last = c.ask(&s.line)?;
            ok = find(&last, s.want).map(str::to_string);
            if ok.is_some() {
                break;
            }
        }
        let Some(ans) = ok else {
            let said = find(&last, &["usage:", "unknown cmd"]).map(|l| format!(" It said: {l}")).unwrap_or_default();
            return Err(format!("The node did not confirm {}.{said} What was set before stays; you can run this again.", s.what));
        };
        if s.line == "ble on" {
            if ans.starts_with("unknown") {
                done.warning = Some("This firmware has no Bluetooth for this board: connect your app over USB.".into());
            } else {
                done.pin = ans.split("PIN=").nth(1).map(|x| x.chars().take_while(char::is_ascii_digit).collect::<String>()).filter(|x| x.len() == 6);
            }
        }
        if s.line.starts_with("name ") && ans.trim_start_matches("name set: ").trim() != p.name.trim() {
            return Err(format!("The node took the name as \"{}\". Try a simpler one.", ans.trim_start_matches("name set: ").trim()));
        }
        if s.line == "kiss auto" {
            c.wake()?;
        }
    }
    if let (true, Some(k)) = (p.trust, key) {
        told("Checking the key");
        let k = k.to_ascii_uppercase();
        let want = format!("ctrlkey {}..{}", &k[..4], &k[k.len() - 4..]);
        let out = c.ask("ctrlkey")?;
        if find(&out, &[want.as_str()]).is_none() {
            return Err("The node holds another key than the one sent. Run this again.".into());
        }
    }
    told("Restarting the node");
    let _ = c.ask("reboot"); // the port may go away with it
    Ok(done)
}

#[cfg(test)]
mod tests {
    use super::*;

    const ID: &str = "3B48E8AD5DA138D6DCB1038046AAA9F5";

    /// Answers as src/main.cpp does
    #[derive(Default)]
    struct Node {
        sent: Vec<String>,
        name: String,
        key: String,
        kiss: bool,
        no_ble: bool,
        loses_first: Option<&'static str>,
        wrong_key: bool,
    }
    impl Console for Node {
        fn ask(&mut self, line: &str) -> Result<String, String> {
            self.sent.push(line.into());
            if self.kiss {
                return Ok(String::new()); // bytes went to RNode mode
            }
            if self.loses_first.is_some_and(|l| line.starts_with(l)) {
                self.loses_first = None;
                return Ok("[RX] beacon src=..\r\n".into());
            }
            let (cmd, arg) = line.split_once(' ').unwrap_or((line, ""));
            let a = match (cmd, arg) {
                ("info", _) => format!("  node {ID} neighbors=0 routes=1\r\n"),
                ("name", n) => {
                    self.name = n.chars().take(20).collect();
                    format!("name set: {}", self.name)
                }
                ("ctrlkey", "") => format!("ctrlkey {}..{} counter=0", &self.key[..4], &self.key[60..]),
                ("ctrlkey", k) if k.len() == 64 => {
                    self.key = if self.wrong_key { "AB".repeat(32) } else { k.into() };
                    "ctrlkey set (persisted) — signed control enabled".into()
                }
                ("ctrlkey", _) => "usage: ctrlkey <64 hex chars>|clear".into(),
                ("ble", _) if self.no_ble => "unknown cmd: ble".into(),
                ("ble", v) => format!("BLE name=RLM-x id={ID} advertising={} connected=0 PIN=123456", (v == "on") as u8),
                ("sleep", "on") => "sleep on (MCU sleeps between radio events)".into(),
                ("sleep", _) => "sleep off".into(),
                ("kiss", "auto") => {
                    self.kiss = true;
                    "KISS ON (persisted): USB is now an RNode, RNS packets routed by destination.".into()
                }
                ("kiss", _) => "KISS off (persisted)".into(),
                ("reboot", _) => "rebooting".into(),
                _ => format!("unknown cmd: {cmd}"),
            };
            Ok(format!("[hb] up=1\r\n{a}\r\n"))
        }
        fn wake(&mut self) -> Result<String, String> {
            self.kiss = false;
            Ok("KISS: returned to console".into())
        }
    }
    fn key() -> String {
        format!("1fcd07ee{}65c0", "0".repeat(52))
    }
    fn plan(name: &str, role: &str, trust: bool) -> Plan {
        Plan { name: name.into(), role: role.into(), trust }
    }

    #[test]
    fn a_companion() {
        let mut n = Node::default();
        let mut told = vec![];
        let d = run(&mut n, &plan(" Desk ", "companion", true), Some(&key()), &mut |t| told.push(t.to_string())).unwrap();
        assert_eq!(d, Done { id: ID.into(), pin: Some("123456".into()), warning: None });
        let k = key().to_uppercase();
        assert_eq!(n.sent, ["info", "name Desk", &format!("ctrlkey {k}"), "sleep off", "ble on", "kiss auto", "ctrlkey", "reboot"]);
        assert!(told.iter().all(|t| !t.contains(&k)));
    }

    #[test]
    fn a_repeater_and_a_lost_line() {
        let mut n = Node { loses_first: Some("sleep on"), ..Default::default() };
        let d = run(&mut n, &plan("", "repeater", false), None, &mut |_| {}).unwrap();
        assert_eq!(d.pin, None);
        assert_eq!(n.sent, ["info", "kiss off", "ble off", "sleep on", "sleep on", "reboot"]);
    }

    #[test]
    fn a_board_without_bluetooth_is_said() {
        let d = run(&mut Node { no_ble: true, ..Default::default() }, &plan("", "companion", false), None, &mut |_| {}).unwrap();
        assert!(d.warning.unwrap().contains("over USB"));
    }

    #[test]
    fn what_goes_wrong_is_said_and_the_node_not_restarted() {
        let mut n = Node { wrong_key: true, ..Default::default() };
        assert!(run(&mut n, &plan("", "", true), Some(&key()), &mut |_| {}).unwrap_err().contains("another key"));
        assert!(!n.sent.contains(&"reboot".to_string()));
        assert!(run(&mut Node::default(), &plan("", "", true), Some("abc1"), &mut |_| {}).unwrap_err().contains("usage: ctrlkey"));
    }

    #[test]
    fn nothing_unsafe_is_sent() {
        for (p, k) in [(plan("a\r\nreboot", "", false), None), (plan("this name is far too long", "", false), None), (plan("", "king", false), None), (plan("", "", false), None), (plan("x", "", true), None)] {
            let mut n = Node::default();
            assert!(run(&mut n, &p, k, &mut |_| {}).is_err(), "{p:?}");
            assert!(n.sent.is_empty(), "{p:?}");
        }
    }
}
