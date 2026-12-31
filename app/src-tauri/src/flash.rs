//! Puts the firmware on a board over USB, for a new board or one that ran something else.
//!
//! nRF52 boards: the serial update of their (Adafruit) bootloader, as adafruit-nrfutil and the web
//! page do it. Only the application is written, never the bootloader or the SoftDevice.
//! ESP32 boards: the chip's own boot ROM, through the espflash library. The same files at the same
//! addresses as the web page's installer.

use serde::Serialize;
use std::io::{ErrorKind, Read, Write};
use std::time::{Duration, Instant};

use crate::serial::{Family, PortInfo};

#[derive(Serialize, Clone, Debug, Default, PartialEq)]
pub struct View {
    /// "working", "done", "failed"
    pub phase: String,
    pub text: String,
    pub pct: u32,
}

/// The boards this app can put firmware on, by the MCU at the end of the name
pub fn family_of(board: &str) -> Result<Family, String> {
    if !board.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-') {
        return Err("Unknown board".into());
    }
    match board.rsplit('-').next() {
        Some(m) if m == "nrf52840" => Ok(Family::Nrf52),
        Some(m) if m.starts_with("esp32") => Ok(Family::Esp32),
        _ => Err("Unknown board".into()),
    }
}

// ---- nRF52 ----

/// What `scripts/mk_dfu_json.py` packs: the application and the bootloader's description of it
#[derive(Debug, PartialEq)]
pub struct Dfu {
    pub app: Vec<u8>,
    pub init: Vec<u8>,
}

pub fn parse_dfu(json: &[u8]) -> Result<Dfu, String> {
    use base64::Engine;
    let bad = |_| "The firmware file is damaged".to_string();
    let v: serde_json::Value = serde_json::from_slice(json).map_err(|e| bad(e.to_string()))?;
    let text = |k: &str| v[k].as_str().ok_or_else(|| bad(k.into()));
    let app = base64::engine::general_purpose::STANDARD.decode(text("fw_bin_b64")?).map_err(|e| bad(e.to_string()))?;
    let init = hex::decode(text("init_dat_hex")?).map_err(|e| bad(e.to_string()))?;
    if app.len() < 1000 || v["app_size"].as_u64() != Some(app.len() as u64) || init.len() < 12 {
        return Err(bad(String::new()));
    }
    // the description ends with the application's checksum: a damaged download stops here
    if init[init.len() - 2..] != crc16(&app).to_le_bytes() {
        return Err(bad(String::new()));
    }
    Ok(Dfu { app, init })
}

fn crc16(bytes: &[u8]) -> u16 {
    bytes.iter().fold(0xFFFF, |c: u16, b| {
        let mut c = c.rotate_left(8) ^ *b as u16;
        c ^= (c & 0xFF) >> 4;
        c ^= c << 12;
        c ^ ((c & 0xFF) << 5)
    })
}

const START: u32 = 3;
const INIT: u32 = 1;
const DATA: u32 = 4;
const STOP: u32 = 5;
const CHUNK: usize = 512;

/// One packet in the bootloader's framing (Nordic HCI in SLIP)
fn packet(seq: u8, kind: u32, payload: &[u8]) -> Vec<u8> {
    let len = payload.len() + 4;
    let h0 = seq | ((seq + 1) % 8) << 3 | 1 << 6 | 1 << 7;
    let h1 = 14 | ((len & 0x0F) << 4) as u8;
    let h2 = ((len & 0xFF0) >> 4) as u8;
    let mut b = vec![h0, h1, h2, 0u8.wrapping_sub(h0.wrapping_add(h1).wrapping_add(h2))];
    b.extend(kind.to_le_bytes());
    b.extend(payload);
    b.extend(crc16(&b).to_le_bytes());
    let mut out = vec![0xC0];
    for x in b {
        match x {
            0xC0 => out.extend([0xDB, 0xDC]),
            0xDB => out.extend([0xDB, 0xDD]),
            x => out.push(x),
        }
    }
    out.push(0xC0);
    out
}

/// The line to the bootloader
pub trait Wire {
    fn send(&mut self, bytes: &[u8]) -> Result<(), String>;
    /// Wait for one whole answer; false when none came
    fn answered(&mut self, within: Duration) -> Result<bool, String>;
    fn pause(&mut self, d: Duration);
}

