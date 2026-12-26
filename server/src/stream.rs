//! Streamed assets: the `stream/` folder of each started resource, as in FiveM. A server whose resources have none
//! streams nothing and checks nobody.
//!
//! A resource may carry GTA VI streaming files (RAGE 9: `.zdr` models, `.zft` fragments, `.ztd` textures, `.ztyp`
//! archetypes, `.zmap` placements...) in a `stream/` folder. The game cannot take them once it runs (a new model's
//! archetype must be there before the game reads its archetype files), so the launcher downloads them before it
//! starts the game: `/vimp/stream.json` lists them with their SHA-256 and `/vimp/stream/<sha256>` sends each, read
//! from disk (http.rs). The game loads them from the folder the launcher made (client/vimp_stream.cpp).
//!
//! Two resources cannot stream a file of one name: the first started keeps it. The game's list of vehicles
//! (`vehiclecontent.zmt`) is the exception. Resources may provide whole lists or declare extra vehicles, sent as
//! one list (vehicle_list.rs).
//!
//! The list has a revision (a SHA-256 of what it holds). A game that loaded streamed files says which revision in
//! KIND_HELLO_STREAM; one with another revision, or none, is put out with a message to join from the launcher.
//! An older client never says it and is let in (it sees the server's maps without the custom models).

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::SystemTime;

use vimp_proto::sha256;

pub use vimp_proto::streamfile::{path_allowed, EXTENSIONS, MAX_PATH};
use vimp_proto::streamfile::{asset_name, platform_path};

use crate::vehicle_list;

/// Defaults of `vimp_stream_max_file_mb` and `vimp_stream_max_total_mb`.
pub const DEFAULT_MAX_FILE_MB: u64 = 64;
pub const DEFAULT_MAX_TOTAL_MB: u64 = 2048;
/// The most files listed.
pub const MAX_FILES: usize = 8192;

/// One streamed file of a started resource.
#[derive(Debug, Clone, PartialEq)]
pub struct StreamFile {
    pub resource: String,
    /// Its path under the resource's `stream/` folder, with `/` (`props/bench.zdr`).
    pub path: String,
    pub disk: PathBuf,
    pub size: u64,
    pub sha: [u8; 32],
}

/// Every streamed file of the started resources, for HTTP and the HELLO_STREAM check. Rebuilt when a resource
/// starts or stops.
#[derive(Debug, Default)]
pub struct StreamIndex {
    pub files: Vec<StreamFile>,
    /// SHA-256 of the list (resource, path and hash of each file, in order). None: nothing streamed.
    pub revision: Option<[u8; 32]>,
    /// `/vimp/stream.json`.
    pub list: String,
    pub by_hash: HashMap<[u8; 32], (PathBuf, u64)>,
    /// The files this server made from several (the vehicle list), sent from memory.
    pub made: HashMap<[u8; 32], Arc<Vec<u8>>>,
}

/// Limits from server.cfg.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Limits {
    pub max_file: u64,
    pub max_total: u64,
}

impl Default for Limits {
    fn default() -> Self {
        Limits { max_file: DEFAULT_MAX_FILE_MB << 20, max_total: DEFAULT_MAX_TOTAL_MB << 20 }
    }
}

/// What a file's hash was, by (path, size, modified time): a resource restart does not read gigabytes again.
#[derive(Debug, Default)]
pub struct HashCache {
    known: HashMap<PathBuf, (u64, Option<SystemTime>, [u8; 32])>,
}

impl HashCache {
    fn hash(&mut self, p: &Path, size: u64, modified: Option<SystemTime>) -> std::io::Result<[u8; 32]> {
        if let Some((s, m, h)) = self.known.get(p) {
            if *s == size && *m == modified && modified.is_some() {
                return Ok(*h);
            }
        }
        let bytes = std::fs::read(p)?;
        let h = sha256::sha256(&bytes);
        self.known.insert(p.to_path_buf(), (size, modified, h));
        Ok(h)
    }
}

fn walk(root: &Path, dir: &Path, out: &mut Vec<(String, PathBuf)>, depth: u32) {
    if depth > 8 {
        return;
    }
    let Ok(rd) = std::fs::read_dir(dir) else { return };
    let mut entries: Vec<_> = rd.flatten().collect();
    entries.sort_by_key(|e| e.file_name());
    for e in entries {
        let Ok(ft) = e.file_type() else { continue };
        // No links: a resource must not hand out files from elsewhere on the machine.
        if ft.is_symlink() {
            continue;
        }
        let p = e.path();
        if ft.is_dir() {
            walk(root, &p, out, depth + 1);
        } else if ft.is_file() {
            if let Ok(rel) = p.strip_prefix(root) {
                let rel: Vec<String> = rel.components().map(|c| c.as_os_str().to_string_lossy().to_string()).collect();
                out.push((rel.join("/"), p));
            }
        }
    }
}

