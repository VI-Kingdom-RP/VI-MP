//! Running the server under txAdmin (docs/TXADMIN.md).
//!
//! txAdmin is a Node.js program made for FXServer: it starts the server, reads its console, types commands into it and
//! listens to a resource of its own inside it (`monitor`). `vimp-server txadmin` runs a copy the owner downloaded, not
//! changed: `txadmin_host.js` gives it the few functions FXServer would, and starts this same program where txAdmin
//! starts FXServer. That second process finds what is here in its environment:
//!
//! - `VIMP_TXADMIN_MONITOR`: the folder of txAdmin's `monitor` resource. Its server scripts run before server.cfg's
//!   resources; its game scripts and pages are not sent (they are GTA V's), and `txadmin_relay.lua` puts txAdmin's
//!   messages in the chat in their place.
//! - `VIMP_TRACE_TOKEN`: PrintStructuredTrace writes to stdout as lines that start with it, which the host takes out
//!   again. (FXServer has a pipe of its own for these. One stream works the same on every system.)

use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::{Mutex, OnceLock};
use std::time::Duration;

use crate::resources::Resource;
use crate::script::StagedScript;

/// The name txAdmin's resource must have: it stops itself under any other.
pub const RESOURCE: &str = "monitor";
/// What `vimp-server` takes as its first word for this. The second is the host's own (stdin, never the command line).
pub const COMMANDS: &[&str] = &["txadmin", "txadmin-password"];
const HOST_JS: &str = include_str!("txadmin_host.js");
const RELAY: &str = include_str!("txadmin_relay.lua");
/// bcrypt's work factor for the panel's passwords.
const COST: u32 = 11;

fn env(name: &str) -> Option<String> {
    std::env::var(name).ok().filter(|v| !v.is_empty())
}

/// txAdmin's resource, when txAdmin started this server.
pub fn monitor_dir() -> Option<PathBuf> {
    env("VIMP_TXADMIN_MONITOR").map(PathBuf::from)
}

/// Whether txAdmin started this server.
pub fn on() -> bool {
    static ON: OnceLock<bool> = OnceLock::new();
    *ON.get_or_init(|| monitor_dir().is_some())
}

/// PrintStructuredTrace: a resource's JSON for txAdmin. Nothing without txAdmin.
pub fn trace(resource: &str, payload: &str) {
    static TOKEN: OnceLock<Option<String>> = OnceLock::new();
    if let Some(t) = TOKEN.get_or_init(|| env("VIMP_TRACE_TOKEN")) {
        println!("{}", trace_line(t, resource, payload));
    }
}

fn trace_line(token: &str, resource: &str, payload: &str) -> String {
    // JSON has no use for a line break outside its strings, and inside them it is written \n.
    format!("{token} {resource} {}", payload.replace(['\r', '\n'], " "))
}

/// The `monitor` resource with what runs on the server only, and its scripts with the relay after them.
pub(crate) fn monitor(dir: &Path) -> Result<(Resource, Vec<StagedScript>), String> {
    let mut r = Resource::load(RESOURCE, dir)?;
    r.manifest.directives.retain(|(k, _)| !matches!(k.as_str(), "client_script" | "client_scripts" | "ui_page" | "file" | "files"));
    let mut scripts = Vec::new();
    // Its JavaScript serves its in-game page, which is not used here.
    for name in r.server_files().into_iter().filter(|f| f.ends_with(".lua")) {
        let path = dir.join(&name);
        let data = std::fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
        scripts.push(StagedScript { name, path, data });
    }
    scripts.push(StagedScript { name: "txadmin_relay.lua".into(), path: dir.join("txadmin_relay.lua"), data: RELAY.into() });
    // The shared scripts are the server's here: nothing of this resource goes to the players.
    let shared = r.manifest.shared_scripts();
    r.manifest.directives.retain(|(k, _)| !matches!(k.as_str(), "shared_script" | "shared_scripts"));
    debug_assert!(!shared.is_empty() && r.client_files().is_empty());
    Ok((r, scripts))
}

/// The upper bounds of FXServer's tick time histograms, in seconds.
const BUCKETS: [f64; 14] = [0.001, 0.002, 0.004, 0.006, 0.008, 0.010, 0.015, 0.020, 0.030, 0.050, 0.070, 0.100, 0.150, 0.250];

