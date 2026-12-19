# udp-lambda-bridge

Runs on `toadmail-hub` (a 2012 Raspberry Pi Model B, ARMv6, headless — no screen by design).

Listens for UDP messages from Pico devices (`pico-central-heating`, `pico-temp-sensor`), replies from its
last-known-response cache, refreshing that cache inline roughly every 30s (bounded
by curl's own timeout) rather than on every packet — see "Read path (desired-state)"
below for why that's fine as a single-threaded, single-process design.

`toadmail-hub` is a general-purpose host name, not specific to this project or to
central heating — it may run other things later.

## Why C

The target (ARMv6, 2012 hardware) can't run .NET — Microsoft dropped ARMv6 support
years ago. C keeps the toolchain simple and matches the rest of this repo's firmware
code.

## Why API Gateway + Lambda, not a direct SDK Invoke call

There's no official AWS SDK for C, only C++, and it's not clear that officially
supports ARMv6 either. Hand-rolling SigV4 request signing in C was judged too
fragile to maintain. A plain HTTPS POST (via libcurl) to API Gateway with an API key
avoids request signing entirely, at the cost of one extra AWS resource (API Gateway)
in front of the Lambda.

## Build setup

`build-pi.ps1` builds this by `scp`-ing sources to `toadmail-hub` and
running `cmake`/`gcc` there directly over `ssh` — deliberately a plain,
fully visible script rather than an IDE-managed remote build. A Visual
Studio Linux remote-build project (`.vcxproj`) was tried first and
abandoned 2026-08-31: the remote connection was unreliable independent of
actual network quality, the generated link command line was opaque and
didn't behave as its own project-file settings implied, and enabling
verbose build output produced no more detail. This is Pi-only code now —
there's no separate Windows build, so no platform split in the source
either.

Prerequisites on `toadmail-hub` itself (build happens on the real target,
not a cross-compiler sysroot, so its exact package versions matter):
`cmake`, `gcc`, `libcurl4-openssl-dev` (or equivalent).

Run from `udp-lambda-bridge/`:

```
.\build-pi.ps1
```

Uses password auth (`-RemotePassword`, defaulting to the stock Raspberry
Pi password) rather than SSH keys — deliberately not hardened, since
`toadmail-hub` is a home-LAN-only device; override `-RemoteUser`/
`-RemoteHost`/`-RemotePassword` for a different setup.

Once the build succeeds, the script also (re)installs the
`udp-lambda-bridge-pi` systemd service, enabled and (re)started — see
"Deploying as a service" below for the one-time setup that needs before
the very first run.

## Configuration

Four environment variables, required for the write path
(`CommandCentreClient.c`) and read path (`DesiredStateReader.c`) — no
config file, no values committed anywhere in this repo:

| Variable | Value |
|---|---|
| `WRITE_API_URL` | `write_api_invoke_url` output from `central-heating-on-cloud/infrastructure` |
| `WRITE_API_KEY` | `write_api_key_value` output (sensitive) from the same |
| `READ_API_URL` | `read_api_invoke_url` output from the same |
| `READ_API_KEY` | `read_api_key_value` output (sensitive) from the same |

If running interactively, `export` them in the shell before launching. For
the real deployment, they're read from `/etc/udp-lambda-bridge-pi.env` —
see "Deploying as a service" below.

## Deploying as a service

`udp-lambda-bridge-pi.service` (committed, no secrets in it) runs the
built binary under systemd: `Restart=always`, starts after networking is
up, and reads its environment from `/etc/udp-lambda-bridge-pi.env`.
`build-pi.ps1` installs/updates this service after every successful
build, via passwordless `sudo` (the Raspberry Pi OS default for the `pi`
user), and always enables and (re)starts it (`systemctl enable --now`).
An earlier version deliberately left it disabled and stopped instead, on
the theory that a build shouldn't fight with whatever you're currently
doing on the Pi — in practice that silently re-disabled the service on
every rebuild, which went unnoticed until a power blip rebooted the Pi
and the service didn't come back (it had only ever been started by hand,
never enabled), causing a real outage. Always enabling means a rebuild
can never leave it in a state that doesn't survive a reboot.

**One-time setup**, before the first `build-pi.ps1` run on a given Pi:
create `/etc/udp-lambda-bridge-pi.env` by hand over SSH, root-owned and
not world-readable, since it holds two API keys — this file is
deliberately not managed by this repo or the deploy script:

```
sudo tee /etc/udp-lambda-bridge-pi.env > /dev/null <<'EOF'
WRITE_API_URL=...
WRITE_API_KEY=...
READ_API_URL=...
READ_API_KEY=...
EOF
sudo chmod 600 /etc/udp-lambda-bridge-pi.env
```

A re-imaged SD card loses this file, so it has to be recreated by hand
again after any full Pi rebuild.