/// Packets to the bootloader, numbered in turn. Every one must be answered; one lost on the way is
/// sent again.
struct Sender {
    seq: u8,
}

impl Sender {
    fn put(&mut self, w: &mut dyn Wire, kind: u32, payload: &[u8]) -> Result<(), String> {
        self.seq = (self.seq + 1) % 8;
        let p = packet(self.seq, kind, payload);
        for _ in 0..3 {
            w.send(&p)?;
            if w.answered(Duration::from_millis(2500))? {
                return Ok(());
            }
        }
        Err(if kind == START {
            "The board's bootloader does not answer. Press the reset button twice quickly, then try again.".into()
        } else {
            "The board stopped answering. Its bootloader is not touched by this: press the reset button twice quickly, then try again.".to_string()
        })
    }

    /// The first packet: only a bootloader answers it, and nothing is erased before it does
    fn start(w: &mut dyn Wire, d: &Dfu) -> Result<Sender, String> {
        let mut s = Sender { seq: 0 };
        let mut start = Vec::new();
        for v in [4u32, 0, 0, d.app.len() as u32] {
            start.extend(v.to_le_bytes()); // an application, no SoftDevice, no bootloader
        }
        s.put(w, START, &start)?;
        Ok(s)
    }

    fn rest(mut self, w: &mut dyn Wire, d: &Dfu, told: &mut dyn FnMut(u32)) -> Result<(), String> {
        // it erases before it can take more: 90 ms a page
        w.pause(Duration::from_millis(((d.app.len() as u64 / 4096 + 1) * 90).max(500)));
        let mut init = d.init.clone();
        init.extend([0, 0]);
        self.put(w, INIT, &init)?;
        for (n, c) in d.app.chunks(CHUNK).enumerate() {
            self.put(w, DATA, c)?;
            if n % 8 == 0 {
                w.pause(Duration::from_millis(5));
                told((n * CHUNK * 100 / d.app.len()) as u32);
            }
        }
        self.put(w, STOP, &[])?;
        told(100);
        Ok(())
    }
}

/// Send the application over a line that is open already
pub fn send_dfu(w: &mut dyn Wire, d: &Dfu, told: &mut dyn FnMut(u32)) -> Result<(), String> {
    Sender::start(w, d)?.rest(w, d, told)
}

/// Reach the bootloader, in up to `tries` goes: `open(n)` gives the line for go `n`, and the first
/// packet shows whether a bootloader is on it. A board that has just restarted into its bootloader
/// is often not there yet, or not listening yet, the first time: found on Windows, where pressing
/// Install a second time worked. Each go opens the line afresh, as that second press did.
fn reach<W: Wire>(tries: usize, d: &Dfu, mut open: impl FnMut(usize) -> Result<W, String>, pause: &mut dyn FnMut(Duration)) -> Result<(W, Sender), String> {
    let mut why = String::new();
    for n in 0..tries {
        if n > 0 {
            pause(Duration::from_secs(1));
        }
        match open(n) {
            Ok(mut w) => match Sender::start(&mut w, d) {
                Ok(s) => return Ok((w, s)),
                Err(e) => why = e,
            },
            Err(e) => why = e,
        }
    }
    Err(why)
}

struct Port(Box<dyn serialport::SerialPort>);

impl Wire for Port {
    fn send(&mut self, bytes: &[u8]) -> Result<(), String> {
        self.0.write_all(bytes).and_then(|_| self.0.flush()).map_err(|e| format!("Lost the USB connection: {e}"))
    }
    fn answered(&mut self, within: Duration) -> Result<bool, String> {
        let end = Instant::now() + within;
        let (mut ends, mut buf) = (0, [0u8; 64]);
        while Instant::now() < end {
            match self.0.read(&mut buf) {
                Ok(n) => ends += buf[..n].iter().filter(|b| **b == 0xC0).count(),
                Err(e) if matches!(e.kind(), ErrorKind::TimedOut | ErrorKind::Interrupted) => {}
                Err(e) => return Err(format!("Lost the USB connection: {e}")),
            }
            if ends >= 2 {
                return Ok(true);
            }
        }
        Ok(false)
    }
    fn pause(&mut self, d: Duration) {
        std::thread::sleep(d);
    }
}