/// FXServer's threads by the names of its `/perf/` page, and the part of VI:MP's one loop each stands for.
#[derive(Clone, Copy)]
pub enum Work {
    /// Taking the players' datagrams.
    Network = 0,
    /// Sending what is waiting.
    Sync = 1,
    /// The tick: the resources' scripts and the world.
    Main = 2,
}
const NAMES: [&str; 3] = ["svNetwork", "svSync", "svMain"];

#[derive(Clone, Copy)]
struct Hist {
    /// Not cumulative; the last one is past every bound.
    counts: [u64; BUCKETS.len() + 1],
    sum: f64,
}

static PERF: Mutex<[Hist; 3]> = Mutex::new([Hist { counts: [0; BUCKETS.len() + 1], sum: 0.0 }; 3]);

impl Hist {
    fn add(&mut self, took: Duration) {
        let s = took.as_secs_f64();
        self.counts[BUCKETS.iter().position(|b| s <= *b).unwrap_or(BUCKETS.len())] += 1;
        self.sum += s;
    }
}

/// How long one piece of the loop's work took, for txAdmin's performance chart. Nothing without txAdmin.
pub fn took(work: Work, took: Duration) {
    if on() {
        PERF.lock().unwrap()[work as usize].add(took);
    }
}

/// `/perf/`, as FXServer writes it (Prometheus text). None without txAdmin.
pub fn perf() -> Option<String> {
    on().then(|| perf_text(&PERF.lock().unwrap()))
}

fn perf_text(all: &[Hist; 3]) -> String {
    let mut out = String::from("# HELP tickTime Time spent on server ticks\n# TYPE tickTime histogram\n");
    for (name, h) in NAMES.iter().zip(all) {
        let total: u64 = h.counts.iter().sum();
        out += &format!("tickTime_count{{name=\"{name}\"}} {total}\ntickTime_sum{{name=\"{name}\"}} {}\n", h.sum);
        let mut n = 0;
        for (i, c) in h.counts.iter().enumerate() {
            n += c;
            let le = BUCKETS.get(i).map_or("+Inf".to_string(), |b| b.to_string());
            out += &format!("tickTime_bucket{{name=\"{name}\",le=\"{le}\"}} {n}\n");
        }
    }
    out
}

const USAGE: &str = "usage: vimp-server txadmin [--txadmin <folder>] [--cfg server.cfg] [--data <folder>] [--port 40120] [--node <program>]
       --txadmin: txAdmin's own files (its release's monitor.zip, extracted). Default: the folder `txadmin` beside
       vimp-server. --cfg: the server.cfg to run (default: server/server.cfg or server.cfg here), set up in txAdmin on its
       first start. --data: where txAdmin keeps
       its settings, players and bans (default: txData here). --port: its web page. docs/TXADMIN.md has the steps.";

/// `vimp-server txadmin` and `vimp-server txadmin-password`. The exit code.
pub fn run(mut args: impl Iterator<Item = String>) -> i32 {
    let r = match args.next().as_deref() {
        Some("txadmin-password") => password(args.next().as_deref()),
        _ => start(args),
    };
    r.unwrap_or_else(|e| {
        eprintln!("{e}");
        1
    })
}

/// `hash`: reads a password, writes its bcrypt hash. `verify`: reads a hash, a line break and a password; 0 if they match.
fn password(what: Option<&str>) -> Result<i32, String> {
    let mut said = String::new();
    std::io::stdin().read_to_string(&mut said).map_err(|e| e.to_string())?;
    match what {
        Some("hash") => {
            let h = bcrypt::hash(said, COST).map_err(|e| e.to_string())?;
            std::io::stdout().write_all(h.as_bytes()).map_err(|e| e.to_string())?;
            Ok(0)
        }
        Some("verify") => {
            let (hash, pw) = said.split_once('\n').ok_or("a hash and a password")?;
            Ok(if bcrypt::verify(pw, hash).unwrap_or(false) { 0 } else { 3 })
        }
        _ => Err("this command is txAdmin's host's".into()),
    }
}