impl StreamIndex {
    /// Resolve ordinary streams first so a declared add-on cannot displace a file or a list from another resource.
    pub(crate) fn for_resources(resources: &[crate::ClientResource], limits: Limits, cache: &mut HashCache, log: &mut Vec<String>) -> Self {
        let ordinary: Vec<_> = resources.iter()
            .filter(|c| !c.dir.as_os_str().is_empty() && c.vehicle_addons.is_empty())
            .map(|c| (c.name.clone(), c.dir.clone()))
            .collect();
        let mut index = Self::build(&ordinary, limits, cache, log);
        let mut records = HashSet::new();
        for resource in resources.iter().filter(|c| !c.vehicle_addons.is_empty()) {
            match index.add_vehicles(resource, &records, limits, cache, log) {
                Ok(added) => {
                    records.extend(added);
                    log.push(format!("stream: {}: added {} to {}", resource.name, resource.vehicle_addons.join(", "), vehicle_list::NAME));
                }
                Err(why) => log.push(format!("stream: {}: vehicle_addon stream left out ({why})", resource.name)),
            }
        }
        index
    }

    /// Publish a resource's assets and the extended list together, or keep the previous index unchanged.
    fn add_vehicles(
        &mut self,
        resource: &crate::ClientResource,
        records: &HashSet<u32>,
        limits: Limits,
        cache: &mut HashCache,
        log: &mut Vec<String>,
    ) -> Result<HashSet<u32>, String> {
        use vimp_proto::streamfile::is_early_addon;
        let models = &resource.vehicle_addons;
        if resource.dir.as_os_str().is_empty() || models.len() > MAX_FILES / 4 {
            return Err("missing resource directory or too many models".into());
        }
        let (entry, base, _) = self.vehicle_content_bytes().ok_or("start a complete vehiclecontent.zmt in another resource")?;
        if base.len() as u64 != entry.size || sha256::sha256(&base) != entry.sha {
            return Err("vehiclecontent.zmt changed during indexing".into());
        }
        let before = log.len();
        let assets = Self::build(&[(resource.name.clone(), resource.dir.clone())], limits, cache, log);
        if before != log.len() || self.files.len() + assets.files.len() > MAX_FILES {
            return Err("incomplete resource or too many streamed files".into());
        }
        let mut required = std::collections::BTreeSet::new();
        for model in models {
            if !(1..=64).contains(&model.len()) || !model.as_bytes()[0].is_ascii_alphanumeric()
                || !model.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || matches!(b, b'-' | b'_'))
                || model.ends_with("_mid") || model.ends_with("_hi")
            {
                return Err(format!("invalid vehicle model {model:?}"));
            }
            for suffix in [".zft", "_mid.zft", "_hi.zft", "_vehicleinfo.zmt"] {
                required.insert(format!("{model}{suffix}"));
            }
        }
        let taken: HashSet<_> = self.files.iter().map(|f| asset_name(&f.path)).collect();
        let mut added = HashSet::new();
        for file in &assets.files {
            let name = asset_name(&file.path);
            if taken.contains(&name) {
                return Err(format!("{name} already streamed"));
            }
            if required.remove(&name) {
                if !is_early_addon(&file.path) {
                    return Err(format!("put {name} directly under addon/"));
                }
                if name.ends_with(".zft") {
                    use std::io::Read;
                    let mut header = [0u8; 0x110];
                    std::fs::File::open(&file.disk).and_then(|mut f| f.read_exact(&mut header)).map_err(|e| format!("{name}: {e}"))?;
                    if !fragment_root(&header, file.size) {
                        return Err(format!("{name} has an invalid RSC8 header or drawable array"));
                    }
                }
                if let Some(model) = name.strip_suffix("_vehicleinfo.zmt") {
                    let data = std::fs::read(&file.disk).map_err(|e| format!("{name}: {e}"))?;
                    if sha256::sha256(&data) != file.sha {
                        return Err(format!("{name} changed during indexing"));
                    }
                    let ids = model_records(&data, crate::script::joaat(model))
                        .ok_or_else(|| format!("{name} lacks the declared model in a decoded v122 definition"))?;
                    for id in ids {
                        if records.contains(&id) || !added.insert(id) {
                            return Err(format!("{name} reuses a kit or preset ({id:#x})"));
                        }
                    }
                }
            } else if name.ends_with(".zft") || name.ends_with("_vehicleinfo.zmt") {
                return Err(format!("undeclared vehicle file {name}"));
            }
        }
        if let Some(missing) = required.first() {
            return Err(format!("missing addon/{missing}"));
        }
        let bytes = vehicle_list::register(&base, models)?;
        let size = bytes.len() as u64;
        if size > limits.max_file || self.bytes() - entry.size + size + assets.bytes() > limits.max_total {
            return Err("combined stream exceeds configured size limits".into());
        }
        let sha = sha256::sha256(&bytes);
        let mut files = std::mem::take(&mut self.files);
        let list = files.iter_mut().find(|f| asset_name(&f.path) == vehicle_list::NAME).unwrap();
        list.sha = sha;
        list.size = size;
        files.extend(assets.files);
        *self = Self::of(files);
        self.by_hash.remove(&sha);
        self.made.insert(sha, Arc::new(bytes));
        Ok(added)
    }

    /// The streamed files of `resources` (name, folder), in start order. What is left out, and why, goes to `log`.
    pub fn build(resources: &[(String, PathBuf)], limits: Limits, cache: &mut HashCache, log: &mut Vec<String>) -> StreamIndex {
        let mut files = Vec::new();
        let mut names: HashMap<String, String> = HashMap::new();
        let mut total = 0u64;
        // The vehicle lists after the first one.
        let mut lists = Vec::new();
        'res: for (res, dir) in resources {
            let root = dir.join("stream");
            if !root.is_dir() {
                continue;
            }
            let mut found = Vec::new();
            walk(&root, &root, &mut found, 0);
            for (path, disk) in found {
                let low = path.to_ascii_lowercase();
                if low.ends_with(".md") || low.ends_with(".txt") || low.ends_with(".ini") {
                    continue;
                }
                // A file as an extraction tool names it (`bench.#dr`) goes out under the game's name (`bench.zdr`).
                let path = platform_path(&path);
                let low = path.to_ascii_lowercase();
                if low.ends_with(".zscript") || low.ends_with(".zsc") || low.ends_with(".zascript") {
                    log.push(format!("stream: {res}/stream/{path}: left out (game scripts are not streamed)"));
                    continue;
                }
                if !path_allowed(&path) {
                    log.push(format!("stream: {res}/stream/{path}: left out (not a streaming file type of the game, or a name that is not allowed)"));
                    continue;
                }
                let Ok(meta) = std::fs::metadata(&disk) else { continue };
                let size = meta.len();
                if size == 0 || size > limits.max_file {
                    log.push(format!("stream: {res}/stream/{path}: left out ({size} bytes; the most is {} MB)", limits.max_file >> 20));
                    continue;
                }
                let name = asset_name(&path);
                let more_vehicles = name == vehicle_list::NAME && names.contains_key(&name);
                if let Some(first) = names.get(&name).filter(|_| !more_vehicles) {
                    log.push(format!("stream: {res}/stream/{path}: left out ({name} is already streamed by {first})"));
                    continue;
                }
                if files.len() >= MAX_FILES {
                    log.push(format!("stream: more than {MAX_FILES} files: the rest are left out"));
                    break 'res;
                }
                if total + size > limits.max_total {
                    log.push(format!("stream: over {} MB in all: {res}/stream/{path} and after are left out", limits.max_total >> 20));
                    break 'res;
                }
                let sha = match cache.hash(&disk, size, meta.modified().ok()) {
                    Ok(h) => h,
                    Err(e) => {
                        log.push(format!("stream: {res}/stream/{path}: {e}"));
                        continue;
                    }
                };
                let file = StreamFile { resource: res.clone(), path, disk, size, sha };
                if more_vehicles {
                    lists.push(file);
                    continue;
                }
                names.insert(name, res.clone());
                total += size;
                files.push(file);
            }
        }
        let made = one_vehicle_list(&mut files, lists, log);
        let mut index = Self::of(files);
        if let Some((sha, bytes)) = made {
            index.by_hash.remove(&sha);
            index.made.insert(sha, bytes);
        }
        index
    }

    /// The index of these files.
    pub fn of(files: Vec<StreamFile>) -> StreamIndex {
        if files.is_empty() {
            return StreamIndex { list: "{\"revision\":\"\",\"files\":[]}".into(), ..Default::default() };
        }
        let mut sum = Vec::new();
        let mut items = Vec::new();
        let mut by_hash = HashMap::new();
        for f in &files {
            sum.extend_from_slice(f.resource.as_bytes());
            sum.push(0);
            sum.extend_from_slice(f.path.as_bytes());
            sum.push(0);
            sum.extend_from_slice(&f.sha);
            by_hash.entry(f.sha).or_insert_with(|| (f.disk.clone(), f.size));
            items.push(format!(
                "{{\"resource\":{},\"path\":{},\"sha256\":\"{}\",\"size\":{}}}",
                crate::http::esc(&f.resource),
                crate::http::esc(&f.path),
                sha256::hex(&f.sha),
                f.size
            ));
        }
        let revision = sha256::sha256(&sum);
        let list = format!("{{\"revision\":\"{}\",\"files\":[{}]}}", sha256::hex(&revision), items.join(","));
        StreamIndex { files, revision: Some(revision), list, by_hash, made: HashMap::new() }
    }

    /// Bytes in all.
    pub fn bytes(&self) -> u64 {
        self.files.iter().map(|f| f.size).sum()
    }

    /// Active `vehiclecontent.zmt` entry, its bytes, and whether it was merged from multiple resources.
    pub fn vehicle_content_bytes(&self) -> Option<(&StreamFile, Vec<u8>, bool)> {
        let entry = self.files.iter().find(|f| asset_name(&f.path) == vehicle_list::NAME)?;
        if let Some(bytes) = self.made.get(&entry.sha) {
            return Some((entry, bytes.as_ref().clone(), true));
        }
        let bytes = std::fs::read(&entry.disk).ok()?;
        Some((entry, bytes, false))
    }
}