/// Which port is the bootloader's, after the board was asked to restart into it: the same board on
/// whatever port, once it has gone and come back. `gone`: its old port was seen to disappear.
pub fn boot_port<'a>(asked: &PortInfo, before: &[PortInfo], now: &'a [PortInfo], gone: bool) -> Option<&'a PortInfo> {
    let nrf = |p: &&PortInfo| p.family == Family::Nrf52;
    let same = |p: &&PortInfo| asked.serial.as_ref().is_some_and(|s| !s.is_empty() && p.serial.as_ref() == Some(s));
    // the bootloader shows another USB id than the program
    if let Some(p) = now.iter().filter(nrf).find(|p| (same(p) || p.name == asked.name) && p.usb != asked.usb) {
        return Some(p);
    }
    if !gone {
        return None;
    }
    now.iter().filter(nrf).find(same).or_else(|| {
        let mut fresh = now.iter().filter(nrf).filter(|p| p.name == asked.name || !before.iter().any(|b| b.name == p.name));
        let first = fresh.next();
        first.filter(|_| fresh.next().is_none()) // two candidates: rather ask than guess
    })
}

/// Wait for the bootloader's port. `gone` is kept between calls: whether the old port was seen to leave.
fn locate(port: &PortInfo, before: &[PortInfo], gone: &mut bool, wait: Duration) -> Result<PortInfo, String> {
    let end = Instant::now() + wait;
    loop {
        std::thread::sleep(Duration::from_millis(100));
        let now = crate::serial::list_ports().unwrap_or_default();
        *gone |= !now.iter().any(|p| p.name == port.name);
        if let Some(p) = boot_port(port, before, &now, *gone) {
            std::thread::sleep(Duration::from_millis(800)); // the system is still setting the port up
            return Ok(p.clone());
        }
        if Instant::now() > end {
            if !*gone {
                // it did not restart: it is in its bootloader already, or cannot go there by itself.
                // The first packet tells: only a bootloader answers it.
                return Ok(port.clone());
            }
            return Err("The board restarted, but its bootloader did not show up. Press its reset button twice quickly and try again.".into());
        }
    }
}

fn open_boot(at: &PortInfo) -> Result<Port, String> {
    let mut why = String::new();
    for _ in 0..5 {
        match serialport::new(&at.name, 115_200).timeout(Duration::from_millis(50)).dtr_on_open(true).open() {
            Ok(x) => {
                std::thread::sleep(Duration::from_millis(100));
                return Ok(Port(x));
            }
            Err(e) => why = format!("Couldn't open {}: {e}", at.name),
        }
        std::thread::sleep(Duration::from_millis(500));
    }
    Err(why)
}

/// Ask the running firmware for its bootloader: opening the port at 1200 baud is the request.
/// The board may restart while the port is still being opened. Windows then reports the open as
/// failed ("A device attached to the system is not functioning"), although the request arrived.
/// So an error here decides nothing: what the board does next does.
fn touch(port: &PortInfo) -> Result<(), String> {
    let mut p = serialport::new(&port.name, 1200)
        .timeout(Duration::from_millis(100))
        .dtr_on_open(true)
        .open()
        .map_err(|e| format!("Couldn't open {}: {e}. Is another program using it?", port.name))?;
    std::thread::sleep(Duration::from_millis(120));
    let _ = p.write_data_terminal_ready(false);
    Ok(())
}

/// After the request: go on to the bootloader, or stop with the reason. A request that failed
/// counts as made when the board is seen to restart; when it stays, the failure was real.
fn after_touch(asked: Result<(), String>, gone: bool, found: Result<PortInfo, String>) -> Result<PortInfo, String> {
    match asked {
        Err(e) if !gone => Err(e),
        _ => found,
    }
}

pub fn nrf52(port: &PortInfo, d: &Dfu, told: &mut dyn FnMut(&str, u32)) -> Result<(), String> {
    told("Restarting the board into its bootloader", 0);
    let before = crate::serial::list_ports()?;
    let asked = touch(port);
    let mut gone = false;
    // a board that restarts is gone within a second; one that stays is in its bootloader already
    let found = locate(port, &before, &mut gone, Duration::from_secs(5));
    let mut first = Some(after_touch(asked, gone, found)?);
    // only a bootloader answers the first packet: nothing is written before it has
    let (mut w, s) = reach(
        4,
        d,
        |_| match first.take() {
            Some(at) => open_boot(&at),
            None => {
                told("Waiting for the board's bootloader", 0);
                open_boot(&locate(port, &before, &mut gone, Duration::from_secs(4))?)
            }
        },
        &mut |t| std::thread::sleep(t),
    )?;
    s.rest(&mut w, d, &mut |pct| told("Writing the firmware", pct))
}

