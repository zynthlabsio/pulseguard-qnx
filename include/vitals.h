/*
 * vitals.h - Shared interface for PulseGuard, a real-time patient-monitor
 * alarm supervisor for QNX 8.0.
 *
 * Three programs share this header:
 *   vitalsd  - the supervisor daemon (a QNX resource manager owning
 *              /dev/vitals, plus native message and pulse handlers)
 *   sensor   - a simulated patient sensor that streams samples to the
 *              daemon with native QNX message passing (MsgSend)
 *   monitor  - a bedside display client that uses plain POSIX read(),
 *              devctl() and a blocking alarm-wait message
 *
 * Copyright (c) 2026 Zynth Labs. Released under the MIT License.
 */

#ifndef VITALS_H
#define VITALS_H

#include <stdint.h>
#include <sys/iomsg.h>      /* _IO_MAX: last reserved system msg type    */
#include <devctl.h>         /* __DIOF / __DIOT devctl command builders   */
#include <sys/dcmd_misc.h>  /* _DCMD_MISC command class                  */

#define VITALS_DEVICE_PATH "/dev/vitals"

/*
 * Custom native message types. A client open()s /dev/vitals (which gives
 * it a connection to the daemon's channel) and MsgSend()s these types;
 * the QNX dispatch layer routes them to the daemon's message handler,
 * while _IO_* messages on the same connection go to the resource
 * manager handlers. System message types occupy [0, _IO_MAX], so
 * custom types must be greater than _IO_MAX (QNX OS documentation,
 * "Identifying messages" / message_attach()).
 */
#define VITALS_MSG_SAMPLE     (_IO_MAX + 0x40)
#define VITALS_MSG_WAIT_ALARM (_IO_MAX + 0x41)

typedef enum {
    VITALS_ALARM_NONE = 0,
    VITALS_ALARM_HR_LOW,
    VITALS_ALARM_HR_HIGH,
    VITALS_ALARM_SPO2_LOW,
    VITALS_ALARM_SENSOR_LOST
} vitals_alarm_t;

static inline const char *vitals_alarm_name(uint32_t alarm)
{
    switch (alarm) {
    case VITALS_ALARM_NONE:        return "OK";
    case VITALS_ALARM_HR_LOW:      return "HR LOW";
    case VITALS_ALARM_HR_HIGH:     return "HR HIGH";
    case VITALS_ALARM_SPO2_LOW:    return "SpO2 LOW";
    case VITALS_ALARM_SENSOR_LOST: return "SENSOR LOST";
    default:                       return "UNKNOWN";
    }
}

/* One physiological sample, sensor -> daemon (VITALS_MSG_SAMPLE). */
typedef struct {
    uint16_t type;              /* VITALS_MSG_SAMPLE */
    uint16_t reserved;
    uint32_t hr_tenths;         /* heart rate, beats/min * 10   */
    uint32_t spo2_tenths;       /* SpO2, percent * 10           */
    uint64_t seq;               /* monotonically increasing     */
    uint64_t client_send_cycles;/* ClockCycles() taken just before MsgSend;
                                   the daemon differences it against its own
                                   ClockCycles() to measure the true
                                   sensor->alarm-decision response time */
} vitals_sample_msg_t;

typedef struct {
    uint32_t status;            /* EOK */
    uint32_t alarm;             /* vitals_alarm_t after this sample */
    uint64_t server_recv_cycles;
} vitals_sample_reply_t;

/* Alarm-wait request, monitor -> daemon (VITALS_MSG_WAIT_ALARM).
 * The daemon deliberately does NOT reply until the alarm state changes;
 * the blocked MsgSend() is the notification channel (classic QNX
 * held-reply pattern). */
typedef struct {
    uint16_t type;              /* VITALS_MSG_WAIT_ALARM */
    uint16_t reserved;
} vitals_wait_msg_t;

/* Reply delivered when the alarm state changes (or immediately, if an
 * alarm is already active when the wait starts). */
typedef struct {
    uint32_t alarm;             /* vitals_alarm_t */
    uint32_t hr_tenths;
    uint32_t spo2_tenths;
    uint64_t at_ns;             /* CLOCK_MONOTONIC ns of the change */
} vitals_alarm_info_t;

/* Binary snapshot returned by DCMD_VITALS_GET_STATUS and read by the
 * monitor's polling loop. */
typedef struct {
    uint32_t hr_tenths;
    uint32_t spo2_tenths;
    uint32_t alarm;             /* vitals_alarm_t */
    uint32_t reserved;
    uint64_t sample_seq;
    uint64_t uptime_ns;         /* CLOCK_MONOTONIC ns of the last sample */
} vitals_status_t;

/* Alarm thresholds, set with DCMD_VITALS_SET_LIMITS. */
typedef struct {
    uint32_t hr_low_tenths;     /* alarm below this heart rate   */
    uint32_t hr_high_tenths;    /* alarm above this heart rate   */
    uint32_t spo2_low_tenths;   /* alarm below this SpO2         */
    uint32_t confirm_samples;   /* consecutive violating samples
                                   required before an alarm fires
                                   (debounce against single-sample
                                   artefacts, as in real monitors) */
} vitals_limits_t;

/* Counters returned by DCMD_VITALS_GET_STATS. Response times are raw
 * ClockCycles() deltas; divide by the QNX syspage cycles_per_sec to
 * get seconds. */
typedef struct {
    uint64_t samples;
    uint64_t alarms_raised;
    uint64_t last_response_cycles;
    uint64_t max_response_cycles;
    uint32_t missed_deadlines;  /* inter-sample gaps > 150 ms at a
                                   nominal 100 ms sample period */
    uint32_t reserved;
} vitals_stats_t;

#define DCMD_VITALS_GET_STATUS __DIOF(_DCMD_MISC, 1, vitals_status_t)
#define DCMD_VITALS_SET_LIMITS __DIOT(_DCMD_MISC, 2, vitals_limits_t)
#define DCMD_VITALS_GET_STATS  __DIOF(_DCMD_MISC, 3, vitals_stats_t)

#endif /* VITALS_H */
