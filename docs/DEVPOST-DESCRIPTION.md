# Devpost submission text — PulseGuard (ready to paste)

**Project name:** PulseGuard
**Tagline:** A real-time patient-monitor alarm supervisor for QNX 8.0 that
measures — and prints — its own alarm latency.
**Category:** Robotics & Medical
**Built with:** QNX SDP 8.0.6, QNX OS 8.0.0, qcc (gcc_ntox86_64), C11,
QEMU x86_64, resource managers, native message passing, pulses,
procmgr abilities, SCHED_FIFO

---

## Description (paste into the Devpost description field)

### Inspiration

A patient monitor's most important feature is not its screen — it is the
guarantee that when a heart rate crosses a dangerous limit, the alarm
decision happens within a bounded, provable time. We wanted to build the
smallest complete monitoring system that takes that guarantee seriously,
on the OS that real medical devices use, and that *shows its timing
receipts* instead of asking to be trusted.

### What it does

PulseGuard is a three-process vital-signs monitoring system running on
QNX 8.0 (QEMU x86_64):

* **vitalsd**, the supervisor, is a native QNX resource manager owning
  `/dev/vitals`. It receives physiological samples, evaluates alarm
  limits with artefact rejection (an excursion must persist for 3
  consecutive samples before it alarms — the same debounce real
  monitors use against motion artefacts), and supervises the sensor
  itself: a 100 ms timer-pulse watchdog raises **SENSOR LOST** within
  about a second of a dropout.
* **sensor** simulates a patient at 10 samples/second: resting
  physiology with respiratory modulation and noise, plus scripted
  clinical events — tachycardia, SpO₂ desaturation, and a 4-second
  signal dropout.
* **monitor** is the bedside display. It polls status with `devctl()`
  for the numeric readout, while a second thread blocks in a
  `MsgSend()` whose reply the daemon *holds* until the alarm state
  changes — so the alarm banner appears the instant the decision is
  made, with no polling delay on the alarm path.

On exit, the monitor prints the supervisor's statistics: samples
processed, alarms raised, missed acquisition deadlines, and the
**measured sensor→decision response time** (last and max, in
microseconds). The measurement is real: the sensor stamps each sample
with `ClockCycles()` just before `MsgSend()`, and the daemon
differences it against its own `ClockCycles()` on receipt — a
cycle-accurate timing of the exact path an alarm travels.

### How we built it

One shared header (`include/vitals.h`) defines the whole interface:
the custom native message types, the `devctl` commands
(`DCMD_VITALS_GET_STATUS / SET_LIMITS / GET_STATS`), and the data
structures. The daemon is a single dispatch loop —
`dispatch_create_channel` + `resmgr_attach` + `message_attach` +
`pulse_attach` — so resource-manager I/O, sensor messages, alarm waits
and watchdog pulses are all handled in one thread with no locks, and
the decision path stays short and bounded. Before attaching, the
daemon explicitly enables the abilities the QNX documentation requires
for a resource manager (`PROCMGR_AID_PATHSPACE`,
`PROCMGR_AID_PUBLIC_CHANNEL`) via `procmgr_ability()`, and runs under
`SCHED_FIFO`; the sensor runs at a higher FIFO priority than the
supervisor, which runs above the display, so acquisition is never
delayed by its consumer. Everything builds with one `make` using
`qcc -Vgcc_ntox86_64` from QNX SDP 8.0.6, and runs on a locally built
`mkqnximage` QEMU image.

**Evidence of QNX use** (files to check): the resource manager,
message and pulse handlers in `src/vitalsd.c`; the `MsgSend` sample
stream in `src/sensor.c`; the held-reply alarm wait and
`ClockCycles()`/syspage statistics conversion in `src/monitor.c`; the
message/devctl contract in `include/vitals.h`.

### Challenges

Getting the QEMU target workflow right on a laptop (user-mode
networking instead of the default bridge mode, `-cpu max` so the
kernel boots, SSH key in the image) took longer than any of the code.
The held-reply alarm channel also needs care: the daemon must answer a
wait immediately if an alarm is already active, and cancel a stale
waiter if a second display connects.

### What we learned

How much of a "real-time system" is architecture rather than code size:
one dispatch thread, synchronous message passing, and priorities
assigned by *who must never wait* gave us bounded alarm latency we
could measure in microseconds — and the discipline of stamping every
sample with `ClockCycles()` turned "it's real-time" from a claim into
a number printed on screen.

### What's next

A second sensor channel (ECG waveform streaming), alarm escalation
policies (severity tiers with different confirmation counts), and a
Raspberry Pi 5 build — the same sources already compile for
`gcc_ntoaarch64`.

---

## "How does it use QNX?" short field (if the form asks separately)

PulseGuard is built from QNX 8.0's native mechanisms: a resource
manager (`/dev/vitals`) using the dispatch framework and iofunc, native
message passing (`MsgSend`/`MsgReply`) for the sensor stream and a
held-reply alarm channel, timer pulses for the sensor-loss watchdog,
`procmgr_ability()` pathspace/public-channel abilities, `SCHED_FIFO`
priorities, and `ClockCycles()` for cycle-accurate latency measurement.
It builds with QNX SDP 8.0.6 (`qcc -Vgcc_ntox86_64`) and runs on QNX
OS 8.0.0 under QEMU.
