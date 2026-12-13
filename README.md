# qnx-act-once — Two blackouts, one dose

A controller on QNX 8.0 tells an actuator to deliver **one** dose (think infusion
pump, valve, press). Power can disappear at any instant, even twice in a row and
while the system is still recovering. **The dose must never be delivered twice.**

Everyone handles shutdown. This handles dying again while coming back to life.

## The function, in plain words

```
   DOSE n
     │
     ▼
 [1] write "PENDING n" to the journal, fsync      ◄── durable BEFORE anything moves
     │
     ▼
 [2] DELIVER n  ──────────────►  actuator  ──►  "WITNESS DOSE n"  ──►  outside the machine
     │                 ✂ power cut here = outcome UNKNOWN
     ▼
 [3] write "DONE n", fsync
```

After a reboot the controller replays its journal:

| journal ends with          | meaning                    | what the controller does                         |
|----------------------------|----------------------------|--------------------------------------------------|
| `DONE n` / nothing pending | clean                      | output armed after the stability window          |
| `PENDING n` without `DONE` | **outcome unknown**        | output stays **disarmed**; `n` and every later   |
|                            |                            | command are refused until an operator reconciles |
|                            |                            | `n` against the external witness                 |
| half-written record        | torn by the cut            | cut off; it never counted                        |

It does not guess. A naive retry would resend `n`; doing nothing would lose it.
Both are wrong for an actuator, so the uncertain state is made explicit and fenced.

**Power-stability gate:** at every boot the output starts disarmed and is armed
only after 5 s of continuous uptime, so a flickering supply cannot trigger anything.

## Result on real QNX 8.0 (QEMU x86_64), real power cuts (`kill -9` of QEMU)

`host/demo.sh`, cut the power the moment the dose leaves the machine, then cut it
again during recovery:

```
safe controller : 2 blackouts -> #42 delivered 1 time(s), then #43 delivered 1 time(s)
naive retry     : 2 blackouts -> #42 delivered 2 time(s)
```

The naive retry (`onced -U`) is kept in the code **deliberately wrong**, as the
negative control: same cuts, same machine, two doses.

`host/campaign.sh 20`: 20 power cuts at random moments (during a dose, during recovery,
while idle). After each reboot a command in doubt is reconciled only from the witness:

```
20 power cuts, 9 doses witnessed outside the VM, 0 delivered twice
4 reboots found a command in doubt, 4 resends refused,
reconciled from the witness: 3 delivered, 1 not delivered
```

Full transcripts: `docs/demo-transcript.txt`, `docs/campaign-transcript.txt` (SHA-256 in `docs/SHA256SUMS`).

## How QNX is used

| piece                | QNX mechanism                                                            | file                |
|----------------------|--------------------------------------------------------------------------|---------------------|
| process isolation    | controller, actuator and CLI are separate processes                     | `src/*.c`           |
| commands             | synchronous `MsgSend` / `MsgReceive` / `MsgReply`, `name_attach`/`name_open` | `src/proto.h`   |
| bounded waits        | `TimerTimeout` on send/reply (1 s) and on receive (100 ms gate tick)     | `src/onced.c`       |
| refusal by the actuator | `MsgError(EPERM)` while disarmed: the controller then journals ABORTED | `src/actuator.c`  |
| durability           | `fsync` of every journal record and of the parent directory, on the qnx6 power-safe filesystem (`/data`) | `src/journal.c` |
| external witness     | one line per dose on the serial port `/dev/ser1`, counted by the host    | `src/actuator.c`    |

A lost reply (timeout) is treated as **unknown**, not as failure: only an explicit
`EPERM` from the actuator proves nothing was delivered.

## Build and run

QNX SDP 8.0, target x86_64 (tested on a QEMU image made with `mkqnximage`).

```sh
source ~/qnx800/qnxsdp-env.sh
make            # onced, act_out, oncectl  (qcc, -Wall -Wextra -Werror)
make hosttest   # journal unit tests on the host (gcc)
```

On the target:

```sh
./act_out &                 # actuator, starts DISARMED, witness on /dev/ser1
./onced -H 3000 &           # controller (-s stable_ms, -H hold_ms, -j journal, -U unsafe)
./oncectl status
./oncectl dose 42
./oncectl reconcile 42 delivered     # or not_delivered
```

Demo and campaign with real power cuts (Linux host, QEMU):

```sh
VMDIR=path/to/mkqnximage/output/.. VMKEY=path/to/ssh_key host/demo.sh
VMDIR=... VMKEY=... host/campaign.sh 20
```

## Limitations (honest)

- The stability gate is a timer, not a real power sensor.
- The witness is the serial line seen by the host; a real device needs an
  independent sensor (flow meter, encoder) for reconciliation.
- `-H` (hold) is a demo knob that simulates the actuator's confirmation latency,
  so that the cut lands reliably inside the uncertain window.
- One command in flight at a time. This is a demonstration, not a certified
  medical or safety controller.

## A finding along the way

Our first power-cut campaign ran QEMU on the `.vmdk` image that `mkqnximage` produces.
After 8 cuts the VM no longer mounted any partition. The qnx6 data was intact: what
broke was the 512-byte VMDK *descriptor*, which QEMU rewrites when it opens the disk.
A `kill -9` at that moment leaves it unreadable. The scripts therefore attach the raw
extent (`output/disk-qemu`, `format=raw`). If you test power loss under QEMU, do the same:
the weak point can be the host's image format, not the target's filesystem.

## License

MIT — Stealth0x