// ---- ESP32 ----

/// Files and where they go, from the web installer's manifest
#[derive(Debug, PartialEq)]
pub struct Manifest {
    pub chip: String,
    pub parts: Vec<(String, u32)>,
}

pub fn parse_manifest(json: &[u8], board: &str) -> Result<Manifest, String> {
    let bad = || "The firmware's list of files is damaged".to_string();
    let v: serde_json::Value = serde_json::from_slice(json).map_err(|_| bad())?;
    let b = &v["builds"][0];
    let mut parts = Vec::new();
    for p in b["parts"].as_array().ok_or_else(bad)? {
        let path = p["path"].as_str().ok_or_else(bad)?;
        // only files of this board, from the same folder
        if !path.starts_with(board) || !path.bytes().all(|c| c.is_ascii_alphanumeric() || b"-_.".contains(&c)) || path.contains("..") {
            return Err(bad());
        }
        parts.push((path.to_string(), p["offset"].as_u64().and_then(|o| u32::try_from(o).ok()).ok_or_else(bad)?));
    }
    if parts.len() < 4 {
        return Err(bad());
    }
    Ok(Manifest { chip: b["chipFamily"].as_str().ok_or_else(bad)?.replace('-', "").to_ascii_lowercase(), parts })
}

/// Where the board keeps settings and files, from its partition table: blanked when asked
pub fn data_areas(table: &[u8]) -> Vec<(u32, u32)> {
    let u32_at = |e: &[u8], i: usize| u32::from_le_bytes(e[i..i + 4].try_into().unwrap());
    table
        .chunks_exact(32)
        .take_while(|e| e[..2] == [0xAA, 0x50])
        .filter(|e| e[2] == 1 && e[3] != 0) // data, except which application starts
        .map(|e| (u32_at(e, 4), u32_at(e, 8)))
        .collect()
}

/// What to write, checked: files that would overlap, or not be what they should be, are refused
pub fn esp_plan(files: Vec<(String, u32, Vec<u8>)>, erase: bool) -> Result<Vec<(u32, Vec<u8>)>, String> {
    let mut out: Vec<(u32, Vec<u8>)> = Vec::new();
    for (name, at, data) in files {
        let boots = !name.contains("partitions") && !name.contains("bootapp0");
        if data.is_empty() || (boots && data[0] != 0xE9) || (name.contains("partitions") && data.get(..2) != Some(&[0xAA, 0x50][..])) {
            return Err(format!("{name} is damaged"));
        }
        if erase && name.contains("partitions") {
            for (a, n) in data_areas(&data) {
                out.push((a, vec![0xFF; n as usize]));
            }
        }
        out.push((at, data));
    }
    out.sort_by_key(|(a, _)| *a);
    if out.windows(2).any(|w| w[0].0 as usize + w[0].1.len() > w[1].0 as usize) {
        return Err("The firmware's files do not fit together".into());
    }
    Ok(out)
}

/// Progress over all files, which the library writes in one go
struct Progress<'a> {
    told: &'a mut dyn FnMut(&str, u32),
    sizes: Vec<usize>,
    /// Files written and checked
    done: usize,
    blocks: usize,
}

impl espflash::target::ProgressCallbacks for Progress<'_> {
    fn init(&mut self, _addr: u32, total: usize) {
        self.blocks = total.max(1);
    }
    fn update(&mut self, current: usize) {
        let before: usize = self.sizes.iter().take(self.done).sum();
        let part = self.sizes.get(self.done).map_or(0, |n| n * current.min(self.blocks) / self.blocks);
        (self.told)("Writing the firmware", ((before + part) * 100 / self.sizes.iter().sum::<usize>().max(1)) as u32);
    }
    fn verifying(&mut self) {}
    fn finish(&mut self, _skipped: bool) {
        self.done += 1;
    }
}

/// An error with what caused it: the library's own text alone is only "The bootloader returned an error"
fn why(e: &dyn std::error::Error) -> String {
    let mut s = e.to_string();
    let mut from = e.source();
    while let Some(f) = from {
        let t = f.to_string();
        if !s.contains(&t) {
            s = format!("{s}: {t}");
        }
        from = f.source();
    }
    s
}

