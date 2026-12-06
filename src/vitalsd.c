/*
 * vitalsd.c - PulseGuard supervisor daemon for QNX 8.0.
 *
 * A single-threaded QNX resource manager that owns /dev/vitals and
 * supervises a simulated patient's vital signs in real time:
 *
 *   - POSIX file interface:  cat /dev/vitals  prints a text snapshot.
 *   - devctl() interface:    binary status, statistics, and run-time
 *                            reconfiguration of the alarm limits.
 *   - Native messages:       sensors stream samples with MsgSend();
 *                            a monitor blocks in MsgSend() waiting for
 *                            the daemon to reply when the alarm state
 *                            changes (held-reply notification).
 *   - Timer pulse:           a 100 ms watchdog pulse on the same
 *                            dispatch channel detects a silent sensor
 *                            and raises SENSOR LOST within ~1 s.
 *
 * Everything is handled in one dispatch loop, so the shared state
 * needs no locks, and the alarm decision path (sample arrival ->
 * evaluate -> reply / notify) is short and bounded - which is what
 * lets the daemon report its true response time in ClockCycles().
 *
 * QNX-specific technologies used (see README "Evidence of QNX use"):
 *   resmgr_attach / dispatch framework, iofunc defaults, native
 *   message passing, pulses, procmgr abilities (pathspace +
 *   public channel, per the QNX documentation for resmgr_attach),
 *   SCHED_FIFO priorities, ClockCycles() timing.
 *
 * Copyright (c) 2026 Zynth Labs. Released under the MIT License.
 */

/* No feature-test macros and no RESMGR_OCB_T define: on QNX 8.0 the
 * working pattern (verified against projects that build with SDP
 * 8.0) is to include <sys/iofunc.h> first, let <sys/dispatch.h> pull
 * in <sys/resmgr.h>, and type the handlers with iofunc_ocb_t
 * directly. Defining RESMGR_OCB_T ourselves made the SDP headers
 * reject iofunc_ocb_t as an unknown type. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/iofunc.h>   /* first QNX header (see note above) */
#include <sys/dispatch.h> /* pulls in <sys/resmgr.h> itself */
#include <sys/neutrino.h>
#include <sys/iomsg.h>
#include <sys/procmgr.h>
#include <sys/siginfo.h>

#include "vitals.h"

#define WATCHDOG_PULSE_CODE  (_PULSE_CODE_MINAVAIL + 4)
#define WATCHDOG_PERIOD_NS   (100LL * 1000 * 1000)   /* 100 ms tick      */
#define SENSOR_TIMEOUT_NS    (1000LL * 1000 * 1000)  /* 1 s of silence   */
#define JITTER_LIMIT_NS      (150LL * 1000 * 1000)   /* > 1.5 periods    */
#define DAEMON_PRIORITY      50                      /* SCHED_FIFO       */

typedef struct {
    vitals_limits_t limits;
    vitals_status_t status;
    vitals_stats_t  stats;
    int64_t  last_sample_ns;      /* CLOCK_MONOTONIC ns of last sample */
    uint64_t last_sample_cycles;
    int      have_sample;
    vitals_alarm_t candidate;     /* alarm currently being confirmed   */
    uint32_t candidate_count;
    int      waiter_rcvid;        /* held WAIT_ALARM reply, -1 = none  */
    char     text[512];           /* read() snapshot buffer            */
} state_t;

static state_t g;

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

/* ------------------------------------------------------------------ */
/* Alarm core                                                          */
/* ------------------------------------------------------------------ */

static vitals_alarm_t evaluate(uint32_t hr_tenths, uint32_t spo2_tenths)
{
    if (hr_tenths   > g.limits.hr_high_tenths)  return VITALS_ALARM_HR_HIGH;
    if (hr_tenths   < g.limits.hr_low_tenths)   return VITALS_ALARM_HR_LOW;
    if (spo2_tenths < g.limits.spo2_low_tenths) return VITALS_ALARM_SPO2_LOW;
    return VITALS_ALARM_NONE;
}

static void notify_waiter(void)
{
    if (g.waiter_rcvid >= 0) {
        vitals_alarm_info_t info;
        memset(&info, 0, sizeof(info));
        info.alarm       = g.status.alarm;
        info.hr_tenths   = g.status.hr_tenths;
        info.spo2_tenths = g.status.spo2_tenths;
        info.at_ns       = (uint64_t)now_ns();
        (void)MsgReply(g.waiter_rcvid, EOK, &info, sizeof(info));
        g.waiter_rcvid = -1;
    }
}

