/*
 * monitor.c - Bedside display client for PulseGuard (QNX 8.0).
 *
 * Demonstrates the three ways a client talks to the supervisor:
 *   1. devctl(DCMD_VITALS_GET_STATUS) polled at 4 Hz for the live
 *      numeric display,
 *   2. a dedicated thread blocked in MsgSend(VITALS_MSG_WAIT_ALARM):
 *      the daemon holds the reply until the alarm state changes, so
 *      the alarm banner appears the instant the supervisor decides -
 *      no polling latency on the alarm path,
 *   3. on exit (Ctrl-C), devctl(DCMD_VITALS_GET_STATS) prints the
 *      supervisor's measured response-time statistics, converted from
 *      ClockCycles() to microseconds with the syspage
 *      cycles_per_sec.
 *
 * A plain `cat /dev/vitals` also works - the daemon serves read()
 * with a text snapshot.
 *
 * Copyright (c) 2026 Zynth Labs. Released under the MIT License.
 */


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include <devctl.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

#include "vitals.h"

static volatile sig_atomic_t g_stop = 0;

static void on_sigint(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void *alarm_thread(void *arg)
{
    int fd = *(int *)arg;
    uint32_t last_alarm = VITALS_ALARM_NONE;

    for (;;) {
        vitals_wait_msg_t req;
        vitals_alarm_info_t info;
        memset(&req, 0, sizeof(req));
        req.type = VITALS_MSG_WAIT_ALARM;
        memset(&info, 0, sizeof(info));

        if (MsgSend(fd, &req, sizeof(req), &info, sizeof(info)) == -1) {
            if (errno == ECANCELED)
                continue;          /* replaced by a newer waiter */
            if (g_stop)
                return NULL;
            fprintf(stderr, "monitor: alarm wait failed: %s\n",
                    strerror(errno));
            sleep(1);
            continue;
        }
        if (info.alarm == last_alarm) {
            /* The daemon replies at once while an alarm is active;
             * only announce real state changes, and do not spin. */
            struct timespec ts = { 0, 100L * 1000 * 1000 };
            nanosleep(&ts, NULL);
            continue;
        }
        last_alarm = info.alarm;
        if (info.alarm == VITALS_ALARM_NONE) {
            printf("\n*** ALARM CLEARED - patient back within limits "
                   "(HR %u.%u bpm, SpO2 %u.%u %%) ***\n",
                   info.hr_tenths / 10, info.hr_tenths % 10,
                   info.spo2_tenths / 10, info.spo2_tenths % 10);
        } else {
            printf("\n*** ALARM: %s  (HR %u.%u bpm, SpO2 %u.%u %%) ***\n",
                   vitals_alarm_name(info.alarm),
                   info.hr_tenths / 10, info.hr_tenths % 10,
                   info.spo2_tenths / 10, info.spo2_tenths % 10);
        }
        fflush(stdout);
    }
    return NULL;
}

int main(void)
{
    int fd = open(VITALS_DEVICE_PATH, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "monitor: cannot open %s: %s\n"
                        "monitor: is vitalsd running?\n",
                VITALS_DEVICE_PATH, strerror(errno));
        return EXIT_FAILURE;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    pthread_t th;
    if (pthread_create(&th, NULL, alarm_thread, &fd) != 0) {
        perror("monitor: pthread_create");
        return EXIT_FAILURE;
    }

    const uint64_t cycles_per_sec = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    printf("PulseGuard monitor - live vitals (Ctrl-C for statistics)\n");
    fflush(stdout);

    uint32_t last_alarm = 0xFFFFFFFFu;
    for (int i = 0; !g_stop; i++) {
        vitals_status_t st;
        memset(&st, 0, sizeof(st));
        int rc = devctl(fd, DCMD_VITALS_GET_STATUS, &st, sizeof(st),
                        NULL);
        if (rc != EOK) {
            fprintf(stderr, "monitor: devctl GET_STATUS: %s\n",
                    strerror(rc));
            break;
        }
        if (st.alarm != last_alarm || (i % 4) == 0) {
            printf("[%7.1fs] HR %5.1f bpm   SpO2 %5.1f %%   state: %s\n",
                   (double)st.uptime_ns / 1e9,
                   st.hr_tenths / 10.0,
                   st.spo2_tenths / 10.0,
                   vitals_alarm_name(st.alarm));
            fflush(stdout);
            last_alarm = st.alarm;
        }
        struct timespec ts = { 0, 250L * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }

    vitals_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    int rc = devctl(fd, DCMD_VITALS_GET_STATS, &stats, sizeof(stats),
                    NULL);
    if (rc == EOK && cycles_per_sec != 0) {
        uint64_t last_us = stats.last_response_cycles * 1000000ULL
                           / cycles_per_sec;
        uint64_t max_us  = stats.max_response_cycles * 1000000ULL
                           / cycles_per_sec;
        printf("\nsupervisor statistics:\n"
               "  samples processed:    %" PRIu64 "\n"
               "  alarms raised:        %" PRIu64 "\n"
               "  missed deadlines:     %u (sample gaps > 150 ms)\n"
               "  sensor->decision response: last %" PRIu64 " us, "
               "max %" PRIu64 " us\n",
               stats.samples, stats.alarms_raised,
               stats.missed_deadlines, last_us, max_us);
    }

    close(fd);
    return EXIT_SUCCESS;
}