/// Loose resources have a 16-byte prefix. Virtual pointers start at the following byte.
fn resource_length(header: &[u8], size: u64) -> Option<usize> {
    if header.len() < 16 || !header.starts_with(b"RSC8") || header[4] == 0 || header[5..8] != [0x1f, 0, 0] {
        return None;
    }
    let system = u32::from_le_bytes(header[8..12].try_into().ok()?);
    let graphics = u32::from_le_bytes(header[12..16].try_into().ok()?);
    let length = system & 0x7fff_fff0;
    if ((system & 15) << 4 | (graphics & 15)) != u32::from(header[4]) || 16 + u64::from(length) + u64::from(graphics & !15) != size {
        return None;
    }
    Some(length as usize)
}

/// A fragment's drawable pointer must cover the whole array, never a name string in the root.
/// The 0x100-byte root and 0x110-byte entries follow vicerpf's docs/FORMAT.md, Type 3.
fn fragment_root(header: &[u8; 0x110], size: u64) -> bool {
    let Some(length) = resource_length(header, size) else { return false };
    let root = &header[16..];
    let address = u64::from_le_bytes(root[0x18..0x20].try_into().unwrap());
    let count = u16::from_le_bytes(root[0x30..0x32].try_into().unwrap());
    count != 0 && (0x5000_0100..0x6000_0000).contains(&address) && address % 16 == 0
        && address - 0x5000_0000 + 0x110 * u64::from(count) <= length as u64
}