static void set_alarm(vitals_alarm_t alarm)
{
    if ((vitals_alarm_t)g.status.alarm == alarm)
        return;
    g.status.alarm = (uint32_t)alarm;
    if (alarm != VITALS_ALARM_NONE)
        g.stats.alarms_raised++;
    notify_waiter();
}

static void handle_sample(const vitals_sample_msg_t *m, int rcvid)
{
    const int64_t  recv_ns     = now_ns();
    const uint64_t recv_cycles = ClockCycles();
    vitals_sample_reply_t reply;

    /* True sensor->decision response time: both sides read the same
     * ClockCycles() counter on the same node. */
    if (m->client_send_cycles != 0 && recv_cycles >= m->client_send_cycles) {
        uint64_t resp = recv_cycles - m->client_send_cycles;
        g.stats.last_response_cycles = resp;
        if (resp > g.stats.max_response_cycles)
            g.stats.max_response_cycles = resp;
    }

    /* Sample-period jitter: at a nominal 100 ms period, a gap over
     * 150 ms means the acquisition deadline was missed. A gap past
     * the sensor timeout is a dropout, not jitter - the watchdog
     * raises SENSOR LOST for it, so it is not counted twice. */
    if (g.have_sample &&
        (recv_ns - g.last_sample_ns) > JITTER_LIMIT_NS &&
        (recv_ns - g.last_sample_ns) <= SENSOR_TIMEOUT_NS)
        g.stats.missed_deadlines++;

    g.last_sample_ns     = recv_ns;
    g.last_sample_cycles = recv_cycles;
    g.have_sample        = 1;
    g.status.hr_tenths   = m->hr_tenths;
    g.status.spo2_tenths = m->spo2_tenths;
    g.status.sample_seq  = m->seq;
    g.status.uptime_ns   = (uint64_t)recv_ns;
    g.stats.samples++;

    /* Debounce: an alarm (or its clearing) must persist for
     * confirm_samples consecutive samples before it fires, exactly
     * like the artefact rejection in a real patient monitor. */
    vitals_alarm_t raw = evaluate(m->hr_tenths, m->spo2_tenths);
    if (raw == g.candidate) {
        g.candidate_count++;
    } else {
        g.candidate       = raw;
        g.candidate_count = 1;
    }
    if (g.candidate_count >= g.limits.confirm_samples)
        set_alarm(g.candidate);

    memset(&reply, 0, sizeof(reply));
    reply.status             = EOK;
    reply.alarm              = g.status.alarm;
    reply.server_recv_cycles = recv_cycles;
    (void)MsgReply(rcvid, EOK, &reply, sizeof(reply));
}

/* ------------------------------------------------------------------ */
/* Dispatch handlers: native messages and pulses                       */
/* ------------------------------------------------------------------ */

static int msg_handler(message_context_t *ctp, int code,
                       unsigned flags, void *handle)
{
    (void)flags;
    (void)handle;

    switch (code) {
    case VITALS_MSG_SAMPLE:
        handle_sample((const vitals_sample_msg_t *)ctp->msg, ctp->rcvid);
        return _RESMGR_NOREPLY;   /* handle_sample() already replied */

    case VITALS_MSG_WAIT_ALARM:
        if (g.status.alarm != VITALS_ALARM_NONE) {
            /* Alarm already active: answer immediately. */
            vitals_alarm_info_t info;
            memset(&info, 0, sizeof(info));
            info.alarm       = g.status.alarm;
            info.hr_tenths   = g.status.hr_tenths;
            info.spo2_tenths = g.status.spo2_tenths;
            info.at_ns       = (uint64_t)now_ns();
            (void)MsgReply(ctp->rcvid, EOK, &info, sizeof(info));
        } else {
            /* Hold the reply until the alarm state changes. A second
             * waiter replaces the first (the first is cancelled). */
            if (g.waiter_rcvid >= 0)
                (void)MsgReply(g.waiter_rcvid, ECANCELED, NULL, 0);
            g.waiter_rcvid = ctp->rcvid;
        }
        return _RESMGR_NOREPLY;

    default:
        return ENOSYS;
    }
}