`50-persistent-journal.conf` (committed, no secrets) is installed the same
way, to `/etc/systemd/journald.conf.d/50-persistent-journal.conf`, on every
build — `Storage=persistent` so `journalctl` survives a reboot (not just
whatever's happened since the last one), capped at 200M/4 weeks so it
can't quietly fill the SD card. Before this, `/var/log/journal` existing on
disk wasn't actually enough on its own — `Storage=auto`'s default only
persists if that directory is already there *when journald itself starts*,
and on `toadmail-hub` it sat there empty for months without ever taking
effect. The filename's `50-` prefix matters: Raspberry Pi OS ships its own
`/usr/lib/systemd/journald.conf.d/40-rpi-volatile-storage.conf` forcing
`Storage=volatile` (to spare the SD card by default), and systemd merges
drop-ins from `/etc` and `/usr/lib` into one list sorted by filename across
both directories — ours has to sort after `40-` or the vendor default
silently wins, exactly as it did the first time this was deployed.
`build-pi.ps1` also runs `journalctl --flush` right after the restart -
`systemd-journal-flush.service` (the thing that actually migrates the live
journal from volatile `/run` to persistent `/var`) only runs once per
boot, so restarting journald with the new config isn't on its own enough
to take effect before the next reboot.

Useful commands once it's running:

```
systemctl status udp-lambda-bridge-pi
journalctl -u udp-lambda-bridge-pi -f
journalctl --list-boots
```

## Wifi reliability (toadmail-hub)

`toadmail-hub` (2012 Pi Model B, no onboard wifi) connects over a USB wifi
dongle (Ralink MT7601U) to SSID `You will be hacked`; `eth0` exists (a
built-in USB-Ethernet adapter) but has never had a cable run to it.

Weeks of symptoms that looked exactly like application-level bugs - "a
boost/hot-water request gets accepted but nothing happens, works on a
retry," and the bridge needing a manual reboot every so often - were
root-caused on 2026-12-19 to **wifi channel congestion**, not to any bug in
this bridge, the Lambda, or the Pico firmware (all independently checked
and ruled out first). The access point serving `You will be hacked` was
manually pinned to channel 6, the single most congested 2.4GHz channel on
site (the same AP's own primary SSID, a neighbor's printer SoftAP, and a
smart TV were all on it too). `dmesg` caught the live mechanism: `wlan0`
cycling through failed 802.11 auth/associate attempts for minutes at a
stretch - during which this bridge can't reach AWS *or* send UDP to the
Pico, regardless of how correct its own code is. Fixed by pinning the AP to
channel 11 instead (deliberately not left on Auto - channel 11 was already
confirmed clear by scanning first). Measured improvement was dramatic:
`/proc/net/wireless` link level -87dBm → -57dBm, quality 23 → 53 (out of a
max around 70), retries 776 → 0.

If bridge reliability regresses again, check the radio layer *first*,
before assuming a code regression - this class of problem is otherwise
indistinguishable from an application bug from the Pico/Lambda/app's point
of view:

```
nmcli device wifi list          # which channel, how congested, whose SSIDs
cat /proc/net/wireless          # link level/quality/retries right now
dmesg -T | grep wlan0           # live auth/associate cycling, if any
journalctl --list-boots         # needs 50-persistent-journal.conf (above) to span reboots
```

The AP in question is a DrayTek router, admin UI at `192.168.1.2`
(http/https both open) - not discoverable from either side via an
ARP/ping sweep, even a full sweep of the whole `/24` (it only ever showed
up via an IPv6 router-advertisement MAC, `00:1d:aa:...`); had to be read
off the device's own label in the end. A separate TP-Link at `192.168.1.1`
is the actual internet gateway - the DrayTek just bridges onto the same
flat L2 segment to provide `You will be hacked` (and its own primary SSID)
as an access point, which is also why every device on this network ends up
with an oddly broad `/16` netmask rather than `/24` (not itself a bug, just
a side effect of there being no real routing boundary between the two
address ranges in use).

## Read path (desired-state)

Single process, single thread, no `fork()`, no `pthread` — a plain
sequential loop. `OnResponseRequiredCallback` runs three steps in order on
every UDP reply cycle: `DesiredStateReader_Tick()`, then
`PostLatestStatusIfDue()`, then `DesiredStateReader_ReadCache()`.

`DesiredStateReader_Tick()` does nothing most of the time. Only when due
(mint a fresh presigned URL roughly every 6h, or immediately after a
401/403; fetch at most every 30s) does it make a blocking curl call
inline — conditional on `If-None-Match` against the last-seen ETag — and
update a plain in-memory buffer on an actual change. A `404` from S3 (no
desired state set yet) is treated as a valid "empty" state, not an error.

This replaces an earlier two-process design (a forked child running its
own loop, communicating with the parent via a cache file). That design
turned out to be the Pi hangs' prime suspect, so it was replaced outright
rather than root-caused further — a plain blocking call every ~30s,
bounded by curl's own timeout, is a world away from the original bug
(blocking on every single packet), and has no process/signal lifecycle to
get wrong.

## Status

UDP listener works (`UdpModule_ListenAndRespond` in `udp_io.c`). On every
reply cycle, the latest QUACK payload received from a Pico is posted
in-line to the Command Centre's write endpoint
(`CommandCentre_PostStatus`), at most once every 30s. The reply sent back
to the Pico is the latest desired-state text from the read path described
above.