/// Basic identity check for decoded PRD0 data. Check candidate preset records in instance blocks only.
/// The authoring tool must validate the records and their companion files.
fn model_records(data: &[u8], model: u32) -> Option<HashSet<u32>> {
    fn block<'a>(data: &'a [u8], address: &[u8], size: usize) -> Option<&'a [u8]> {
        let ptr = u64::from_le_bytes(address.try_into().ok()?);
        let start = usize::try_from(ptr.checked_sub(0x5000_0000)?).ok()?;
        if start < 0x50 || start % 4 != 0 {
            return None;
        }
        data.get(start..start.checked_add(size)?)
    }
    let data = if data.starts_with(b"RSC8") {
        let length = resource_length(data, data.len() as u64)?;
        data.get(16..16 + length)?
    } else {
        data
    };
    if data.len() < 0x50 || &data[16..24] != b"0DRP\x7a\0\0\0" {
        return None;
    }
    let count = u16::from_le_bytes(data[76..78].try_into().unwrap()) as usize;
    let root = u32::from_le_bytes(data[32..36].try_into().unwrap()) as usize;
    if !(1..=4095).contains(&count) || !(1..=count).contains(&root) {
        return None;
    }
    let table = block(data, &data[56..64], count * 16)?;
    let mut kits = HashSet::new();
    let mut presets = HashSet::new();
    let mut remaining = data.len();
    for (i, row) in table.chunks_exact(16).enumerate() {
        let size = u32::from_le_bytes(row[4..8].try_into().unwrap()) as usize;
        if size == 0 && i + 1 != root {
            continue;
        }
        if size == 0 || size > remaining {
            return None;
        }
        remaining -= size;
        let bytes = block(data, &row[8..], size)?;
        for preset in bytes.windows(0x90).step_by(4) {
            if preset[12..16] != model.to_le_bytes() || preset[4..8] != [0; 4] || preset[24..28] != preset[28..32] {
                continue;
            }
            let kit = u32::from_le_bytes(preset[8..12].try_into().unwrap());
            let id = u32::from_le_bytes(preset[..4].try_into().unwrap());
            if kit == 0 || id == 0 || !presets.insert(id) {
                return None;
            }
            kits.insert(kit);
        }
    }
    if presets.is_empty() || !presets.is_disjoint(&kits) {
        return None;
    }
    presets.extend(kits);
    Some(presets)
}