static int pulse_handler(message_context_t *ctp, int code,
                         unsigned flags, void *handle)
{
    (void)ctp;
    (void)flags;
    (void)handle;

    if (code == WATCHDOG_PULSE_CODE) {
        /* A silent sensor is itself an alarm condition in a real
         * monitor ("leads off" / no signal). */
        if (g.have_sample &&
            g.status.alarm != VITALS_ALARM_SENSOR_LOST &&
            (now_ns() - g.last_sample_ns) > SENSOR_TIMEOUT_NS) {
            set_alarm(VITALS_ALARM_SENSOR_LOST);
        }
    }
    return EOK;
}

/* ------------------------------------------------------------------ */
/* Resource manager handlers: read() and devctl()                      */
/* ------------------------------------------------------------------ */

static void format_text(void)
{
    snprintf(g.text, sizeof(g.text),
             "PulseGuard vitals supervisor\n"
             "state:       %s\n"
             "heart rate:  %u.%u bpm\n"
             "SpO2:        %u.%u %%\n"
             "samples:     %" PRIu64 " (last seq %" PRIu64 ")\n"
             "alarms:      %" PRIu64 " raised, %u missed deadlines\n"
             "limits:      HR %u.%u..%u.%u bpm, SpO2 >= %u.%u %%, "
             "confirm %u samples\n",
             vitals_alarm_name(g.status.alarm),
             g.status.hr_tenths / 10, g.status.hr_tenths % 10,
             g.status.spo2_tenths / 10, g.status.spo2_tenths % 10,
             g.stats.samples, g.status.sample_seq,
             g.stats.alarms_raised, g.stats.missed_deadlines,
             g.limits.hr_low_tenths / 10, g.limits.hr_low_tenths % 10,
             g.limits.hr_high_tenths / 10, g.limits.hr_high_tenths % 10,
             g.limits.spo2_low_tenths / 10, g.limits.spo2_low_tenths % 10,
             g.limits.confirm_samples);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg,
                   iofunc_ocb_t *ocb)
{
    int nonblock = 0;
    int status = iofunc_read_verify(ctp, msg, ocb, &nonblock);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;    /* plain sequential reads only */

    if (ocb->offset == 0)
        format_text();

    size_t len = strlen(g.text);
    if (ocb->offset >= (off_t)len) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }
    size_t avail = len - (size_t)ocb->offset;
    size_t n = avail < (size_t)msg->i.nbytes ? avail
                                             : (size_t)msg->i.nbytes;
    ctp->iov->iov_base = g.text + ocb->offset;
    ctp->iov->iov_len  = n;
    ocb->offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, (int)n);
    return _RESMGR_NPARTS(1);
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg,
                     iofunc_ocb_t *ocb)
{
    void *data = _DEVCTL_DATA(msg->i);
    (void)ocb;

    switch (msg->i.dcmd) {
    case DCMD_VITALS_GET_STATUS:
        memcpy(data, &g.status, sizeof(g.status));
        msg->o.nbytes = (int)sizeof(g.status);
        return _RESMGR_PTR(ctp, &msg->o,
                           sizeof(msg->o) + sizeof(g.status));

    case DCMD_VITALS_GET_STATS:
        memcpy(data, &g.stats, sizeof(g.stats));
        msg->o.nbytes = (int)sizeof(g.stats);
        return _RESMGR_PTR(ctp, &msg->o,
                           sizeof(msg->o) + sizeof(g.stats));

    case DCMD_VITALS_SET_LIMITS: {
        if (msg->i.nbytes < (int)sizeof(vitals_limits_t))
            return EINVAL;
        vitals_limits_t lim = *(const vitals_limits_t *)data;
        if (lim.confirm_samples == 0)
            lim.confirm_samples = 1;
        if (lim.confirm_samples > 100)
            lim.confirm_samples = 100;
        g.limits = lim;
        g.candidate_count = 0;   /* re-confirm under the new limits */
        msg->o.nbytes = 0;
        return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
    }

    default:
        return ENOSYS;
    }
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    memset(&g, 0, sizeof(g));
    g.limits.hr_low_tenths    = 400;    /* 40.0 bpm  */
    g.limits.hr_high_tenths   = 1200;   /* 120.0 bpm */
    g.limits.spo2_low_tenths  = 900;    /* 90.0 %    */
    g.limits.confirm_samples  = 3;
    g.waiter_rcvid            = -1;

    /*
     * QNX security model: a resource manager must explicitly enable
     * the abilities resmgr_attach() needs - PROCMGR_AID_PATHSPACE to
     * register /dev/vitals in the pathname space and
     * PROCMGR_AID_PUBLIC_CHANNEL for the public channel other
     * processes connect to (QNX OS documentation, "resmgr_attach()").
     */
    int arc = procmgr_ability(0, PROCMGR_AID_PATHSPACE,
                              PROCMGR_AID_PUBLIC_CHANNEL,
                              PROCMGR_AID_EOL);
    if (arc != EOK && arc != ENOSYS) {
        /* ENOSYS: this kernel has no ability policy to grant against;
         * resmgr_attach() below is then the arbiter. */
        fprintf(stderr, "vitalsd: warning: procmgr_ability() failed: %s\n",
                strerror(arc));
    }

    /* Alarm evaluation is the hot path: run it under SCHED_FIFO. */
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = DAEMON_PRIORITY;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        fprintf(stderr, "vitalsd: warning: cannot set SCHED_FIFO %d: %s\n",
                DAEMON_PRIORITY, strerror(errno));
    }

    dispatch_t *dpp = dispatch_create_channel(-1, _NTO_CHF_UNBLOCK |
                                                  _NTO_CHF_DISCONNECT);
    if (dpp == NULL) {
        perror("vitalsd: dispatch_create_channel");
        return EXIT_FAILURE;
    }

    static resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max   = 1;
    rattr.msg_max_size = 4096;

    static resmgr_connect_funcs_t connect_funcs;
    static resmgr_io_funcs_t      io_funcs;
    static iofunc_attr_t          attr;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read   = io_read;
    io_funcs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);

    if (resmgr_attach(dpp, &rattr, VITALS_DEVICE_PATH, _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &attr) == -1) {
        perror("vitalsd: resmgr_attach");
        return EXIT_FAILURE;
    }

    if (message_attach(dpp, NULL, VITALS_MSG_SAMPLE, VITALS_MSG_WAIT_ALARM,
                       msg_handler, NULL) == -1) {
        perror("vitalsd: message_attach");
        return EXIT_FAILURE;
    }
    if (pulse_attach(dpp, 0, WATCHDOG_PULSE_CODE, pulse_handler,
                     NULL) == -1) {
        perror("vitalsd: pulse_attach");
        return EXIT_FAILURE;
    }

    /*
     * Watchdog: a periodic timer delivers a pulse to our own dispatch
     * channel. The connection is a side channel to the dispatch loop
     * obtained with message_connect() - the documented way to target
     * SIGEV_PULSE at a dispatch channel from the owning process.
     * (Opening our own device path with open() fails here: a resource
     * manager cannot resolve its own registered pathname.)
     */
    int self_coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (self_coid >= 0) {
        struct sigevent ev;
        timer_t timerid;
        SIGEV_PULSE_INIT(&ev, self_coid, SIGEV_PULSE_PRIO_INHERIT,
                         WATCHDOG_PULSE_CODE, 0);
        if (timer_create(CLOCK_MONOTONIC, &ev, &timerid) == 0) {
            struct itimerspec it;
            memset(&it, 0, sizeof(it));
            it.it_value.tv_nsec    = WATCHDOG_PERIOD_NS;
            it.it_interval.tv_nsec = WATCHDOG_PERIOD_NS;
            (void)timer_settime(timerid, 0, &it, NULL);
        } else {
            fprintf(stderr, "vitalsd: warning: timer_create: %s\n",
                    strerror(errno));
        }
    } else {
        fprintf(stderr, "vitalsd: warning: message_connect failed: %s\n",
                strerror(errno));
    }

    printf("vitalsd: %s ready - HR alarm < %u.%u or > %u.%u bpm, "
           "SpO2 < %u.%u %%, confirm %u samples, watchdog %lld ms\n",
           VITALS_DEVICE_PATH,
           g.limits.hr_low_tenths / 10, g.limits.hr_low_tenths % 10,
           g.limits.hr_high_tenths / 10, g.limits.hr_high_tenths % 10,
           g.limits.spo2_low_tenths / 10, g.limits.spo2_low_tenths % 10,
           g.limits.confirm_samples,
           (long long)(SENSOR_TIMEOUT_NS / 1000000LL));
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("vitalsd: dispatch_context_alloc");
        return EXIT_FAILURE;
    }
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            if (errno != EINTR)
                perror("vitalsd: dispatch_block");
            continue;
        }
        (void)dispatch_handler(ctp);
    }
    /* NOTREACHED */
    return EXIT_SUCCESS;
}
