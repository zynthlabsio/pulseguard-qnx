# Demo video script — PulseGuard (target 2:30, hard limit 3:00)

Rules reminders: public YouTube upload, **under 3 minutes**, no
third-party trademarks or copyrighted music. Narration in English.
Record the QEMU console / SSH terminal at a readable font size
(terminal ≥ 120 cols). Everything below is one continuous terminal
session — rehearse once with a stopwatch before recording.

Prep before recording: QEMU booted (run-qemu.sh), binaries deployed,
terminal on the target open and empty. Start recording at a clean
prompt.

| Time | Screen action (exact commands) | Narration |
|---|---|---|
| 0:00–0:15 | Show title card / terminal with `uname -a` already typed; press Enter | "This is PulseGuard, a patient-monitor alarm supervisor running on QNX 8.0 — the real-time OS inside real medical devices. It doesn't just claim to be fast. It measures its own alarm latency, live." |
| 0:15–0:35 | `on -p 50 /tmp/vitalsd &` then `cat /dev/vitals` | "The supervisor is a native QNX resource manager. It owns /dev/vitals — any process, even cat, can read the patient's status as a file. The daemon itself runs at a fixed real-time priority." |
| 0:35–0:55 | `on -p 60 /tmp/sensor --scenario demo --duration 60 &` then `/tmp/monitor` | "The sensor streams ten samples a second using QNX message passing. The display polls the numbers — but the alarm path does not poll. It blocks on a message whose reply the supervisor holds until the alarm state changes." |
| 0:55–1:20 | Watch the monitor: HR climbs past 120 → **HR HIGH** banner appears | "Heart rate rising… past 120 — alarm. That decision was made inside the supervisor the moment the third confirming sample arrived, and the banner you just saw was the held reply completing. No polling delay." |
| 1:20–1:45 | HR recovers → **ALARM CLEARED**; SpO₂ falls → **SpO2 LOW** banner | "Recovery clears the alarm the same way. Now oxygen saturation drops below ninety — second alarm type, same bounded path." |
| 1:45–2:10 | Sensor prints "link down"; ~1 s later **SENSOR LOST** banner | "Now the sensor itself fails. A watchdog pulse ticks every hundred milliseconds inside the supervisor — about a second of silence, and the monitor raises SENSOR LOST. In a real ward, a dead sensor must never look like a healthy patient." |
| 2:10–2:35 | Press Ctrl-C in the monitor; statistics block prints; zoom/pause on the response-time line | "And here are the receipts: samples processed, alarms raised, zero missed deadlines — and the measured sensor-to-decision response time, in microseconds, timed with QNX's cycle counter across the message boundary." |
| 2:35–2:50 | Back to prompt; end card with repo URL | "PulseGuard: a complete monitoring architecture — resource manager, message passing, pulses, real-time priorities — in three small C programs, open source, running on QNX 8.0." |

## Recording checklist

- [ ] Total runtime rehearsed ≤ 2:50 (judges are not required to watch past 3:00)
- [ ] Terminal text legible at 1080p (increase font until the stats line is readable)
- [ ] No music, no third-party logos on screen
- [ ] Upload to YouTube as **Public**; paste the URL into the Devpost form
- [ ] The numbers quoted in narration match what is on screen in the final take