/// Makes one vehicle list of the one in `files` and the `others`, in start order: its entry says the new file, which
/// is returned. A list that cannot be read is left out and said; when that leaves one, it goes out as it is.
fn one_vehicle_list(files: &mut [StreamFile], others: Vec<StreamFile>, log: &mut Vec<String>) -> Option<([u8; 32], Arc<Vec<u8>>)> {
    if others.is_empty() {
        return None;
    }
    let entry = files.iter_mut().find(|f| asset_name(&f.path) == vehicle_list::NAME)?;
    let mut from = vec![entry.clone()];
    from.extend(others);
    let mut lists: Vec<Vec<u8>> = from.iter().map(|f| std::fs::read(&f.disk).unwrap_or_default()).collect();
    while from.len() > 1 {
        match vehicle_list::merge(&lists) {
            Ok((bytes, added)) => {
                let names: Vec<&str> = from.iter().map(|f| f.resource.as_str()).collect();
                log.push(format!("stream: {}: one list from {} ({added} vehicle(s) added to the first)", vehicle_list::NAME, names.join(", ")));
                *entry = StreamFile { sha: sha256::sha256(&bytes), size: bytes.len() as u64, ..from.swap_remove(0) };
                return Some((entry.sha, Arc::new(bytes)));
            }
            Err((i, why)) => {
                let f = from.remove(i);
                lists.remove(i);
                log.push(format!("stream: {}/stream/{}: left out ({why})", f.resource, f.path));
            }
        }
    }
    *entry = from.swap_remove(0);
    None
}

/// What a game's KIND_HELLO_STREAM says against this server's revision: None, let it in; Some(text), put it out.
pub fn check_hello(index: &StreamIndex, body: &[u8]) -> Option<String> {
    let want = index.revision?;
    if body == want {
        return None;
    }
    Some(if body == [0] {
        "Your game could not load this server's custom models and maps (game build other than 1.0.2.1, or a game layer that loads no mods DLL). See vimp_stream.log.".into()
    } else if body.is_empty() {
        "This server streams custom models and maps. Join it from the VI:MP launcher: it downloads them before the game starts.".into()
    } else {
        "This server's custom models and maps changed since the game started. Join again from the VI:MP launcher to get them.".into()
    })
}