pub fn esp32(port: &PortInfo, chip: &str, plan: &[(u32, Vec<u8>)], told: &mut dyn FnMut(&str, u32)) -> Result<(), String> {
    use espflash::connection::{Connection, ResetAfterOperation, ResetBeforeOperation};
    use espflash::flasher::Flasher;
    let usb = serialport::available_ports()
        .map_err(|e| e.to_string())?
        .into_iter()
        .find_map(|p| match p.port_type {
            serialport::SerialPortType::UsbPort(u) if p.port_name == port.name => Some(u),
            _ => None,
        })
        .ok_or("The board was unplugged")?;
    let mut last = String::new();
    // the faster way first: a helper program in the board's memory. Some boards refuse it.
    for stub in [true, false] {
        told(if stub { "Connecting to the board" } else { "Connecting again, the slower way" }, 0);
        let line = serialport::new(&port.name, 115_200)
            .timeout(Duration::from_secs(3))
            .open_native()
            .map_err(|e| format!("Couldn't open {}: {e}. Is another program using it?", port.name))?;
        let con = Connection::new(line, usb.clone(), ResetAfterOperation::HardReset, ResetBeforeOperation::DefaultReset, 115_200);
        let mut f = match Flasher::connect(con, stub, true, false, None, stub.then_some(460_800)) {
            Ok(f) => f,
            Err(e) => {
                last = why(&e);
                continue;
            }
        };
        let is = f.chip().to_string().to_ascii_lowercase().replace('-', "");
        if is != chip {
            let _ = f.connection().reset();
            return Err(format!("This board has an {is} chip; the chosen firmware is for {chip}. Nothing was written."));
        }
        // All in one go: the end of a write tells the bootloader to leave, so a second one after it fails
        let files: Vec<_> = plan.iter().map(|(at, d)| espflash::image_format::Segment::new(*at, d)).collect();
        let mut p = Progress { told: &mut *told, sizes: plan.iter().map(|(_, d)| d.len()).collect(), done: 0, blocks: 1 };
        match f.write_bins_to_flash(&files, &mut p) {
            Ok(()) => return Ok(()), // restarted too
            // everything is written and checked: only the restart went wrong
            Err(e) if p.done == plan.len() => {
                let c = f.chip();
                return f.connection().reset_after(stub, c).map_err(|_| format!("The firmware is written, but the board did not restart ({}). Press its reset button.", why(&e)));
            }
            Err(e) => last = why(&e),
        }
    }
    Err(format!("The board does not take the firmware ({last}). Hold its BOOT button while plugging it in, then try again."))
}

#[cfg(test)]
mod tests {
    use super::*;
    use base64::Engine;

    /// The packets adafruit-nrfutil 0.5.3 makes for the same content
    #[test]
    fn packets_are_the_official_tools() {
        let mut p = vec![];
        for v in [4u32, 0, 0, 1000] {
            p.extend(v.to_le_bytes());
        }
        assert_eq!(hex::encode(packet(1, START, &p)), "c0d14e01e003000000040000000000000000000000e803000012f7c0");
        assert_eq!(hex::encode(packet(2, DATA, &[0xC0, 0xDB, 1, 2])), "c0da8e009804000000dbdcdbdd0102b6fcc0");
        assert_eq!(hex::encode(packet(3, STOP, &[])), "c0e34e00cf05000000128cc0");
    }

    fn unslip(b: &[u8]) -> Vec<u8> {
        assert!(b[0] == 0xC0 && b[b.len() - 1] == 0xC0);
        let mut it = b[1..b.len() - 1].iter();
        let mut o = vec![];
        while let Some(x) = it.next() {
            o.push(match x {
                0xDB => if *it.next().unwrap() == 0xDC { 0xC0 } else { 0xDB },
                x => *x,
            });
        }
        o
    }