fn start(mut args: impl Iterator<Item = String>) -> Result<i32, String> {
    let exe = std::env::current_exe().map_err(|e| e.to_string())?;
    let beside = exe.parent().unwrap_or(Path::new(".")).to_path_buf();
    let (mut dir, mut cfg, mut data, mut port, mut node) = (beside.join("txadmin"), None, PathBuf::from("txData"), None, None);
    while let Some(k) = args.next() {
        let mut v = || args.next().ok_or(USAGE.to_string());
        match k.as_str() {
            "--txadmin" => dir = v()?.into(),
            "--cfg" => cfg = Some(PathBuf::from(v()?)),
            "--data" => data = v()?.into(),
            "--port" => port = Some(v()?.parse::<u16>().ok().filter(|p| *p > 0).ok_or(USAGE)?),
            "--node" => node = Some(v()?),
            _ => return Err(USAGE.into()),
        }
    }
    let full = |p: &Path| std::path::absolute(p).map_err(|e| format!("{}: {e}", p.display()));
    // The zip may have been extracted into a folder of its own inside this one.
    let dir = [dir.clone(), dir.join(RESOURCE)]
        .into_iter()
        .find(|d| d.join("core/index.js").is_file() && d.join("fxmanifest.lua").is_file())
        .ok_or(format!(
            "txAdmin is not in {}. VI:MP does not come with it: download monitor.zip from \
             https://github.com/citizenfx/txAdmin/releases, extract it there, and run this again.",
            dir.display()
        ))?;
    let cfg = match cfg {
        Some(c) if !c.is_file() => return Err(format!("{}: no such file", c.display())),
        Some(c) => Some(full(&c)?),
        // The one that comes with the server; without it, txAdmin's page asks.
        None => ["server/server.cfg", "server.cfg"].iter().map(Path::new).find(|c| c.is_file()).map(full).transpose()?,
    };
    let node = node.unwrap_or_else(|| crate::script::default_node());
    let mut cmd = Command::new(&node);
    cmd.arg("-e")
        .arg(HOST_JS)
        .env("VIMP_TXADMIN_SERVER", &exe)
        .env("VIMP_TXADMIN_VERSION", env!("CARGO_PKG_VERSION"))
        .env("VIMP_TXADMIN_MONITOR", full(&dir)?);
    if env("TXHOST_DATA_PATH").is_none() {
        cmd.env("TXHOST_DATA_PATH", full(&data)?);
    }
    if let Some(p) = port {
        cmd.env("TXHOST_TXA_PORT", p.to_string());
    }
    match cfg {
        Some(c) => cmd.env("VIMP_TXADMIN_CFG", c),
        None => cmd.env_remove("VIMP_TXADMIN_CFG"),
    };
    let failed = |e: std::io::Error| match e.kind() {
        std::io::ErrorKind::NotFound => format!(
            "Node.js not found ({node}): extract the release's VI-MP-runtimes zip into VI:MP's folder (its node folder goes beside \
             vimp-server), install Node.js 22 or newer, or name it with --node"
        ),
        _ => format!("cannot start Node.js ({node}): {e}"),
    };
    // In the same process where the system can, so that stopping this one stops txAdmin (a service, Docker).
    #[cfg(unix)]
    {
        use std::os::unix::process::CommandExt;
        Err(failed(cmd.exec()))
    }
    #[cfg(not(unix))]
    {
        Ok(cmd.status().map_err(failed)?.code().unwrap_or(1))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn perf_is_cumulative_and_has_every_thread() {
        let mut all = [Hist { counts: [0; BUCKETS.len() + 1], sum: 0.0 }; 3];
        for ms in [1, 3, 9, 400] {
            all[Work::Main as usize].add(Duration::from_millis(ms));
        }
        let t = perf_text(&all);
        for l in [
            "tickTime_count{name=\"svMain\"} 4",
            "tickTime_bucket{name=\"svMain\",le=\"0.001\"} 1",
            "tickTime_bucket{name=\"svMain\",le=\"0.01\"} 3",
            "tickTime_bucket{name=\"svMain\",le=\"0.25\"} 3",
            "tickTime_bucket{name=\"svMain\",le=\"+Inf\"} 4",
            "tickTime_count{name=\"svSync\"} 0",
            "tickTime_count{name=\"svNetwork\"} 0",
        ] {
            assert!(t.lines().any(|x| x == l), "{l}\n{t}");
        }
        assert_eq!(t.matches("tickTime_bucket{name=\"svMain\"").count(), 15);
    }

    #[test]
    fn a_trace_is_one_line() {
        assert_eq!(trace_line("T", "monitor", "{\n\"a\":1}"), "T monitor { \"a\":1}");
    }

    #[test]
    fn monitor_runs_its_server_side_only() {
        let dir = std::env::temp_dir().join(format!("vimp-monitor-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(
            dir.join("fxmanifest.lua"),
            "fx_version 'cerulean'\nshared_scripts { 'shared.lua' }\nserver_scripts { 'entry.js', 'sv.lua' }\nclient_scripts { 'cl.lua' }\nui_page 'nui.html'\nfiles { 'nui.html' }\n",
        )
        .unwrap();
        for f in ["shared.lua", "entry.js", "sv.lua", "cl.lua", "nui.html"] {
            std::fs::write(dir.join(f), "").unwrap();
        }
        let (r, scripts) = monitor(&dir).unwrap();
        assert_eq!(r.name, "monitor");
        assert!(r.client_files().is_empty() && r.manifest.first("ui_page").is_none());
        assert_eq!(scripts.iter().map(|s| s.name.as_str()).collect::<Vec<_>>(), ["shared.lua", "sv.lua", "txadmin_relay.lua"]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn what_txadmin_says_reaches_the_chat() {
        use crate::script::{Out, Runtime};
        let dir = std::env::temp_dir().join(format!("vimp-relay-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("fxmanifest.lua"), "fx_version 'cerulean'\nshared_script 'shared.lua'\nserver_script 'sv.lua'\n").unwrap();
        std::fs::write(dir.join("shared.lua"), "TX_SERVER_MODE = true").unwrap();
        // The calls txAdmin's server scripts make, as typed in the console by txAdmin (`txaEvent`).
        std::fs::write(
            dir.join("sv.lua"),
            r#"
            RegisterCommand('say_', function(_, args)
                local d = json.decode(args[2])
                if args[1] == 'all' then TriggerClientEvent('txcl:showAnnouncement', -1, d.message, 'Ana') end
                if args[1] == 'one' then TriggerClientEvent('txcl:showDirectMessage', 7, d.message, 'Ana') end
                if args[1] == 'warn' then TriggerClientEvent('txcl:showWarning', 7, 'Ana', d.message, 'ID-1', true) end
                TriggerClientEvent('txcl:setAdmin', 7, false)
            end, true)
            RegisterNetEvent('txsv:ackWarning', function(id) print(('ack %s by %s'):format(id, source)) end)
            "#,
        )
        .unwrap();
        let (r, scripts) = monitor(&dir).unwrap();
        let mut rt = Runtime::new(Default::default());
        rt.start_staged(&r, &scripts).unwrap();
        rt.player_joined(7, "Bo", "127.0.0.1:1", None);
        let mut run = |line: &str, src: u16| {
            assert!(rt.command(line, src), "{line}");
            rt.tick();
            let mut said = Vec::new();
            for o in rt.take_out() {
                match o {
                    Out::Chat { target, line } => said.push(format!("{target} {line}")),
                    Out::Print(l) if l.contains("ack ") => said.push(l),
                    Out::ClientEvent { name, .. } => assert_eq!(name, "chat:addMessage"),
                    _ => {}
                }
            }
            said
        };
        let long = "word ".repeat(40);
        assert_eq!(run(r#"say_ "all" "{\"message\":\"hi \\"all\\" of you\"}""#, 0), ["-1 Ana: hi \"all\" of you"]);
        assert_eq!(run(r#"say_ "one" "{\"message\":\"psst\"}""#, 0), ["7 Ana (private): psst"]);
        let lines = run(&format!(r#"say_ "all" "{{\"message\":\"{long}\"}}""#), 0);
        assert!(lines.len() == 2 && lines.iter().all(|l| l.len() < 150), "{lines:?}");
        assert!(run("warnread", 7).is_empty());
        assert_eq!(run(r#"say_ "warn" "{\"message\":\"no ramming\"}""#, 0), [
            "7 WARNING: no ramming (by Ana). Type /warnread to say that you read this."
        ]);
        let ack = run("warnread", 7);
        assert!(ack.iter().any(|l| l.contains("ack ID-1 by 7")), "{ack:?}");
        assert!(run("warnread", 7).is_empty());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