/// Shared by the HTTP thread.
pub type Shared = Arc<StreamIndex>;

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-stream-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        d
    }

    #[test]
    fn paths() {
        assert!(path_allowed("bench.zdr"));
        assert!(path_allowed("props/plaza_bench-01.ZTYP"));
        assert!(!path_allowed("../x.zdr"));
        assert!(!path_allowed("a/../x.zdr"));
        assert!(!path_allowed("/x.zdr"));
        assert!(!path_allowed("x.exe"));
        assert!(!path_allowed("x"));
        assert!(!path_allowed(".zdr"));
        assert!(!path_allowed("dir/.zdr"));
        assert!(!path_allowed("a b.zdr"));
        assert!(!path_allowed("a\\b.zdr"));
        assert!(!path_allowed(&format!("{}.zdr", "a".repeat(MAX_PATH))));
        assert!(EXTENSIONS.contains(&"zmap") && !EXTENSIONS.contains(&"zscript"));
    }

    #[test]
    fn builds_an_index_with_a_revision() {
        let d = tmp("build");
        let a = d.join("plaza");
        std::fs::create_dir_all(a.join("stream/props")).unwrap();
        std::fs::write(a.join("stream/props/bench.zdr"), b"RSC8bench").unwrap();
        std::fs::write(a.join("stream/props/bench.ztyp"), b"RSC8typ").unwrap();
        std::fs::write(a.join("stream/README.md"), b"notes").unwrap();
        std::fs::write(a.join("stream/run.exe"), b"MZ").unwrap();
        let b = d.join("other");
        std::fs::create_dir_all(b.join("stream")).unwrap();
        std::fs::write(b.join("stream/BENCH.zdr"), b"RSC8dupe").unwrap();
        std::fs::write(b.join("stream/wall.#dr"), b"RSC8wall").unwrap();
        std::fs::write(b.join("stream/logic.zscript"), b"RSC8code").unwrap();
        std::fs::write(b.join("stream/hud.gfx"), b"GFX*").unwrap();
        std::fs::write(b.join("stream/shirts.ttpf"), b"RDS5").unwrap();
        let none = d.join("none");
        std::fs::create_dir_all(&none).unwrap();
        let res = vec![("plaza".to_string(), a.clone()), ("other".to_string(), b), ("none".to_string(), none)];
        let mut log = Vec::new();
        let mut cache = HashCache::default();
        let i = StreamIndex::build(&res, Limits::default(), &mut cache, &mut log);
        let paths: Vec<_> = i.files.iter().map(|f| format!("{}/{}", f.resource, f.path)).collect();
        assert_eq!(paths, vec!["plaza/props/bench.zdr", "plaza/props/bench.ztyp", "other/hud.gfx", "other/shirts.ttpf", "other/wall.zdr"]);
        assert!(log.iter().any(|l| l.contains("logic.zscript") && l.contains("game scripts")));
        assert!(log.iter().any(|l| l.contains("run.exe")));
        assert!(log.iter().any(|l| l.contains("already streamed by plaza")));
        assert!(i.revision.is_some());
        assert!(i.list.contains("\"path\":\"props/bench.zdr\""));
        assert_eq!(i.bytes(), 32);
        assert_eq!(i.by_hash[&sha256::sha256(b"RSC8bench")].1, 9);
        // The same files again: the same revision. A changed file: another.
        let again = StreamIndex::build(&res, Limits::default(), &mut cache, &mut Vec::new());
        assert_eq!(again.revision, i.revision);
        std::fs::write(a.join("stream/props/bench.zdr"), b"RSC8bench2").unwrap();
        let changed = StreamIndex::build(&res, Limits::default(), &mut cache, &mut Vec::new());
        assert_ne!(changed.revision, i.revision);
        // Limits.
        let small = Limits { max_file: 8, max_total: 1 << 20 };
        let mut log = Vec::new();
        let s = StreamIndex::build(&res[..1], small, &mut cache, &mut log);
        assert_eq!(s.files.len(), 1);
        assert!(log.iter().any(|l| l.contains("bench.zdr: left out")));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn declared_vehicles_extend_one_shared_list_atomically() {
        use crate::{manager, resources::Resource, script::joaat, vehicle_list::tests::{lines, list}, ClientResource};
        use std::fs;
        let d = tmp("vehicle-addons");
        let base = ClientResource { name: "base".into(), dir: d.join("base"), ..Default::default() };
        let original = list(&["common_vehicle", "lights_and_vehicleinfo"], &[1, 2, 3]);
        fs::create_dir_all(base.dir.join("stream")).unwrap();
        let path = base.dir.join("stream/vehiclecontent.zmt");
        fs::write(&path, &original).unwrap();
        let make = |id: &str| {
            let root = d.join(id);
            let addon = root.join("stream/pack/addon");
            fs::create_dir_all(&addon).unwrap();
            fs::write(root.join("fxmanifest.lua"), format!("fx_version 'cerulean'\nvehicle_addon '{id}'\n")).unwrap();
            let mut fragment = vec![0; 0x220];
            fragment[..16].copy_from_slice(b"RSC8\x62\x1f\0\0\x16\x02\0\0\x02\0\0\0");
            fragment[0x28..0x30].copy_from_slice(&0x5000_0100u64.to_le_bytes());
            fragment[0x40] = 1;
            for ext in [".zft", "_mid.zft", "_hi.zft"] {
                fs::write(addon.join(format!("{id}{ext}")), &fragment).unwrap();
            }
            fs::write(root.join(format!("stream/{id}.ttpf")), id).unwrap();
            let mut info = vec![0u8; 96 + 0x90];
            info[16..20].copy_from_slice(b"0DRP");
            for (offset, word) in [
                (20, 122), (32, 1), (56, 0x5000_0050), (76, 1), (84, 0x90), (88, 0x5000_0060),
                (96, joaat(&format!("{id}_preset"))), (104, joaat(&format!("{id}_kit"))), (108, joaat(id))
            ] {
                info[offset..offset + 4].copy_from_slice(&word.to_le_bytes());
            }
            fs::write(addon.join(format!("{id}_vehicleinfo.zmt")), info).unwrap();
            let r = Resource::load(id, &root).unwrap();
            let c = manager::client_resource(&r, &[], &mut vec![]);
            assert_eq!(c.vehicle_addons, [id]);
            c
        };
        let a = make("new-sedan");
        let b = make("new-coupe");
        let build = |res: &[ClientResource], limits| {
            let mut log = Vec::new();
            let i = StreamIndex::for_resources(res, limits, &mut HashCache::default(), &mut log);
            (i, log.join("\n"))
        };
        let limits = Limits::default();
        let ordinary = build(std::slice::from_ref(&base), limits).0;
        let resources = [a.clone(), base.clone(), b.clone()];
        let (both, log) = build(&resources, limits);
        assert_eq!(both.files.len(), 11, "{log}");
        let (entry, bytes, generated) = both.vehicle_content_bytes().unwrap();
        assert!(generated && !both.by_hash.contains_key(&entry.sha));
        assert_eq!(sha256::sha256(&bytes), entry.sha);
        assert_eq!(lines(&bytes), (
            ["common_vehicle", "lights_and_vehicleinfo", "new-sedan_vehicleinfo", "new-coupe_vehicleinfo"].map(String::from).to_vec(),
            vec![1, 2, 3, joaat("new-sedan"), joaat("new-coupe")]
        ));
        assert_eq!(build(&resources, limits).0.revision, both.revision);
        let one = build(&resources[..2], limits).0;
        assert_ne!(one.revision, both.revision);
        assert_eq!(build(&resources[..2], Limits { max_total: one.bytes() - 1, ..limits }).0.revision, ordinary.revision);
        assert_eq!(build(&resources[1..2], limits).0.revision, ordinary.revision);
        assert_eq!(fs::read(&path).unwrap(), original);
        assert!(build(&resources[..1], limits).0.files.is_empty());
        let mut duplicate = a.clone();
        duplicate.vehicle_addons.push("new-sedan".into());
        assert_eq!(build(&[base.clone(), duplicate], limits).0.revision, ordinary.revision);
        fs::write(&path, list(&["common_vehicle", "lights_and_vehicleinfo"], &[joaat("new-sedan")])).unwrap();
        assert!(build(&resources[..2], limits).1.contains("already registered"));
        fs::write(&path, &original).unwrap();
        let folder = a.dir.join("stream/pack/addon");
        let hi = folder.join("new-sedan_hi.zft");
        let good = fs::read(&hi).unwrap();
        let mut bad = good.clone();
        bad[0x28..0x30].copy_from_slice(&0x5000_0060u64.to_le_bytes());
        fs::write(&hi, &bad).unwrap();
        let (malformed, log) = build(&resources[..2], limits);
        assert_eq!(malformed.revision, ordinary.revision);
        assert!(log.contains("invalid RSC8 header or drawable array"));
        fs::write(&hi, good).unwrap();
        let definition = folder.join("new-sedan_vehicleinfo.zmt");
        let mut collision = fs::read(&definition).unwrap();
        let mut wrapped = b"RSC8\x01\x1f\0\0\xf0\0\0\0\x01\0\0\0".to_vec();
        wrapped.extend_from_slice(&collision);
        fs::write(&definition, &wrapped).unwrap();
        assert_eq!(build(&resources[..2], limits).0.files.len(), one.files.len());
        wrapped[8] = 0;
        assert!(model_records(&wrapped, joaat("new-sedan")).is_none());
        collision[104..108].copy_from_slice(&joaat("new-coupe_kit").to_le_bytes());
        fs::write(&definition, collision).unwrap();
        let (conflict, log) = build(&resources, limits);
        assert!(log.contains("reuses a kit or preset"), "{log}");
        assert_eq!(conflict.revision, build(&resources[..2], limits).0.revision);
        fs::copy(b.dir.join("stream/pack/addon/new-coupe_vehicleinfo.zmt"), folder.join("new-sedan_vehicleinfo.zmt")).unwrap();
        assert!(build(&resources[..2], limits).1.contains("lacks the declared model"));
        fs::remove_file(folder.join("new-sedan_hi.zft")).unwrap();
        fs::remove_file(folder.join("new-sedan_vehicleinfo.zmt")).unwrap();
        assert_eq!(build(&resources[..2], limits).0.revision, ordinary.revision);
        assert_eq!(build(&resources, limits).0.revision, build(&resources[1..], limits).0.revision);
        fs::remove_dir_all(d).unwrap();
    }

    #[test]
    fn vehicle_lists_become_one() {
        use crate::vehicle_list::tests::{lines, list};
        let d = tmp("vehicles");
        let mut res = Vec::new();
        for (name, body) in [
            ("car-a", list(&["common_vehicle", "a_vehicleinfo"], &[1, 10])),
            ("car-b", list(&["common_vehicle", "b_vehicleinfo"], &[1, 20])),
            ("broken", b"PSIN".to_vec()),
        ] {
            let dir = d.join(name);
            std::fs::create_dir_all(dir.join("stream/addon")).unwrap();
            std::fs::write(dir.join("stream/vehiclecontent.zmt"), body).unwrap();
            std::fs::write(dir.join(format!("stream/addon/{name}.zft")), name).unwrap();
            res.push((name.to_string(), dir));
        }
        // A car's texture bank keeps its own manifest entry and hash alongside the combined list.
        std::fs::write(d.join("car-b/stream/paint.ttpf"), b"RDS5paint").unwrap();
        let mut log = Vec::new();
        let mut cache = HashCache::default();
        let i = StreamIndex::build(&res, Limits::default(), &mut cache, &mut log);
        assert!(log.iter().any(|l| l.contains("broken/stream/vehiclecontent.zmt: left out")), "{log:?}");
        assert!(log.iter().any(|l| l.contains("one list from car-a, car-b (1 vehicle(s) added to the first)")), "{log:?}");
        // One entry for the list, and every resource's other files.
        assert_eq!(i.files.len(), 5);
        let bank = i.files.iter().find(|f| f.path == "paint.ttpf").unwrap();
        assert_eq!(bank.resource, "car-b");
        assert_eq!(bank.sha, sha256::sha256(b"RDS5paint"));
        assert!(i.by_hash.contains_key(&bank.sha));
        let f = i.files.iter().find(|f| f.path == "vehiclecontent.zmt").unwrap();
        let made = &i.made[&f.sha];
        assert_eq!((made.len() as u64, sha256::sha256(made)), (f.size, f.sha));
        assert!(!i.by_hash.contains_key(&f.sha));
        assert_eq!(lines(made), (vec!["common_vehicle".into(), "a_vehicleinfo".into(), "b_vehicleinfo".into()], vec![1, 10, 20]));
        let (entry, got, merged) = i.vehicle_content_bytes().unwrap();
        assert!(merged && entry.resource == "car-a" && got == **made);
        // The same again: the same revision. One resource alone sends its own file, from disk.
        assert_eq!(StreamIndex::build(&res, Limits::default(), &mut cache, &mut Vec::new()).revision, i.revision);
        let one = StreamIndex::build(&res[..1], Limits::default(), &mut cache, &mut Vec::new());
        assert!(one.made.is_empty() && one.files.iter().all(|f| one.by_hash.contains_key(&f.sha)));
        assert!(!one.vehicle_content_bytes().unwrap().2);
        // The first list cannot be read: the others still make one.
        res.rotate_right(1);
        let i = StreamIndex::build(&res, Limits::default(), &mut cache, &mut Vec::new());
        let f = i.files.iter().find(|f| f.path == "vehiclecontent.zmt").unwrap();
        assert_eq!((f.resource.as_str(), &i.made[&f.sha]), ("car-a", made));
        // And with one left, that one goes out, from disk.
        let i = StreamIndex::build(&res[..2], Limits::default(), &mut cache, &mut Vec::new());
        let f = i.files.iter().find(|f| f.path == "vehiclecontent.zmt").unwrap();
        assert!(i.made.is_empty() && f.resource == "car-a" && i.by_hash.contains_key(&f.sha));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn hello_check() {
        let empty = StreamIndex::of(Vec::new());
        assert!(empty.revision.is_none());
        assert_eq!(empty.list, "{\"revision\":\"\",\"files\":[]}");
        assert!(check_hello(&empty, &[]).is_none());
        assert!(check_hello(&empty, &[1; 32]).is_none());
        let f = StreamFile { resource: "r".into(), path: "a.zdr".into(), disk: "a".into(), size: 1, sha: [7; 32] };
        let i = StreamIndex::of(vec![f]);
        let rev = i.revision.unwrap();
        assert!(check_hello(&i, &rev).is_none());
        assert!(check_hello(&i, &[]).unwrap().contains("launcher"));
        assert!(check_hello(&i, &[1; 32]).unwrap().contains("changed"));
        assert!(check_hello(&i, &[0]).unwrap().contains("could not load"));
        assert!(check_hello(&empty, &[0]).is_none());
    }
}
