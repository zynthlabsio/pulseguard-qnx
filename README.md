# PulseGuard — a real-time patient-monitor alarm supervisor for QNX 8.0

**Category: Robotics & Medical** (QNX Global Hackathon)

A bedside patient monitor has one job it may never be late for: deciding,
within a bounded time, that a patient's vital signs have left their safe
limits — and proving it did so. PulseGuard is a small, complete monitoring
system that runs on **QNX 8.0** and is built entirely from the mechanisms
a real-time OS exists for:

* **`vitalsd`** — a supervisor daemon written as a native QNX **resource
  manager** owning `/dev/vitals`. A simulated sensor streams samples to
  it with **native message passing**; the daemon evaluates alarm limits
  with artefact-rejection (an excursion must persist for N consecutive
  samples, as in real monitors), notifies a waiting display client by
  completing a **held reply**, and runs a **timer-pulse watchdog** that
  raises `SENSOR LOST` within ~1 s if the sensor goes silent.
* **`sensor`** — a simulated patient: 10 Hz sample stream with
  respiratory modulation, measurement noise, and scripted clinical
  events (tachycardia, SpO₂ desaturation, signal dropout).
* **`monitor`** — the bedside display: live values via `devctl()`, an
  instant alarm banner via the held-reply channel, and, on exit, the
  supervisor's measured **sensor→decision response time** in
  microseconds, measured with `ClockCycles()` — not estimated.

Because the daemon measures its own response path on every sample, the
demo doesn't ask you to trust that it's fast. It prints the numbers:
typically tens of microseconds per decision on QEMU, with a hard count
of any missed acquisition deadlines.

## Why QNX, and why it matters

Alarm latency and jitter in a patient monitor are safety properties, not
performance niceties. On a general-purpose OS, the path from sensor
sample to alarm decision crosses schedulers and locks that make no
timing promises. On QNX, that path is a single message pass into a
`SCHED_FIFO` supervisor thread whose handler is short and bounded —
and PulseGuard *proves* the bound on every run by differencing
`ClockCycles()` across the message boundary. The same architecture —
isolated supervisor process, file-namespace interface, message-passing
clients that can crash without taking the supervisor down — is why QNX
is the foundation of real medical devices.

## Evidence of QNX use

This is not POSIX code with "QNX" in the README. The QNX-specific
mechanisms, and where they live:

| QNX technology | Where | Why |
|---|---|---|
| Resource manager (`resmgr_attach`, dispatch framework, iofunc) | `src/vitalsd.c` | Vitals supervision as a file (`/dev/vitals`): any client — even `cat` — can inspect it; clients are isolated processes |
| Native message passing (`MsgSend`/`MsgReply`) | `src/sensor.c`, `src/vitalsd.c`, `src/monitor.c` | The sample path and the alarm channel; synchronous, priority-inheriting, bounded |
| Held-reply notification | `src/vitalsd.c` (`VITALS_MSG_WAIT_ALARM`) | The display blocks in `MsgSend`; the daemon replies the instant the alarm state changes |
| Pulses + timers (`SIGEV_PULSE`, `timer_create`) | `src/vitalsd.c` | 100 ms watchdog tick on the dispatch channel drives sensor-loss detection |
| `procmgr_ability()` — `PROCMGR_AID_PATHSPACE`, `PROCMGR_AID_PUBLIC_CHANNEL` | `src/vitalsd.c` | The abilities the QNX documentation requires before `resmgr_attach()`; explicit, least-privilege setup |
| `SCHED_FIFO` priorities (`on -p`, `pthread_setschedparam`) | `src/vitalsd.c`, `scripts/demo-target.sh` | Sensor (60) > supervisor (50) > display: the acquisition path is never delayed by the consumer |
| `ClockCycles()` + syspage `cycles_per_sec` | all three programs | Cycle-accurate response-time measurement across the message boundary |

## Build and run

