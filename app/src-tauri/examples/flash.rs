//! Put firmware on an ESP32 board with the app's own code, without the window. The files are the
//! web flasher's: <board>.manifest.json and what it names, in one folder.
//!   cargo run --example flash -- <port> <board> <folder> [erase]
//! An nRF52 board takes the one file the web flasher has for it:
//!   cargo run --example flash -- <port> <board>.dfu.json
use aln_desktop_lib::{flash, serial};

fn main() -> Result<(), String> {
    let a: Vec<String> = std::env::args().skip(1).collect();
    if let [port, file] = &a[..] {
        let at = serial::list_ports()?.into_iter().find(|p| p.name == *port).ok_or("no such board")?;
        println!("{} {} serial={:?}", at.name, at.usb, at.serial);
        let d = flash::parse_dfu(&std::fs::read(file).map_err(|e| format!("{file}: {e}"))?)?;
        let (t, mut last) = (std::time::Instant::now(), (String::new(), 0));
        let r = flash::nrf52(&at, &d, &mut |text, pct| {
            if text != last.0 || pct >= last.1 + 10 || pct < last.1 {
                println!("{:5.1} s  {text} {pct}%", t.elapsed().as_secs_f32());
                last = (text.into(), pct);
            }
        });
        println!("{:5.1} s  {}", t.elapsed().as_secs_f32(), if r.is_ok() { "done" } else { "failed" });
        return r;
    }
    let [port, board, dir, rest @ ..] = &a[..] else { return Err("flash <port> <board> <folder> [erase]".into()) };
    let get = |n: &str| std::fs::read(std::path::Path::new(dir).join(n)).map_err(|e| format!("{n}: {e}"));
    let at = serial::list_ports()?.into_iter().find(|p| p.name == *port).ok_or("no such board")?;
    println!("{} {} serial={:?}", at.name, at.usb, at.serial);
    let m = flash::parse_manifest(&get(&format!("{board}.manifest.json"))?, board)?;
    let files = m.parts.iter().map(|(n, o)| Ok((n.clone(), *o, get(n)?))).collect::<Result<Vec<_>, String>>()?;
    let plan = flash::esp_plan(files, rest.first().is_some_and(|r| r == "erase"))?;
    let (t, mut last) = (std::time::Instant::now(), (String::new(), 0));
    let r = flash::esp32(&at, &m.chip, &plan, &mut |text, pct| {
        if text != last.0 || pct >= last.1 + 10 || pct < last.1 {
            println!("{:5.1} s  {text} {pct}%", t.elapsed().as_secs_f32());
            last = (text.into(), pct);
        }
    });
    println!("{:5.1} s  {}", t.elapsed().as_secs_f32(), if r.is_ok() { "done" } else { "failed" });
    r
}
