# QUACK — Query / Update / ACKnowledge

Wire format for UDP traffic between `pico-central-heating` and the hub
(`toadmail-hub`/`udp-lambda-bridge`, eventually backed by an AWS Lambda holding
desired state). Transport is the existing `NetworkIo` broadcast/unicast
mechanism (`network_io.c`) — QUACK only defines what goes *inside* the
payload.

Status: draft v0.1. Field list below matches what's been discussed so far;
gaps are marked TBD rather than guessed at.

## Encoding

- Payloads are null-terminated ASCII strings — same convention already used
  throughout `network_io.c` ("we are always sending/receiving null terminated
  strings").
- A message is one or more lines separated by `\n`.
- Each line is `<key> <value>`: the key is the first whitespace-delimited
  token, the value is everything after the first space to the end of the
  line (so values may themselves contain spaces — useful for things like a
  timestamp).

Example shape:

```
foo bar
example value
```

## Outbound: Pico → hub

Sent periodically (piggybacking on the existing timer-driven heartbeat in
`Common/CentralHeating.c`, e.g. `READTEMPERATURECOOKIE`).

| Key | Meaning |
|-----|---------|
| `boot-id` | Opaque token identifying this boot of the Pico — generated once at startup from the RTC (`boot-id-<ISO 8601 boot time>`) and held for the life of the running process. Changes on every reboot. |
| `uptime` | Seconds since boot |
| `time` | Current time, from the RTC, ISO 8601 (`YYYY-MM-DDTHH:MM:SS`, no timezone offset — the RTC is naive local time) |
| `temperature` | Hot water temperature |
| `fulfilled-state-id` | Id of the last desired state successfully applied (see below) |
| `hotwater` | Whether the Pico currently wants hot water on — the business-logic desired state (physical button, boost timer, or an applied `desired-state`). Distinct from `hw` below, which reflects the physical relay and can stay on briefly after `hotwater` goes to `off` during pump run-off. |
| `boiler` | Boiler output status — `on`/`off` |
| `z1`..`z5` | Zone input status — `on`/`off`, one line per zone |
| `hw` | Hot water actuator status — `on`/`off` (the physical relay; see `hotwater` above) |
| `o1`..`o6` | Actuator output status — `on`/`off`, one line per actuator |
| `zb1`..`zb5` | Milliseconds remaining on each zone's boost — `0` if that zone isn't currently boosted. Ground truth read back from this device's own clock at the moment the heartbeat is sent, not a guess by whatever's consuming this field. |
| `hwb` | Milliseconds remaining on the current hot-water boost — `0` if none is active. Same ground-truth idea as `zb1`..`zb5`. |
| `version` | Firmware version (`COMPILED_AT` in `CentralHeating.c`) |

Keys and values are both all lower-case, keys in kebab-case, consistently on
both directions of the protocol.

Sensors and outputs are human-readable, one line each, the same way the
e-paper screen already renders them (`AnimateScreen`/`TestAndDisplay` in
`Common/CentralHeating.c`) rather than packed into a bitmask:

```
hotwater on
boiler on
z1 on
z2 off
z3 on
z4 off
z5 off
hw on
o1 on
o2 off
o3 off
o4 off
o5 off
o6 off
zb1 0
zb2 0
zb3 1800000
zb4 0
zb5 0
hwb 0
```

(`z6`/`zonenc1`/`zonenc2` are unused inputs per `PicoEntryPoint.c` and aren't
emitted.)

All fields are sent as a single packet — one `\n`-joined payload per
heartbeat via `NetworkIo_Send`/`pSendNetworkPacket`, not split across
multiple sends. The full field list comfortably fits under the link MTU.

## Inbound: hub → Pico

Keys here are deliberately two letters, shorter than the outbound table's
style — unlike outbound (sent straight over UDP, no intermediary), this
block is first fetched and cached by `udp-lambda-bridge` from S3 (which
has no meaningful size pressure of its own) and only then relayed on to
the Pico over the same tiny local UDP hop as everything else. Every byte
here is budgeted against that hop specifically: `network_io.c`'s `on_recv`
caps a received UDP payload at 255 bytes (`char payload[256]`, null
terminated), which is the real ceiling — smaller than
`NETWORK_BUFFER_SIZE` in `Common/CentralHeating.c`, which is downstream of
it and never actually sees anything bigger than what already survived
that cap. A too-large inbound block doesn't error, it just gets silently
truncated by `pbuf_copy_partial`, usually losing `id` off the end — which
reads as "every command is being ignored," with no other symptom at all.

| Key | Meaning |
|-----|---------|
| `bi` | The boot this command targets — must match the Pico's own current `boot-id` (see the outbound table above) for the command to be actionable at all. A mismatch, including a command left over from before the Pico's last reboot, is silently treated as nothing to apply. |
| `hw` | The state the hub wants applied for hot water — see vocabulary below |
| `hwd` | Hot-water boost duration, in **milliseconds** — only meaningful when `hw` is `on`. `0`, or the key being absent entirely, means "no duration specified"; the Pico falls back to a fixed default (currently 30 minutes) rather than treating that as "boost for zero seconds". Three letters, not the usual two, so it can't be confused with `z1`..`z9`'s shape. |
| `z1`..`z5` | Per-zone temporary override duration, one line per zone — see "Zone boost" below |
| `id` | Opaque, fixed-width token identifying this *entire* inbound block (hot water + all 5 zone boosts, as one atomic snapshot — not one id per field) — a zero-padded epoch-millisecond timestamp followed directly by a GUID (no separator), assigned when the block is written (not necessarily an S3/bucket version id — may be *generated from* one, but the Pico shouldn't assume the two are interchangeable) |
| `ca` | Clock-adjust delta, in whole **seconds** (signed - positive means the Pico's clock is behind and should move forward). `0`, or the key being absent, means "no adjustment known." See "Clock sync" below - unlike every other field here, applying this is never automatic. |

Unknown keys are ignored rather than treated as an error, so the format can
grow without breaking older firmware.

### Backend-only bookkeeping, below `-o-`

Everything from a line reading exactly `-o-` onward is backend-only
bookkeeping the Pico has no use for: `desired-state-requested-at` and
`zone-boost-1-requested-at`..`zone-boost-5-requested-at`, each an ISO 8601
UTC timestamp of when the Lambda last set that field. They let the Lambda
expire an override that's sat unclaimed for longer than it could ever
still legitimately be in effect (e.g. requested just before the Pico went
offline) before it's ever written out again, rather than letting a stale
`on`/non-zero duration sit forever and get freshly re-applied the moment
the Pico catches up. See `DesiredStateDocument.ExpireStaleEntries` in
`central-heating-on-cloud`.

Since this tail never reaches the Pico — `udp-lambda-bridge`'s
`DesiredStateReader_Tick` (`DesiredStateReader.c`) cuts the cached document
off at `-o-` the moment it's fetched, before it's ever relayed over UDP —
it has no byte budget to respect and is deliberately left in full,
readable form (keys and timestamps both) for whenever a human is reading
the raw S3 object directly, rather than packed as tightly as the fields
above it.

### `desired-state` vocabulary

Hot water boost — the network equivalent of someone pressing the physical
hot water button (`StartHotWater()` in `Common/CentralHeating.c`). It's a
tri-state, not a boolean, because "the hub has no opinion" is meaningfully
different from "the hub actively wants it off":

| Value | Meaning |
|-------|---------|
| `none` | The hub isn't overriding anything — hot water is left to the Pico's own local state (physical button, existing boost timer) |
| `on` | The hub wants hot water boost switched on |
| `off` | The hub wants hot water boost switched off (e.g. "we think the water is hot enough") |

When `hw` is `on`, `hwd` carries how long to boost for, in milliseconds —
the same duration-not-timestamp reasoning as `z1`..`z5` below applies here
too. Omitting it (or sending `0`) falls back to a fixed default rather than
arming for no time at all.

### Zone boost

`z1`..`z5` each carry a duration in **milliseconds**,
not a timestamp: `0` (or absent) means "not boosted," any other value
means "force this zone's output on for this many milliseconds from when
this block is actually applied." Unlike hot water there's no tri-state —
a zone is either boosted for some stretch of time, or it isn't; there's
no separate "actively force off" state, since a non-boosted zone already
just follows its thermostat.

This is the network equivalent of a temporary comfort boost: "turn this
room's heating on for the next little while, whatever the thermostat
says." The boosted zone's output ORs with its physical thermostat input
(mirroring exactly how hot water's physical button and network boost
coexist via `provideHotwaterUntil`) rather than replacing it — so a zone
already called for heat by its own thermostat is unaffected, and a boost
on a satisfied zone simply forces it on for the remaining duration.

**Deliberately a duration, not an absolute until-timestamp.** An absolute
timestamp would be minted on the hub/Lambda's clock (UTC) and would have
to be compared against the Pico's own RTC — which is set by hand via the
button UI, with no NTP sync and no enforced timezone, so the two clocks
can silently disagree (e.g. by exactly one hour across a BST transition).
A duration sidesteps that entirely: the Pico applies it exactly once (the
same `boot-id` + highest-`desired-state-id`-wins gating as any other
write — see "Processing model" below) by adding it to its own current
time, exactly the way `StartHotWater()` already computes
`provideHotwaterUntil` via `AddSecondsToDateTime`. From that point on the
expiry check only ever compares the Pico's clock against itself.

**Expiry is Pico-owned, not hub-owned.** Once applied, the Pico reverts to
pure thermostat passthrough when its own clock passes the computed
until-time, the same way `provideHotwaterUntil` already works — the hub
doesn't need to send a follow-up "turn it off now" command, and the boost
runs for its full duration even if the hub/AWS becomes unreachable partway
through. Cancelling early is just a new block with that zone's value set
back to `0` (same `desired-state-id` versioning rules apply as to any
other write) — the Pico clears the zone's stored until-time rather than
leaving the old one to run out.

Zone numbering is the same `z1`..`z5` used in the outbound table — no
separate zone-id scheme. Room-name mapping (which zone is the living
room, etc.) is a display-only concern for whatever's calling this API;
nothing on the wire or in firmware knows zones by name.

### Clock sync

`ca` carries how many seconds the Pico's own RTC is currently believed to
be off by - the Lambda computes it from the Pico's own self-reported
`time` (outbound) against its own clock, converted to UK local time
(BST/GMT-aware), every time it writes the desired-state document for any
other reason (a zone boost, a hot-water override - there's no dedicated
write just for this). It is **not** applied automatically, unlike every
other field in this table.

**Deliberately a delta, not an absolute time**, for the same reason as
`z1`..`z5` above: an absolute time would have to be compared against the
Pico's own hand-set RTC. A delta sidesteps that, and tolerates sitting
unconsumed for a while, since RTC drift accumulates slowly - but see the
12-hour guard below for how far that tolerance actually goes.

**Applying it is a deliberate, local, physical action** - the "Sync
Clock" item under the Pico's own Set Clock menu, never triggered
remotely. Selecting it arms a 20-second window during which every
regular heartbeat/desired-state poll (already happening every second;
nothing new is sent to request this) gets evaluated by
`Common/ClockSyncGuard.c`'s `DecideClockSyncAction`, covered directly by
`CommonTests` since nothing can wait 12 real hours to exercise its
boundary on hardware or in the emulator. There's deliberately no
separate "a packet has actually arrived" check gating this - that was
tried first and found unreliable, since packets arrive roughly once a
second continuously regardless of content, making "has it arrived since
arming" nearly impossible to distinguish from noise. `hasSeenAnyDesiredState`
(below) already covers "nothing's ever come through at all" just as well.
Leaving the menu (Return) while still waiting cancels the attempt. This
is why `ca` is never auto-applied: a bad or stale value pushed down
automatically could silently throw off the heating schedule
(`ProcessHeating`'s time-of-day checks) with nobody at the device to
notice - requiring a physical button press bounds the blast radius to
"something someone did just now, standing at the panel."

**Two guards decide whether a given response is actually usable:**

- **Too old.** The Pico tracks, in RAM, the uptime (`pGetUptimeSeconds` -
  monotonic, untouched by `pSetRtc`, deliberately *not* the RTC this
  feature exists to fix) at which the desired-state `id` last actually
  changed. If nothing has changed in the last 12 hours - or nothing has
  been seen at all yet this boot - Sync Clock refuses, on the reasoning
  that a correction based on data this old isn't trustworthy enough to
  act on (e.g. returning the day after a reboot with no other activity
  in between). This also indirectly caps how large any single correction
  can be: there's no separate clamp on `ca`'s value, but real drift
  accumulates slowly, so 12 hours of it is still small.
- **Already applied.** The Pico also remembers the `id` it used for its
  last successful sync. `ca` only gets refreshed by the Lambda on a
  write, same as `id` - so if nothing else has written to the document
  since the last sync, attempting Sync Clock again would reapply the
  exact same delta a second time, overcorrecting. Seeing the same `id`
  again is rejected instead.

A rejection doesn't end the 20-second window early - it keeps
re-evaluating every tick, so an unrelated write landing mid-wait (e.g. a
zone boost toggled elsewhere while this screen is still open) can still
flip the result to a successful sync before time runs out. If it never
does, the window simply ends showing "Not synced" with whichever reason
was last decided - there's no separate generic timeout state, since by
that point there's always a concrete reason already in hand.

## Processing model

- Incoming packets are handled as they arrive, via the existing receive
  callback path (`on_recv` → `ReceiveDataFromNetwork`). There is no
  request/response coupling between what the Pico last sent and what it next
  receives; the two directions are independent.
- **Boot-id gate, checked first.** The Pico only acts on a desired-state
  block if its `boot-id` matches the Pico's own current `boot-id` — otherwise
  nothing is applied and `lastDesiredStateId`/`fulfilled-state-id` are left
  untouched, exactly as if the block were empty. This is what stops a
  command surviving a reboot: the bucket the hub serves is external state
  that persists across a Pico power cycle, but `boot-id` is a fresh,
  in-memory value generated at startup (see the outbound table), so a
  command written before the last reboot can never match the boot that's
  now running. A block with no `boot-id` at all (old-format, or an
  empty/404 bucket) fails this the same way, since it never matches a real
  `boot-id`. Only once this passes does the highest-id-wins check below run.
- **Highest id wins, not last received.** Because UDP can deliver packets out
  of order, the Pico keeps track of the highest `desired-state-id` it has
  applied so far. An incoming packet with a `desired-state-id` lower than
  (or equal to) that is a stale/reordered duplicate and is dropped without
  being applied. Comparison is a plain **string** compare, not numeric
  parsing — `desired-state-id` isn't a number, it's the fixed-width epoch
  prefix (which is what actually orders it) followed by a GUID tie-breaker.
  The fixed width is what makes string and numeric order agree on the part
  that matters; the GUID suffix is never itself compared for order, only
  used to disambiguate two ids landing in the same millisecond.
- Because UDP is unreliable and unordered, the hub is expected to keep
  resending the current desired state until it sees the matching
  `fulfilled-state-id` come back, rather than the Pico acknowledging a
  specific packet.

## Fulfilled-state acknowledgement

Best-effort — no dedicated out-of-band ack packet. `fulfilled-state-id`
simply rides along in the regular heartbeat like every other field, and
starts appearing (and updating) once the Pico has actually *applied* the
corresponding `desired-state` — not merely received or parsed it. Until
then, the field reflects whatever the last successfully applied id still is.
The hub is expected to keep resending the current desired state until it
observes that value come back, since there's no separate acknowledgement to
wait for.
