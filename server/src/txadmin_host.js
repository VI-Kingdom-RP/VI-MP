// Runs txAdmin in Node.js for VI:MP (txadmin.rs starts this: `node -e`). txAdmin is not changed: this gives it the
// functions it expects from FXServer, and when it starts FXServer, starts vimp-server instead.
'use strict';
const childProcess = require('node:child_process');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const { PassThrough } = require('node:stream');

const SERVER = process.env.VIMP_TXADMIN_SERVER;
const MONITOR = process.env.VIMP_TXADMIN_MONITOR;
const CFG = process.env.VIMP_TXADMIN_CFG;
const DATA = process.env.TXHOST_DATA_PATH;
const KILL_AFTER_MS = 3000;
const NODE = parseInt(process.versions.node);
if (NODE < 22) {
    console.error(`txAdmin needs Node.js 22 or newer, and this is ${process.versions.node}. The release's VI-MP-runtimes zip has one.`);
    process.exit(1);
}

// ---- what txAdmin asks of FXServer ----------------------------------------------------------------
const manifest = fs.readFileSync(path.join(MONITOR, 'fxmanifest.lua'), 'utf8');
const convars = {
    version: `VI:MP v${process.env.VIMP_TXADMIN_VERSION} ${process.platform === 'win32' ? 'win32' : 'linux'}`,
    citizen_root: path.dirname(SERVER),
    monitorMode: 'true',
};
globalThis.GetConvar = (name, otherwise) => convars[name] ?? otherwise;
globalThis.GetCurrentResourceName = () => 'monitor';
globalThis.GetResourcePath = () => MONITOR;
globalThis.GetResourceMetadata = (_, key) => new RegExp(`^${key}\\s+'([^']*)'`, 'm').exec(manifest)?.[1] ?? null;
globalThis.GetPasswordHash = (password) =>
    childProcess.execFileSync(SERVER, ['txadmin-password', 'hash'], { input: password, encoding: 'utf8' });
globalThis.VerifyPasswordHash = (password, hash) =>
    childProcess.spawnSync(SERVER, ['txadmin-password', 'verify'], { input: `${hash}\n${password}` }).status === 0;

// ---- starting the server --------------------------------------------------------------------------
// FXServer writes a resource's PrintStructuredTrace to a fourth pipe, as JSON. vimp-server writes a line to its
// stdout that begins with a token only it and this program know: here it goes from one to the other.
function splitTraces(child, token) {
    const stdout = new PassThrough();
    const traces = new PassThrough();
    const mark = Buffer.from(`${token} `);
    let rest = Buffer.alloc(0);
    const line = (l) => {
        if (!l.subarray(0, mark.length).equals(mark)) return stdout.write(l);
        const text = l.subarray(mark.length).toString('utf8');
        const space = text.indexOf(' ');
        let payload;
        try {
            payload = JSON.parse(text.slice(space + 1));
        } catch {
            return;
        }
        traces.write(JSON.stringify({
            channel: 'citizen-server-impl',
            data: { type: 'script_structured_trace', resource: text.slice(0, space), payload },
            file: '', func: '', line: 0,
        }));
    };
    child.stdout.on('data', (chunk) => {
        rest = Buffer.concat([rest, chunk]);
        let end;
        while ((end = rest.indexOf(10)) >= 0) {
            line(rest.subarray(0, end + 1));
            rest = rest.subarray(end + 1);
        }
    });
    child.stdout.on('end', () => {
        if (rest.length) line(rest);
        stdout.end();
        traces.end();
    });
    child.stdout.on('error', (e) => stdout.emit('error', e));
    child.stdout = child.stdio[1] = stdout;
    child.stdio[3] = traces;
}

// FXServer's own arguments: on Linux its loader's come first, on Windows there are none. OneSync is FXServer's name
// for a server that knows where everything is, which VI:MP always does.
function serverArgs(args) {
    const loader = args.findIndex((a) => /[\\/]FXServer$/.test(a));
    const out = args.slice(loader + 1);
    for (const name of ['citizen_dir', 'onesync']) {
        const i = out.findIndex((a, n) => a === '+set' && out[n + 1] === name);
        if (i >= 0) out.splice(i, 3);
    }
    return out;
}

const spawn = childProcess.spawn;
childProcess.spawn = function (bin, args, options) {
    if (!/[\\/](FXServer(\.exe)?|ld-musl-[^\\/]*)$/.test(String(bin))) return spawn.apply(this, arguments);
    const token = `\x1e${crypto.randomBytes(16).toString('hex')}`;
    const child = spawn(SERVER, serverArgs(args), {
        ...options,
        stdio: ['pipe', 'pipe', 'pipe'],
        windowsHide: true,
        env: { ...process.env, VIMP_TXADMIN_MONITOR: MONITOR, VIMP_TRACE_TOKEN: token },
    });
    if (child.stdout) splitTraces(child, token);
    // vimp-server takes about a second to stop when it is told to. One that hangs never does: txAdmin has let go of it
    // by then and its port has to be free for the next one, which waits for it a few seconds.
    const kill = child.kill;
    child.kill = (signal) => {
        setTimeout(() => {
            if (child.exitCode === null && child.signalCode === null) kill.call(child, 'SIGKILL');
        }, KILL_AFTER_MS).unref();
        return kill.call(child, signal);
    };
    return child;
};

// ---- the first start ------------------------------------------------------------------------------
// Without an account, txAdmin asks for a PIN and a Cfx.re login, which has nothing to do with a VI:MP server.
function firstStart() {
    const admins = path.join(DATA, 'admins.json');
    const profile = path.join(DATA, 'default');
    fs.mkdirSync(DATA, { recursive: true });
    if (CFG && !fs.existsSync(profile)) {
        const name = /^\s*(?:sets?r?\s+)?sv_hostname\s+(?:"([^"]*)"|(\S+))/m.exec(fs.readFileSync(CFG, 'utf8'));
        for (const dir of ['data', 'logs']) fs.mkdirSync(path.join(profile, dir), { recursive: true });
        fs.writeFileSync(path.join(profile, 'config.json'), JSON.stringify({
            version: 2,
            general: { serverName: (name?.[1] ?? name?.[2] ?? '').trim().slice(0, 18) || 'VI:MP' },
            server: { dataPath: path.dirname(CFG), cfgPath: CFG },
            gameFeatures: { menuEnabled: false },
        }, null, 2));
    }
    if (!fs.existsSync(admins)) {
        const password = crypto.randomBytes(9).toString('base64url');
        fs.writeFileSync(admins, JSON.stringify([{
            $schema: 1,
            name: 'admin',
            master: true,
            password_hash: GetPasswordHash(password),
            password_temporary: true,
            providers: {},
            permissions: [],
        }], null, 2), { mode: 0o600 });
        console.log(`\n  txAdmin's first account:  user  admin   password  ${password}\n  It asks for a new password at the first login.\n`);
    }
}

function checkCfg() {
    if (!CFG) return;
    const text = fs.readFileSync(CFG, 'utf8');
    const missing = ['endpoint_add_tcp', 'endpoint_add_udp'].filter((c) => !new RegExp(`^\\s*${c}\\s`, 'm').test(text));
    if (missing.length) {
        console.log(`${CFG} does not say on which address the server listens, and txAdmin will not start it without that. Add:\n`
            + missing.map((c) => `  ${c} "0.0.0.0:7788"`).join('\n') + '\n');
    }
}

firstStart();
checkCfg();
require(path.join(MONITOR, 'core', 'index.js'));
