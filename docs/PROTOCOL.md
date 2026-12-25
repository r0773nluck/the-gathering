# Mixed multiplayer interoperability profile — draft 0.1

This document describes the supported subset of the existing mixed transport.
It is not a complete specification of every Soul Dial feature. The checked-in
code and tests are the executable reference for less common snapshot/revision
cases; independent ports must compare against them. The v5 envelope version and
the SDK release number are different. Do not replace v5 with `0.1.0` on the wire.

## Transport and envelope

ESP-NOW unencrypted broadcast on 2.4 GHz. Hosts created by this implementation
use channel 1. Idle joiners scan 1–11, then stay on the selected room's channel.
The application payload is exactly **28 bytes**, independent of C++ struct size.
Multi-byte integers are little endian. Life/counter totals use signed int16.

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 2 | `53 44` (`SD`) magic |
| 2 | 1 | Envelope version 5 |
| 3 | 1 | Message type |
| 4 | 1 | Message-specific flags |
| 5 | 2 | Room key / four-hex-digit room code |
| 7 | 4 | Logical sender ID |
| 11 | 2 | Sequence/session stamp; meaning depends on message |
| 13 | 5 | Session context; first three bytes identify room term, last two are message-specific |
| 18 | 9 | Message-specific body |
| 27 | 1 | XOR of bytes 0–26; XOR of all 28 bytes must be zero |

Reject invalid length, magic, version, checksum, unsupported types, out-of-room
contexts, out-of-range seats and stale revisions. The decoder recognizes type
numbers 1–35; recognition does not imply the state machine supports a type.
Type 33 remains explicitly unmapped and must not renew liveness. Wi-Fi credential,
DnD, Warhammer and custom game-type messages are outside this profile.

## Implemented message families

| Type | Family | Main purpose |
| --- | --- | --- |
| 1 / 7 | Hello / heartbeat | Physical peer and coordinator liveness |
| 2 | Host announcement | Room discovery before start |
| 3 / 4 / 14 | Join request / acceptance / rejection | Admission and recovery handshake |
| 5 | Full state | Seat owners, life, start/game metadata, snapshot completion |
| 8 | Leave | Departure notification |
| 9 / 19 | Resync / domain repair request | Recover authoritative baselines |
| 10 | Full counters | Counter initialization and snapshots |
| 11 | Intent | Counter setup/delta or pass-turn intent |
| 12 | Lobby event | Seat claim/ownership, game start and commander count |
| 13 | Lobby text | Player/deck labels in five-byte chunks |
| 15 | Timer state | Elapsed time and turn configuration, not a pass by itself |
| 16 / 17 / 18 / 20 | Domain value/commit/summary/snapshot | Revisioned absolute domain state |
| 27 | Game UUID | Room identity continuity across coordinator handoff |

### Admission

An announcement body starts with seat count, active seat and ownership mask;
mode 2 means lobby, mode 4 means started. The joiner sends type 3 for a chosen
announcement. A type 4 must target its stable device ID before it enters Joined.
The room assigns a session stamp and context. A type 12/flags 1 claim requests an
unused seat; only the coordinator can confirm ownership. Do not treat transport
send success as seat acceptance. One physical participant owns one seat here.
The coordinator reserves seat 0 for its player and accepts up to three peers.

Names use type 13, low-nibble flag 1; deck labels use flag 2. The high nibble is
the zero-based chunk index. Body: seat at 0, total byte length at 1, up to five
text bytes at 2–6. Names are at most 15 bytes, decks at most 27. The sending peer
must own the seat. Out-of-order/inconsistent lengths must not corrupt labels.

### Counter domains

| Type key | Meaning | Reference |
| --- | --- | --- |
| 0 | Poison | 255 |
| 1 | Energy | 255 |
| 2 | Experience | 255 |
| 10 | Commander A damage received from source | source seat 0–3 |
| 10 | Commander B damage received from source | source seat + 6 |
| 11–16 | White, Blue, Black, Red, Green, Colorless mana | 255 |
| 20 | Shared Storm | 255; canonical storage seat 0 |
| 254 | Life | API selector only; ordinary life domain on wire uses kind 1 |

Counter kind is generally `flags & 7`: 1 life, 2 per-seat counter, 3 shared
counter, 4 turn state, 6 turn configuration. Other flag bits have meaning: do
not discard them. For revisioned life/counter bodies, byte 0 is target seat;
bytes 1/2 are type/reference (zero for ordinary life); bytes 3/4 are revision;
bytes 5/6 are absolute desired value. Some intents carry an old value at 7/8
for coupling/reconciliation. Initial snapshot formats differ; use the codec.

Use modular 16-bit revision ordering, observing received revisions before
generating a new one. Repeating an absolute tuple/revision is repair, not another
increment. Source-specific commander values and life changes must not double
apply when matching commit/snapshot messages arrive in a different order.
Partner topology uses type 12/flags 8: body 0 source seat, body 1 commander count
1 or 2; remaining body bytes zero. Unknown counters are requested before edits.

### Turns

A Didget-style pass intent is type 11/flags 32: body 0 seat count, body 1 selected
seat, little-endian 1 at body 3; context 3/4 carries a stable intent revision.
Retransmissions reuse that revision. Do not create a new pass on every retry.

The coordinator's type 17/flags 20 turn commit has active seat at body 0,
constant 1 at body 1, revision at 3, active seat again at 5, and low native
round count at 7. Context 3/4 carries the high native round bits. Native round
count increments when crossing seat 0, not on each pass. Table turn ordinal is
`(round - 1) * seatCount + activeSeat + 1`, adjusted by the turn origin for a
mid-game enable. Personal turn count is derived/application state, not that
native round field. Repeated timer or turn commits never add a personal turn.

