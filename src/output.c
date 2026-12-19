#include "output.h"
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#ifndef BUILD_SHA
#define BUILD_SHA "unversioned"
#endif
#ifndef RECEIVER_FW
#define RECEIVER_FW "unknown"
#endif
#ifndef BUILD_NUMBER
#define BUILD_NUMBER "local"
#endif

uint32_t latency(const Edge *v, Origin origin) {
    return v->usb - (origin == EDGE ? v->contact : v->cmd);
}
static void sift(uint32_t *a, unsigned start, unsigned n) {
    while (2 * start + 1 < n) {
        unsigned child = 2 * start + 1;
        if (child + 1 < n && a[child + 1] > a[child])
            child++;
        if (a[start] >= a[child])
            break;
        uint32_t temp = a[child];
        a[child] = a[start];
        a[start] = temp;
        start = child;
    }
}
static void heap_sort(uint32_t *a, unsigned n) {
    for (unsigned i = n / 2; i; i--)
        sift(a, i - 1, n);
    while (n > 1) {
        uint32_t t = a[0];
        a[0] = a[--n];
        a[n] = t;
        sift(a, 0, n);
    }
}
static uint32_t rank(const uint32_t *a, unsigned n, unsigned p) {
    return a[(p * n + 99) / 100 - 1];
}
void summarize(Meter *m) {
    if (running(m))
        return;
    Run *r = &m->run;
    uint32_t *work = m->storage->sort;
    for (unsigned side = 0; side < 2; side++) {
        Stats *s = &r->stats[side];
        *s = (Stats){0};
        uint64_t sum = 0;
        for (unsigned i = 0; i < r->count; i++) {
            Pair *pair = &m->storage->pair[i];
            Edge *v = &pair->edge[side];
            if (!(v->flags & HAS_CMD))
                continue;
            s->issued++;
            s->phase[m->storage->phase[i][side] / 500]++;
            if (side && !(pair->edge[0].flags & HAS_USB)) {
                s->unpaired++;
                continue;
            }
            s->attempts++;
            switch (outcome(v)) {
            case OK: {
                uint32_t value = latency(v, r->origin);
                work[s->ok++] = value;
                sum += value;
                if (value >= SLOW)
                    s->slow++;
                unsigned bin = value / TICKS_MS;
                s->hist[bin < BINS ? bin : BINS - 1]++;
                break;
            }
            case TIMEOUT:
                s->timeouts++;
                break;
            case CONTACT_LOST:
                s->contact_lost++;
                break;
            case CANCELLED:
                s->cancelled++;
                break;
            case UNPAIRED:
                s->unpaired++;
                break;
            default:
                s->invalid++;
                break;
            }
        }
        if (!s->ok)
            continue;
        heap_sort(work, s->ok);
        s->min = work[0];
        s->max = work[s->ok - 1];
        s->mean = (uint32_t)((sum + s->ok / 2) / s->ok);
        s->p50 = rank(work, s->ok, 50);
        s->p95 = rank(work, s->ok, 95);
        s->p99 = rank(work, s->ok, 99);
    }
}
static const char *ticks(char *dst, uint32_t t) {
    snprintf(dst, 16, "%" PRIu32 ".%" PRIu32, t / 10, t % 10);
    return dst;
}
static const char *number(char *dst, uint32_t t) {
    snprintf(dst, 16, "%" PRIu32, t);
    return dst;
}
static const char *mode(Origin origin) {
    return origin == EDGE ? "EDGE" : "CMD";
}
static size_t length(int n) {
    return n > 0 && n < LINE ? (size_t)n : 0;
}
size_t status_line(const Meter *m, const Poll *p, char out[LINE]) {
    const Endpoint *e = &m->live.ep;
    return length(snprintf(
        out, LINE,
        "%s %s %s %04X:%04X %s EP%02X MPS%u %ums F%u N%u TRY%" PRIu32 " NAK%" PRIu32 " ERR%" PRIu32
        " MISS%" PRIu32 " DUP%" PRIu32 " LOCK%u UNCAL\r\n",
        state_name(m->state), stop_name(m->reason), protocol_name(m->live.type), e->vid, e->pid,
        e->full_speed ? "FS" : "-", e->in, e->mps, e->interval, m->last.frame, m->last.size,
        m->run.count, p->nak, p->errors, p->missed, m->duplicates, !m->allowed));
}
static size_t summary_line(char *out, const Stats *s, const char *name) {
    char v[6][16];
    return length(
        snprintf(out, LINE,
                 "# %s issued=%u attempts=%u ok=%u timeout=%u contact_lost=%u cancel=%u invalid=%u "
                 "unpaired=%u slow=%u min=%s mean=%s p50=%s p95=%s p99=%s max=%s\r\n",
                 name, (unsigned)s->issued, (unsigned)s->attempts, (unsigned)s->ok,
                 (unsigned)s->timeouts, (unsigned)s->contact_lost, (unsigned)s->cancelled,
                 (unsigned)s->invalid, (unsigned)s->unpaired, (unsigned)s->slow,
                 s->ok ? ticks(v[0], s->min) : "-", s->ok ? ticks(v[1], s->mean) : "-",
                 s->ok ? ticks(v[2], s->p50) : "-", s->ok ? ticks(v[3], s->p95) : "-",
                 s->ok ? ticks(v[4], s->p99) : "-", s->ok ? ticks(v[5], s->max) : "-"));
}
size_t csv_line(const Meter *m, uint32_t index, char out[LINE]) {
    const Run *r = &m->run;
    if (running(m) || !r->id)
        return 0;
    const Profile *p = &r->profile;
    const Endpoint *e = &p->ep;
    switch (index) {
    case 0:
        return length(snprintf(
            out, LINE,
            "# sha=%s build=%s receiver=%s tick_hz=10000000 calibration=UNCALIBRATED unit=us\r\n",
            BUILD_SHA, BUILD_NUMBER, RECEIVER_FW));
    case 1:
        return length(
            snprintf(out, LINE,
                     "# session=%" PRIu32
                     " profile=%s id=%04X:%04X speed=%s interval_ms=%u ep=%02X mps=%u A1=%" PRIx32
                     " A2=%" PRIx32 " source=%s group=%s seed=%" PRIu32 " warmup_ok=%" PRIu32
                     " goal=%" PRIu32 "\r\n",
                     r->session, protocol_name(p->type), e->vid, e->pid, e->full_speed ? "FS" : "-",
                     e->interval, e->in, e->mps, p->a1, p->a2, mode(r->origin),
                     group_name(r->group), r->seed, r->warmups, r->goal));
    case 2:
        return length(snprintf(
            out, LINE,
            "# stop=%s incomplete=%d elapsed_ms=%" PRIu32 " nak=%" PRIu32 " errors=%" PRIu32
            " invalid=%" PRIu32 " stale=%" PRIu32 " repeats=%" PRIu32 " missed=%" PRIu32
            " dup_irq=%" PRIu32 " queue_peak=%" PRIu32 "\r\n",
            stop_name(r->stop), r->incomplete, (uint32_t)(r->elapsed / TICKS_MS), r->nak, r->errors,
            r->invalid, r->stale, r->repeats, r->missed, r->irq_duplicates, r->peak));
    case 3:
    case 4:
        return summary_line(out, &r->stats[index - 3], index == 3 ? "PRESS" : "RELEASE");
    case 5:
    case 6: {
        const Stats *s = &r->stats[index - 5];
        size_t pos = snprintf(out, LINE, "# %s phase_50us=", index == 5 ? "PRESS" : "RELEASE");
        for (unsigned i = 0; i < PHASES; i++)
            pos += snprintf(out + pos, LINE - pos, "%s%u", i ? "," : "", (unsigned)s->phase[i]);
        pos += snprintf(out + pos, LINE - pos, " hist_1ms=");
        for (unsigned i = 0; i < BINS; i++)
            pos += snprintf(out + pos, LINE - pos, "%s%u", i ? "," : "", (unsigned)s->hist[i]);
        out[pos++] = '\r';
        out[pos++] = '\n';
        out[pos] = 0;
        return pos;
    }
    case 7:
        return length(snprintf(out, LINE,
                               "run,trial,edge,frame,phase_us,t_cmd_tick,t_contact_tick,t_usb_tick,"
                               "latency_us,status,span_tick,cmd_us,edge_us,fixture_us,warmup\r\n"));
    default:
        break;
    }
    unsigned i = (index - 8) / 2, side = index % 2;
    unsigned warm = r->warmups;
    if (warm < WARMUP && (r->warm[warm].edge[0].flags & HAS_CMD))
        warm++;
    if (i >= warm + r->count)
        return 0;
    bool w = i < warm;
    unsigned trial = w ? i : i - warm;
    const Pair *pair = w ? &r->warm[trial] : &m->storage->pair[trial];
    const Edge *v = &pair->edge[side];
    bool cmd = v->flags & HAS_CMD, contact = v->flags & HAS_CONTACT, usb = v->flags & HAS_USB;
    uint16_t phase = w ? r->phases[trial][side] : m->storage->phase[trial][side];
    char x[10][16];
    return length(snprintf(
        out, LINE, "%" PRIu32 ",%u,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%d\r\n", r->id, trial + 1,
        side ? "release" : "press", usb ? number(x[0], v->frame) : "",
        cmd ? ticks(x[1], phase) : "", cmd ? number(x[2], v->cmd) : "",
        contact ? number(x[3], v->contact) : "", usb ? number(x[4], v->usb) : "",
        outcome(v) == OK ? ticks(x[5], latency(v, r->origin)) : "", result_name(outcome(v)),
        cmd ? number(x[6], v->span) : "", usb ? ticks(x[7], v->usb - v->cmd) : "",
        usb && contact && due(v->usb, v->contact) ? ticks(x[8], v->usb - v->contact) : "",
        contact ? ticks(x[9], v->contact - v->cmd) : "", w));
}