**QNX version:** QNX SDP **8.0.6** (QNX OS 8.0.0)
**Target:** QEMU x86_64 (no hardware required). The same sources build
for aarch64 — e.g. Raspberry Pi 5 — with `make TARGET=gcc_ntoaarch64`.
**Toolchain:** `qcc` from QNX SDP 8.0 (`gcc_ntox86_64` / `gcc_ntoaarch64`)
**Host:** Windows or Linux with QNX SDP 8.0 installed (free for
non-commercial use via QNX Everywhere) and `qemu-system-x86_64`.

### 1. Build the programs (host)

```sh
source ~/qnx800/qnxsdp-env.sh        # adjust path if your SDP lives elsewhere
cd pulseguard-qnx
make                                 # produces vitalsd, sensor, monitor
```

(On a Windows host, run the same commands in the SDP environment shell
or in WSL2 with the SDP installed there.)

### 2. Build a QNX 8.0 QEMU image (host, once)

In an empty directory (this walkthrough uses `~/qnxvm`):

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir ~/qnxvm && cd ~/qnxvm
ssh-keygen -t ed25519 -f ~/.ssh/id_ed25519    # skip if you already have one
mkqnximage --type=qemu --arch=x86_64 --ssh-ident=$HOME/.ssh/id_ed25519.pub --build
```

This produces `output/ifs.bin` and a disk image under `output/`
(~170 MB; do **not** install the 20 GB Quick Start image package —
building locally replaces it).

### 3. Boot the target (host)

```sh
scripts/run-qemu.sh ~/qnxvm
```

The script starts QEMU with user-mode networking (guest SSH forwarded
to host port 2222) and `-cpu max`, which the QNX kernel needs under
QEMU. Wait for the QNX banner and `Startup complete`. Leave this
terminal open; `Ctrl-A` then `X` quits QEMU. (`mkqnximage --run` also
boots the image, but its bridge networking often leaves the guest
unreachable from a laptop.)

### 4. Deploy and run the demo (host → target)

From the repository root, in a second terminal:

```sh
source ~/qnx800/qnxsdp-env.sh
scripts/deploy.sh                    # scp binaries to the target's /tmp
```

Then on the target (SSH in, or use the QEMU console):

```sh
sh /tmp/demo-target.sh
```

You will see, in order: the daemon start, a `cat /dev/vitals` text
snapshot, the sensor streaming, the monitor's live display, a
**HR HIGH** alarm as the simulated heart rate crosses 120 bpm, an alarm
clear, a **SpO2 LOW** alarm during desaturation, and finally
**SENSOR LOST** about a second after the sensor drops out. Press
`Ctrl-C` in the monitor to print the supervisor statistics — samples
processed, alarms raised, missed deadlines, and the measured
sensor→decision response time (last / max, in µs).

### SSH contingency

If `deploy.sh` cannot log in (the stock image's `sshd` needs its
`sshd-auth` helper in the image on some SDP builds), add the helper to
the image's IFS per the mkqnximage local-snippets mechanism and rebuild
with `mkqnximage --build`, or simply run everything from the QEMU
serial console: copy the binaries into the image with mkqnximage's
file-inclusion options and start them from `/proc/boot`. The demo
itself needs no network once the binaries are on the target.

### Try the pieces individually (on the target)

```sh
on -p 50 /tmp/vitalsd &              # supervisor
cat /dev/vitals                      # POSIX read() snapshot
on -p 60 /tmp/sensor --scenario tachy --duration 30 &
/tmp/monitor                         # display + held-reply alarms
/tmp/sensor --scenario drop --duration 20    # just the dropout event
slay vitalsd                         # stop the supervisor
```

Alarm limits are reconfigurable at run time through
`devctl(DCMD_VITALS_SET_LIMITS)` — see `include/vitals.h` for the
interface shared by all three programs.

## Project layout

```
include/vitals.h     shared interface: messages, devctls, data types
src/vitalsd.c        supervisor daemon (resource manager + messages + pulses)
src/sensor.c         simulated patient sensor (MsgSend sample stream)
src/monitor.c        bedside display (devctl polling + held-reply alarms)
scripts/run-qemu.sh  host: boot the QEMU target with SSH forwarding
scripts/deploy.sh    host: scp the binaries to the target
scripts/demo-target.sh  target: run the full demo in order
docs/                Devpost submission text and the demo video script
```

## License

MIT — see `LICENSE`.