Configuration uses domain kind 6, body 1 equal to 1 when enabled or 65 when
disabled. The supported managed-room enable path selects the enabling seat and
resets the count to one. Timer configuration and authoritative turn commit must
agree before rendering turn controls. A timer frame alone cannot override a
newer committed active player. Native peers may pass on another player's behalf.

### Snapshots and repair

Snapshots include owners, names/decks, life, all supported counters, topology,
timer settings, UUID and a completion marker. Completion is type 5/flags 72 with
`F` at body 2 and a state hash at body 7. `Host::stateHash` defines the exact
ordered FNV-based fold; do not invent a different checksum or omit zero counters.
The host emits bounded snapshot steps and keeps newer turn notifications from
being starved by long snapshots. Resume uses the prior room term/stamp and
requests authoritative state for the same stable device and seat. Preserve all
other players' state while repairing one field.

### Soul Dial firmware 674f32b9 rooms

Static analysis of the 674f32b9 S3 application plus synthetic tests; hardware
interop is still being verified. The envelope is unchanged.

- A native room is in game from creation (room phase 4). The host never sends
  type 2. It beacons with HEARTBEAT type 7, flags 0x80, about every 8 s: body 0
  seats, 1 active seat, 2 host-owned mask, 3-4 room state hash, 5 phase (low
  nibble) with 0x80 when a seat is free. A lobby-phase type 2 carries free
  seats at 3, live peers at 4, phase/free at 5 and hash low^high at 6. The
  hash is the same fold as the snapshot completion (`Host::stateHash`).
- POWER_TIMING type 25 (host, flags = power mode, about 1/s): body 0 timing
  serial, 2 mode, 3-4 interval ms (1000), 5-6 window ms (60), 7-8 host time
  modulo interval. A joiner answers with flags 1. Not a room announcement.
- PEER_CAPS type 24, flags 1, about every 15 s: body 0-1 profile word, 2 bit 0
  option, 3 = 10, 4 = 1, 5-6 capability bits (native 0x01bf, 0x03bf or 0x07bf).
  Types 24 and 25 are stamped: sequence = room stamp, context 13-15 = term.
- Admission: a native host answers a fresh type 3 (zero context) with type 4
  even mid-game. If its game uses counter types above 15 it first requires
  the joiner's recorded caps to include 0x100, otherwise it sends type 14 to
  the joiner with body 7 = 0xf0. A joiner learns stamp/term from the host's
  type 24/25 and sends its caps before type 3. This library sends caps 0x0101.
- DOMAIN_DIGEST type 18 (joiner, stamped; captured on air 2026-12-25): one
  frame per value the joiner has touched, flags 0x10 | kind (1 life, 2
  counter, 3 shared), body 0 seat, 1 type, 2 reference, 3-4 revision, 5-6
  value, 7-8 room term; context 3-4 holds the high half of the host ID. A
  joined Dial starts sending these when it receives a host commit while its
  copy of the room differs, then repeats the set about every 12 s. With it,
  about every 5 s, it repeats its turn setting (17, flags 0x16): body 0 its
  active seat, 1 = 1 (enabled), 3-4 a rising revision. `Host` uses both after
  a restore (`Reconcile`): each value takes the peers' majority (ties to the
  newest revision) unless the host's own revision is newer than every report,
  and within 30 s of the restore a peer majority may move a lost turn forward.
  A restored host nudges its peers by repeating its own seat's life commit
  unchanged (same revision and value), which is not an edit.

## Optional DGMH coordinator extension, version 1

This is Didget's additional coordination layer, included here for third-party
implementations. It does not modify the native 28-byte envelope. Frames are
**52 bytes** and ignored by native Soul Dial peers.

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `DGMH` |
| 4 | 1 | Version 1 |
| 5 | 1 | Kind: 0 participant readiness, 1 coordinator lease, 2 release |
| 6 | 2 | Room key |
| 8 | 4 | Stable virtual room host ID |
| 12 | 2 | Session stamp |
| 14 | 3 | Room term |
| 17 | 1 | Complete-backup readiness, 0/1 |
| 18 | 4 | Physical sender ID |
| 22 | 4 | Physical coordinator ID |
| 26 | 4 | Coordinator generation |
| 30 | 4 | Reserved zero |
| 34 | 16 | Room UUID |
| 50 | 2 | Fletcher-style checksum of bytes 0–49 (`LeaseFrame::checksum`) |

Every 500 ms the coordinator sends a lease; compatible peers announce whether
their cache is ready. Timeout is 4000 ms; eligible peer freshness is 3500 ms.
Only complete, admitted, room/term/UUID-matching peers are candidates. Lowest
physical ID wins among eligible candidates; higher generation wins competing
leases, with lower coordinator ID breaking equal generations. Physical MAC
bindings remain important. The virtual room host ID stays stable across takeover.
Promotion republishes retained state with fresh revisions; it does not reapply
damage. A successor asks peers to repair/rejoin without losing their totals.

These are best-effort local leases, not a consensus or security protocol. Radio
partitions and simultaneous failures can disrupt games. Native Soul Dial hosts
do not announce these leases, so this mechanism must not be fabricated for their
rooms. See integration and compatibility documents for supported recovery scope.

## Evolution

Treat these meanings as the draft compatibility baseline. A future extension
needs its own version, explicit support discovery and behavior for older peers.
Unknown extensions must be ignored safely. Do not change existing envelope
bytes, commander references, room identity or turn encoding under the same
version. Publish known limitations and test results with every implementation.