    /// A bootloader: checks each packet, takes each number once, misses some
    #[derive(Default)]
    struct Boot {
        app: Vec<u8>,
        kinds: Vec<u32>,
        size: u32,
        next: u8,
        n: usize,
        deaf_at: Vec<usize>,
        lost_answer_at: Vec<usize>,
        silent: bool,
        ans: bool,
    }
    impl Wire for Boot {
        fn send(&mut self, b: &[u8]) -> Result<(), String> {
            self.n += 1;
            if self.silent || self.deaf_at.contains(&self.n) {
                return Ok(());
            }
            let p = unslip(b);
            let (body, crc) = p.split_at(p.len() - 2);
            assert_eq!(crc16(body).to_le_bytes(), crc);
            assert_eq!(p[..4].iter().fold(0u8, |a, b| a.wrapping_add(*b)), 0, "header checksum");
            assert_eq!((p[1] as usize >> 4) | (p[2] as usize) << 4, body.len() - 4);
            self.ans = !self.lost_answer_at.contains(&self.n);
            if p[0] & 7 == self.next {
                return Ok(()); // seen already: answered again, not taken again
            }
            self.next = p[0] & 7;
            let kind = u32::from_le_bytes(body[4..8].try_into().unwrap());
            if self.kinds.last() != Some(&kind) {
                self.kinds.push(kind);
            }
            match kind {
                START => self.size = u32::from_le_bytes(body[20..24].try_into().unwrap()),
                DATA => self.app.extend(&body[8..]),
                _ => {}
            }
            Ok(())
        }
        fn answered(&mut self, _: Duration) -> Result<bool, String> {
            Ok(std::mem::take(&mut self.ans))
        }
        fn pause(&mut self, _: Duration) {}
    }

    fn image() -> Dfu {
        let app: Vec<u8> = (0..20_000u32).map(|i| (i * 7 ^ i >> 5) as u8).collect();
        let mut init = vec![0x52, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 1, 0, 0xb6, 0];
        init.extend(crc16(&app).to_le_bytes());
        Dfu { app, init }
    }

    #[test]
    fn the_whole_image_arrives_though_packets_get_lost() {
        let mut b = Boot { deaf_at: vec![1, 7, 8], lost_answer_at: vec![12, 20], ..Default::default() };
        let mut last = 0;
        send_dfu(&mut b, &image(), &mut |p| {
            assert!(p >= last);
            last = p;
        })
        .unwrap();
        assert_eq!(last, 100);
        assert!(b.app == image().app);
        assert_eq!((b.size, b.kinds), (20_000, vec![START, INIT, DATA, STOP]));
    }

    #[test]
    fn a_silent_bootloader_ends_it() {
        let mut b = Boot { silent: true, ..Default::default() };
        assert!(send_dfu(&mut b, &image(), &mut |_| {}).unwrap_err().contains("reset button twice"));
        assert_eq!(b.n, 3);
        let mut b = Boot { deaf_at: (10..99).collect(), ..Default::default() };
        assert!(send_dfu(&mut b, &image(), &mut |_| {}).unwrap_err().contains("stopped answering"));
        assert!(!b.kinds.contains(&STOP), "a part of an image is never started");
    }

    #[test]
    fn a_restart_request_that_fails_counts_when_the_board_restarts() {
        let at = || PortInfo { name: "COM41".into(), usb: "239A:0029".into(), label: String::new(), serial: None, family: Family::Nrf52 };
        let fail = || Err::<(), String>("Couldn't open COM40: A device attached to the system is not functioning.".to_string());
        // Windows: the open fails because the board is already restarting
        assert_eq!(after_touch(fail(), true, Ok(at())).unwrap().name, "COM41");
        // the board stayed: the port really could not be opened
        assert!(after_touch(fail(), false, Ok(at())).unwrap_err().contains("COM40"));
        // it left and did not come back
        assert!(after_touch(fail(), true, Err("did not show up".into())).unwrap_err().contains("did not show up"));
        // the request went through and the board stayed: it is in its bootloader already
        assert_eq!(after_touch(Ok(()), false, Ok(at())).unwrap().name, "COM41");
    }

    #[test]
    fn a_bootloader_that_is_late_is_reached_on_a_later_go() {
        // go 1: the port is not there; go 2: it opens but nothing listens yet; go 3: the bootloader
        let mut asked = vec![];
        let (mut w, s) = reach(4, &image(), |n| {
            asked.push(n);
            match n {
                0 => Err("Couldn't open COM5".to_string()),
                1 => Ok(Boot { silent: true, ..Default::default() }),
                _ => Ok(Boot::default()),
            }
        }, &mut |_| {})
        .unwrap();
        assert_eq!(asked, vec![0, 1, 2]);
        s.rest(&mut w, &image(), &mut |_| {}).unwrap();
        assert!(w.app == image().app);
        assert_eq!(w.kinds, vec![START, INIT, DATA, STOP]);
        // never there: the last reason is told, after every go
        let mut goes = 0;
        let e = reach(4, &image(), |_| { goes += 1; Ok(Boot { silent: true, ..Default::default() }) }, &mut |_| {}).err().unwrap();
        assert!(e.contains("reset button twice"));
        assert_eq!(goes, 4);
    }

