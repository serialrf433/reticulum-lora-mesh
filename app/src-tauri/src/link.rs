//! Keeps the chosen gateway connected: when the cable or Bluetooth drops, and at the next start.
//! Only a gateway the operator chose, and never after "Stop gateway".

use serde::{Deserialize, Serialize};

use crate::serial::PortInfo;

/// The gateway to hold
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
#[serde(tag = "kind", rename_all = "lowercase")]
pub enum Target {
    /// `serial` finds the board again on another port; boards with a USB serial chip often have none
    Usb { port: String, serial: Option<String>, usb: String },
    Ble { address: String },
}

impl Target {
    pub fn usb(p: &PortInfo) -> Target {
        Target::Usb { port: p.name.clone(), serial: p.serial.clone().filter(|s| !s.is_empty()), usb: p.usb.clone() }
    }
    pub fn label(&self) -> String {
        match self {
            Target::Usb { port, .. } => format!("USB {port}"),
            Target::Ble { address } => format!("Bluetooth {address}"),
        }
    }
    /// The port this USB board is on now. By its serial number when it has one: port names move
    /// between boards, and the wrong board must not become the gateway.
    pub fn port_now<'a>(&self, ports: &'a [PortInfo]) -> Option<&'a PortInfo> {
        let Target::Usb { port, serial, usb } = self else { return None };
        match serial {
            Some(s) => ports.iter().find(|p| p.serial.as_ref() == Some(s)),
            None => ports.iter().find(|p| p.name == *port && p.usb == *usb),
        }
    }
}

/// When to try again: soon at first, then every minute
#[derive(Default, Debug)]
pub struct Retry {
    fails: u32,
    next: u64,
}

impl Retry {
    pub fn failed(&mut self, now: u64) {
        self.fails += 1;
        self.next = now + (5u64 << (self.fails - 1).min(4)).min(60);
    }
}

/// What the keeper needs from the app
pub trait Host {
    fn wanted(&self) -> Option<Target>;
    fn connected(&self) -> bool;
    fn ports(&self) -> Vec<PortInfo>;
    fn connect(&self, t: &Target) -> Result<(), String>;
    /// Why there is no connection, for the screen
    fn waiting(&self, why: &str);
}

/// One look, every couple of seconds
pub fn tick(h: &dyn Host, r: &mut Retry, now: u64) {
    let Some(t) = h.wanted().filter(|_| !h.connected()) else {
        *r = Retry::default();
        return;
    };
    let t = match &t {
        Target::Usb { .. } => match t.port_now(&h.ports()) {
            Some(p) => Target::usb(p),
            None => {
                // nothing to try; connect at once when it is plugged in again
                *r = Retry::default();
                h.waiting("it is not plugged in");
                return;
            }
        },
        Target::Ble { .. } => t,
    };
    if now < r.next {
        return;
    }
    if let Err(e) = h.connect(&t) {
        r.failed(now);
        h.waiting(&e);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::serial::Family;
    use std::cell::{Cell, RefCell};

    fn port(name: &str, serial: Option<&str>) -> PortInfo {
        PortInfo { name: name.into(), label: "x".into(), usb: "239a:8029".into(), serial: serial.map(Into::into), family: Family::Nrf52 }
    }

    #[derive(Default)]
    struct Fake {
        want: RefCell<Option<Target>>,
        up: Cell<bool>,
        ports: RefCell<Vec<PortInfo>>,
        refuses: Cell<bool>,
        tried: RefCell<Vec<Target>>,
        why: RefCell<String>,
    }
    impl Host for Fake {
        fn wanted(&self) -> Option<Target> {
            self.want.borrow().clone()
        }
        fn connected(&self) -> bool {
            self.up.get()
        }
        fn ports(&self) -> Vec<PortInfo> {
            self.ports.borrow().clone()
        }
        fn connect(&self, t: &Target) -> Result<(), String> {
            self.tried.borrow_mut().push(t.clone());
            if self.refuses.get() {
                return Err("in use".into());
            }
            self.up.set(true);
            Ok(())
        }
        fn waiting(&self, why: &str) {
            *self.why.borrow_mut() = why.into();
        }
    }

    #[test]
    fn a_board_is_found_again_on_another_port() {
        let f = Fake { want: RefCell::new(Some(Target::usb(&port("COM5", Some("9B27"))))), ..Default::default() };
        let mut r = Retry::default();
        // another board took its port name: not that one
        *f.ports.borrow_mut() = vec![port("COM5", Some("OTHER"))];
        tick(&f, &mut r, 100);
        assert!(f.tried.borrow().is_empty());
        assert_eq!(*f.why.borrow(), "it is not plugged in");
        f.ports.borrow_mut().push(port("COM9", Some("9B27")));
        tick(&f, &mut r, 102);
        assert_eq!(*f.tried.borrow(), vec![Target::usb(&port("COM9", Some("9B27")))]);
        // connected: nothing more to do
        tick(&f, &mut r, 104);
        assert_eq!(f.tried.borrow().len(), 1);
    }

    #[test]
    fn a_board_without_a_serial_number_needs_the_same_port_and_kind() {
        let t = Target::usb(&port("COM5", None));
        assert!(t.port_now(&[port("COM6", None)]).is_none());
        assert!(t.port_now(&[port("COM5", None)]).is_some());
        let other = PortInfo { usb: "10c4:ea60".into(), ..port("COM5", None) };
        assert!(t.port_now(&[other]).is_none());
        assert_eq!(Target::usb(&port("COM5", Some(""))), t, "an empty serial number is none");
    }

    #[test]
    fn stopped_means_stopped() {
        let f = Fake { ports: RefCell::new(vec![port("COM5", None)]), ..Default::default() };
        tick(&f, &mut Retry::default(), 100);
        assert!(f.tried.borrow().is_empty());
    }

    #[test]
    fn a_refusal_is_tried_again_less_and_less_often() {
        let f = Fake { want: RefCell::new(Some(Target::Ble { address: "AA".into() })), refuses: Cell::new(true), ..Default::default() };
        let mut r = Retry::default();
        let mut at = vec![];
        for t in 0..300 {
            let n = f.tried.borrow().len();
            tick(&f, &mut r, t);
            if f.tried.borrow().len() > n {
                at.push(t);
            }
        }
        assert_eq!(at, [0, 5, 15, 35, 75, 135, 195, 255]);
        assert_eq!(*f.why.borrow(), "in use");
    }
}
