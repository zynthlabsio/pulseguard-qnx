/*
 * sensor.c - Simulated patient sensor for PulseGuard (QNX 8.0).
 *
 * Streams one physiological sample every 100 ms to the vitalsd
 * supervisor using native QNX message passing (MsgSend over the
 * connection obtained by open()ing /dev/vitals). Each sample carries
 * the sender's ClockCycles() value so the daemon can measure the true
 * sensor -> alarm-decision response time.
 *
 * Scenarios:
 *   demo   normal -> tachycardia -> recovery -> SpO2 desaturation ->
 *          recovery -> 4 s dropout (SENSOR LOST) -> normal   [default]
 *   tachy  heart-rate excursion only
 *   desat  SpO2 excursion only
 *   drop   signal dropout only
 *   normal steady physiology, no events
 *
 * Usage: sensor [--scenario NAME] [--duration SECONDS]
 *
 * Copyright (c) 2026 Zynth Labs. Released under the MIT License.
 */

#define _QNX_SOURCE 1   /* expose the full QNX API in the SDP headers */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <sys/neutrino.h>

#include "vitals.h"

static const double PI = 3.141592653589793;

static double frand(unsigned *seed)
{
    return rand_r(seed) / (double)RAND_MAX;
}

/*
 * Produce the physiology for time t (seconds). Sets *drop to 1 during
 * a simulated sensor dropout (no sample is sent at all).
 */
static void waveform(const char *scenario, double t, unsigned *seed,
                     double *hr, double *spo2, int *drop)
{
    *drop = 0;
    /* Slow respiratory modulation on top of resting values. */
    double h = 72.0 + 2.0 * sin(2.0 * PI * t / 15.0);
    double s = 98.0 + 0.3 * sin(2.0 * PI * t / 23.0);

    if (strcmp(scenario, "tachy") == 0) {
        if      (t >= 5  && t < 8)  h += (t - 5) / 3.0 * 65.0;
        else if (t >= 8  && t < 16) h += 65.0;
        else if (t >= 16 && t < 20) h += (1.0 - (t - 16) / 4.0) * 65.0;
    } else if (strcmp(scenario, "desat") == 0) {
        if      (t >= 5  && t < 9)  s -= (t - 5) / 4.0 * 13.0;
        else if (t >= 9  && t < 17) s -= 13.0;
        else if (t >= 17 && t < 22) s -= (1.0 - (t - 17) / 5.0) * 13.0;
    } else if (strcmp(scenario, "drop") == 0) {
        if (t >= 8 && t < 12) *drop = 1;
    } else if (strcmp(scenario, "demo") == 0) {
        if      (t >= 8  && t < 11) h += (t - 8) / 3.0 * 66.0;
        else if (t >= 11 && t < 18) h += 66.0;
        else if (t >= 18 && t < 22) h += (1.0 - (t - 18) / 4.0) * 66.0;
        else if (t >= 26 && t < 30) s -= (t - 26) / 4.0 * 13.0;
        else if (t >= 30 && t < 37) s -= 13.0;
        else if (t >= 37 && t < 42) s -= (1.0 - (t - 37) / 5.0) * 13.0;
        else if (t >= 46 && t < 50) *drop = 1;
    }
    /* scenario "normal": no events */

    h += (frand(seed) - 0.5) * 0.8;
    s += (frand(seed) - 0.5) * 0.2;
    if (s > 100.0) s = 100.0;
    *hr   = h;
    *spo2 = s;
}

int main(int argc, char **argv)
{
    const char *scenario = "demo";
    int duration_s = 60;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
            scenario = argv[++i];
        } else if (strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            duration_s = atoi(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s [--scenario demo|tachy|desat|"
                            "drop|normal] [--duration SECONDS]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }
    if (duration_s <= 0)
        duration_s = 60;

    int fd = open(VITALS_DEVICE_PATH, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "sensor: cannot open %s: %s\n"
                        "sensor: is vitalsd running?\n",
                VITALS_DEVICE_PATH, strerror(errno));
        return EXIT_FAILURE;
    }

    printf("sensor: streaming scenario '%s' for %d s (100 ms period)\n",
           scenario, duration_s);
    fflush(stdout);

    unsigned seed = 12345;
    uint64_t seq = 0;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);

    int ticks = duration_s * 10;
    for (int tick = 0; tick < ticks; tick++) {
        double t = tick / 10.0;
        double hr, spo2;
        int drop;
        waveform(scenario, t, &seed, &hr, &spo2, &drop);

        if (!drop) {
            vitals_sample_msg_t m;
            vitals_sample_reply_t r;
            memset(&m, 0, sizeof(m));
            m.type = VITALS_MSG_SAMPLE;
            m.hr_tenths   = (uint32_t)(hr * 10.0 + 0.5);
            m.spo2_tenths = (uint32_t)(spo2 * 10.0 + 0.5);
            m.seq         = ++seq;
            m.client_send_cycles = ClockCycles();
            if (MsgSend(fd, &m, sizeof(m), &r, sizeof(r)) == -1) {
                fprintf(stderr, "sensor: MsgSend failed: %s\n",
                        strerror(errno));
            } else if (tick % 10 == 0) {
                printf("sensor: t=%4.1fs  HR %5.1f bpm  SpO2 %5.1f %%  "
                       "-> supervisor state: %s\n",
                       t, hr, spo2, vitals_alarm_name(r.alarm));
                fflush(stdout);
            }
        } else if (tick % 10 == 0) {
            printf("sensor: t=%4.1fs  *** link down (simulated "
                   "dropout) ***\n", t);
            fflush(stdout);
        }

        /* Absolute-time pacing: no drift over the run. */
        next.tv_nsec += 100L * 1000 * 1000;
        if (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
    }

    close(fd);
    printf("sensor: done (%llu samples sent)\n",
           (unsigned long long)seq);
    return EXIT_SUCCESS;
}
