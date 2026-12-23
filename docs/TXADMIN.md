# txAdmin

[txAdmin](https://github.com/citizenfx/txAdmin) is the web panel most FiveM servers are run from. `vimp-server` can
run under it: the panel starts and stops the server, restarts it when it falls or on a schedule, and shows its
console, players, resources and `server.cfg` in a browser.

VI:MP does not come with txAdmin and does not change it. You download it from its own page. It is MIT software of
the Cfx.re project, a brand of Take-Two; VI:MP has nothing to do with them.

## Start

1. **Node.js 22 or newer.** On Windows, unzip the release's `VI-MP-runtimes` file into VI:MP's folder. On Linux,
   have `node` on the PATH, or Node.js's own tarball extracted as `node` beside `vimp-server`.
2. **txAdmin.** Download `monitor.zip` from its [releases](https://github.com/citizenfx/txAdmin/releases) and extract
   it into a folder called `txadmin` beside `vimp-server`.
3. **The address.** `server.cfg` needs both of these lines, or txAdmin will not start the server. The `server.cfg`
   of VI:MP's server archives has them.

   ```
   endpoint_add_tcp "0.0.0.0:7788"
   endpoint_add_udp "0.0.0.0:7788"
   ```
4. **Run it** from the folder that has `server/server.cfg`, in place of `start.sh` or `start.bat`:

   ```
   ./vimp-server txadmin
   ```

The first start prints an account, `admin`, and its password. Open `http://<your address>:40120`, log in, and choose
a new password. The server is already running.

| Option | What it does |
|---|---|
| `--cfg <file>` | The `server.cfg` to run. Default: `server/server.cfg`, then `server.cfg`, in this folder. Read on the first start; later, change it in the panel (Settings, FXServer) |
| `--txadmin <folder>` | Where txAdmin was extracted. Default: `txadmin` beside `vimp-server` |
| `--data <folder>` | Where txAdmin keeps its accounts, settings, players, bans and logs. Default: `txData` in this folder. Back it up |
| `--port <number>` | The panel's port. Default: 40120 |
| `--node <program>` | Another Node.js |

txAdmin's own `TXHOST_*` environment variables work too (`TXHOST_INTERFACE 127.0.0.1` keeps the panel on this machine).

**The panel controls your server, and its page is plain HTTP.** Give it a long password. On a server on the
internet, put it behind a proxy with HTTPS, or keep it on `127.0.0.1` and reach it with an SSH tunnel.

## What works

- The dashboard: whether the server is up, its players, the loop's times, why players left.
- Start, stop, restart, scheduled restarts with their warnings, and restarting after a crash or a hang.
- The live console, both ways.
- Players: history, notes, warnings, private messages, kicks, bans (checked when the player joins) and the allowlist.
- Resources: the list, start, stop, restart. The `server.cfg` editor.
- Resources that listen to txAdmin's events (`txAdmin:events:...`).

What txAdmin would show in the game goes to the chat: announcements, private messages, restart warnings and
warnings. A player types `/warnread` to accept a warning, and the panel then shows it as accepted. A warning that was
not accepted is said again the next time the player joins.

## What does not

- **The menu in the game** (`/tx`, spectate, teleport, noclip, player modes...). It is written with GTA V's functions.
  Nothing of txAdmin is sent to the players.
- **Logging in with a Cfx.re account**, and matching an admin to their player with it. Use a password.
- **Recipes** (the setup's "popular templates"): they install FiveM servers.
- **Game deaths and explosions in the server log**: the game menu's scripts report those.
- **Node.js memory** in the dashboard's statistics. The performance chart appears after a while of running, as with FXServer.
- The panel says FXServer where it means `vimp-server`, and warns at the start that it is a custom build.

`ban` typed in VI:MP's own console and txAdmin's bans are two lists. Both are checked; lift a ban where it was made.

## How it works

For those who work on it (`server/src/txadmin.rs`, `txadmin_host.js`, `txadmin_relay.lua`).

- `vimp-server txadmin` runs `txadmin_host.js` in Node.js. It defines the seven functions txAdmin's program asks of
  FXServer (`GetConvar`, `VerifyPasswordHash`...) and loads txAdmin. Passwords are hashed with bcrypt by `vimp-server`.
- When txAdmin starts FXServer, the host starts `vimp-server` with the same arguments
  (`+set name value ... +exec server.cfg`, which `vimp-server` reads as FXServer does).
- That server also starts txAdmin's `monitor` resource, its Lua server scripts only, before `server.cfg`'s.
- txAdmin types in the server's console: `set`, `ensure`, `quit`, and its own `txaEvent "name" "{\"json\":1}"`.
- `PrintStructuredTrace` goes out as a line of stdout that begins with a random token, which the host takes out and
  hands to txAdmin where FXServer has a separate pipe.
- `/perf/` has the loop's times in FXServer's format, for this machine only. `svNetwork` is reading datagrams, `svMain`
  the tick, `svSync` sending.

Without txAdmin none of this runs: no `/perf/`, no `monitor`, and `PrintStructuredTrace` does nothing.

Tested with txAdmin 8.1.3 on Linux. A newer txAdmin may ask for something new; open an issue if it does.