    #[test]
    fn a_damaged_download_is_refused() {
        let d = image();
        let json = |app: &[u8], size: usize| {
            serde_json::json!({"fw_bin_b64": base64::engine::general_purpose::STANDARD.encode(app), "init_dat_hex": hex::encode(&d.init), "app_size": size, "dfu_version": 0.5}).to_string().into_bytes()
        };
        assert_eq!(parse_dfu(&json(&d.app, d.app.len())).unwrap(), d);
        let mut flipped = d.app.clone();
        flipped[777] ^= 1;
        assert!(parse_dfu(&json(&flipped, d.app.len())).is_err());
        assert!(parse_dfu(&json(&d.app[..5000], d.app.len())).is_err());
        assert!(parse_dfu(b"<html>404").is_err());
    }

    fn port(name: &str, usb: &str, serial: Option<&str>) -> PortInfo {
        PortInfo { name: name.into(), label: String::new(), usb: usb.into(), serial: serial.map(Into::into), family: Family::Nrf52 }
    }

    #[test]
    fn the_right_bootloader_port() {
        let me = port("COM5", "239a:8029", Some("9B27"));
        let other = port("COM7", "239a:8029", Some("E0D6"));
        let before = vec![me.clone(), other.clone()];
        assert_eq!(boot_port(&me, &before, &before, false), None, "not restarted yet");
        assert_eq!(boot_port(&me, &before, &[other.clone()], true), None, "never the neighbour");
        let boot = port("COM8", "239a:0029", Some("9B27"));
        assert_eq!(boot_port(&me, &before, &[other.clone(), boot.clone()], true), Some(&boot));
        let same_name = port("COM5", "239a:0029", None);
        assert_eq!(boot_port(&me, &before, &[same_name.clone()], false), Some(&same_name));
        // the same USB id in both: only after it has gone
        let back = port("COM9", "239a:00b3", None);
        let nameless = port("COM5", "239a:00b3", None);
        assert_eq!(boot_port(&nameless, &[nameless.clone(), other.clone()], &[other.clone(), back.clone()], true), Some(&back));
        let more = port("COM10", "239a:0029", None);
        assert_eq!(boot_port(&nameless, &[nameless.clone()], &[back, more], true), None, "two new ports");
    }

    #[test]
    fn boards() {
        assert_eq!(family_of("rak-4631-nrf52840"), Ok(Family::Nrf52));
        assert_eq!(family_of("why-2025badge-esp32c6"), Ok(Family::Esp32));
        assert!(family_of("../secret-nrf52840").is_err());
        assert!(family_of("toaster").is_err());
    }

    const BOARD: &str = "heltec-v4-esp32s3";
    fn manifest(first: &str) -> String {
        format!(r#"{{"builds":[{{"chipFamily":"ESP32-S3","parts":[{{"path":"{first}","offset":0}},{{"path":"{BOARD}-partitions.bin","offset":32768}},{{"path":"{BOARD}-bootapp0.bin","offset":57344}},{{"path":"{BOARD}.bin","offset":65536}}]}}]}}"#)
    }

    #[test]
    fn the_manifest_names_files_of_this_board_only() {
        let m = parse_manifest(manifest(&format!("{BOARD}-bootloader.bin")).as_bytes(), BOARD).unwrap();
        assert_eq!((m.chip.as_str(), m.parts.len(), m.parts[3].1), ("esp32s3", 4, 65536));
        for f in ["https://elsewhere/x.bin", "heltec-v3-esp32s3-bootloader.bin", "heltec-v4-esp32s3/../x"] {
            assert!(parse_manifest(manifest(f).as_bytes(), BOARD).is_err(), "{f}");
        }
    }

    fn table() -> Vec<u8> {
        let mut t = vec![];
        for (ty, sub, at, n) in [(1u8, 2u8, 0x9000u32, 0x5000u32), (1, 0, 0xE000, 0x2000), (0, 0x10, 0x10000, 0x20000), (1, 0x82, 0x40000, 0x8000)] {
            t.extend([0xAA, 0x50, ty, sub]);
            t.extend(at.to_le_bytes());
            t.extend(n.to_le_bytes());
            t.extend([0; 20]);
        }
        t.extend([0xFF; 64]);
        t
    }
    fn files() -> Vec<(String, u32, Vec<u8>)> {
        vec![
            ("b-bootloader.bin".into(), 0, vec![0xE9; 100]),
            ("b-partitions.bin".into(), 0x8000, table()),
            ("b-bootapp0.bin".into(), 0xE000, vec![1; 0x2000]),
            ("b.bin".into(), 0x10000, vec![0xE9; 5000]),
        ]
    }

    #[test]
    fn settings_are_blanked_only_when_asked() {
        let at = |p: &[(u32, Vec<u8>)]| p.iter().map(|x| x.0).collect::<Vec<_>>();
        assert_eq!(at(&esp_plan(files(), false).unwrap()), [0, 0x8000, 0xE000, 0x10000]);
        let p = esp_plan(files(), true).unwrap();
        assert_eq!(at(&p), [0, 0x8000, 0x9000, 0xE000, 0x10000, 0x40000]);
        assert!(p[2].1.len() == 0x5000 && p[2].1.iter().all(|b| *b == 0xFF));
    }

    /// On a Heltec V4 (2026-12-27) each file was written by itself, and the second always failed
    #[test]
    fn progress_runs_once_over_all_files() {
        use espflash::target::ProgressCallbacks;
        let mut seen = Vec::new();
        let mut told = |_: &str, pct: u32| seen.push(pct);
        let mut p = Progress { told: &mut told, sizes: vec![100, 300], done: 0, blocks: 1 };
        for _ in 0..2 {
            p.init(0, 2);
            p.update(1);
            p.update(2);
            p.finish(false);
        }
        assert_eq!(p.done, 2);
        assert_eq!(seen, [12, 25, 62, 100]);
    }

    #[test]
    fn an_error_says_what_caused_it() {
        #[derive(Debug)]
        struct E(&'static str, Option<Box<E>>);
        impl std::fmt::Display for E {
            fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
                f.write_str(self.0)
            }
        }
        impl std::error::Error for E {
            fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
                self.1.as_deref().map(|e| e as _)
            }
        }
        assert_eq!(why(&E("The bootloader returned an error", Some(Box::new(E("Not in flash mode", None))))), "The bootloader returned an error: Not in flash mode");
    }

    #[test]
    fn wrong_or_overlapping_files_are_refused() {
        let mut f = files();
        f[3].2 = b"<html>404".to_vec();
        assert!(esp_plan(f, false).is_err());
        let mut f = files();
        f[0].2 = vec![0xE9; 0x8001];
        assert!(esp_plan(f, false).is_err());
        let mut f = files();
        f[1].2 = vec![0; 96];
        assert!(esp_plan(f, false).is_err());
    }

    /// The files on offer now, all boards: what the app would write, without a board
    #[test]
    #[ignore] // downloads
    fn the_published_files_pass() {
        let get = |n: &str| crate::fw_get(n, 8 * 1024 * 1024).unwrap();
        for b in ["generic-promicro", "heltec-t114", "rak-3401", "rak-4631", "seeed-solar", "seeed-t1000e", "seeed-wiotrackerl1", "seeed-xiaowio"] {
            parse_dfu(&get(&format!("{b}-nrf52840.dfu.json"))).unwrap_or_else(|e| panic!("{b}: {e}"));
        }
        for b in ["bq-stationg2-esp32s3", "heltec-v3-esp32s3", "heltec-v4-esp32s3", "lilygo-tlorav21-esp32", "lilygo-tdeck-esp32s3", "seeed-xiaowio-esp32s3", "why-2025badge-esp32c6"] {
            let m = parse_manifest(&get(&format!("{b}.manifest.json")), b).unwrap_or_else(|e| panic!("{b}: {e}"));
            let files = m.parts.into_iter().map(|(n, at)| { let d = get(&n); (n, at, d) }).collect();
            esp_plan(files, true).unwrap_or_else(|e| panic!("{b}: {e}"));
        }
    }
}
