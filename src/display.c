#include "output.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

static void row(View *v, unsigned i, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(v->row[i], TEXT_W + 1, fmt, args);
    va_end(args);
}
static void metric(View *v, unsigned i, const char *label, uint32_t ticks, bool valid) {
    if (valid)
        row(v, i, "%s %u.%u US", label, (unsigned)ticks / 10, (unsigned)ticks % 10);
    else
        row(v, i, "%s -", label);
}
void view_build(View *v, const Meter *m, const Poll *p) {
    memset(v, 0, sizeof *v);
    const Run *r = &m->run;
    const Profile *profile = m->state == RESULTS ? &r->profile : &m->live;
    const Endpoint *e = &profile->ep;
    row(v, 0, "H750 %s  UNCAL", state_name(m->state));
    row(v, 1, "%s %s %u MS EP%02X", protocol_name(profile->type), e->full_speed ? "FS" : "-",
        e->interval, e->in);
    row(v, 2, "%04X:%04X MPS%u %s", e->vid, e->pid, e->mps, m->allowed ? "" : "LOCKED");
    row(v, 14, "%s", stop_name(m->reason));
    if (m->state == WAIT) {
        row(v, 4, "SINGLE 5V ONLY");
        row(v, 6, "CHECK CC / VBUS");
        row(v, 8, "NO PC / CHARGER");
        row(v, 10, "PB13 OPEN");
        return;
    }
    if (m->state == RESULTS) {
        const Stats *s = &r->stats[m->page % 2];
        row(v, 3, "%s %s %s", m->page % 2 ? "RELEASE" : "PRESS", r->origin == CMD ? "CMD" : "EDGE",
            group_name(r->group));
        row(v, 4, "%u/%u  TIMEOUT %u", (unsigned)s->ok, (unsigned)s->attempts,
            (unsigned)s->timeouts);
        if (m->page < 2) {
            metric(v, 5, "MIN", s->min, s->ok);
            metric(v, 6, "MEAN", s->mean, s->ok);
            metric(v, 7, "P50", s->p50, s->ok);
            metric(v, 8, "P95", s->p95, s->ok);
            metric(v, 9, "P99", s->p99, s->ok);
            metric(v, 10, "MAX", s->max, s->ok);
            row(v, 11, "SLOW %u  CONTACT %u", (unsigned)s->slow, (unsigned)s->contact_lost);
        } else {
            for (unsigned i = 0; i < BINS; i++) {
                char bar[13] = {0};
                if (s->ok)
                    memset(bar, '#', (s->hist[i] * 12 + s->ok - 1) / s->ok);
                row(v, 5 + i, "%u%s %5u %s", i, i == 7 ? "+" : "M", (unsigned)s->hist[i], bar);
            }
        }
        row(v, 13, r->incomplete ? "INCOMPLETE" : "A1 NEXT / HOLD RESTART");
        return;
    }
    row(v, 3, "FRAME %u LEN %u", m->last.frame, m->last.size);
    for (unsigned i = 0; i < m->last.size && i < 16; i++)
        snprintf(v->row[4 + i / 8] + 3 * (i % 8), 4, "%02X ", m->last.data[i]);
    row(v, 6, "NAK %u ERR %u", (unsigned)p->nak, (unsigned)p->errors);
    row(v, 7, "MISS %u DUP %u", (unsigned)p->missed, (unsigned)m->duplicates);
    if (m->state == FAULT) {
        row(v, 8, "HOST STAGE %u", m->stage);
        row(v, 9, "OPEN / RECONNECT");
        row(v, 10, "CHECK LINK AND SWITCH");
        row(v, 11, "INCOMPLETE");
    } else if (m->state == LEARN) {
        row(v, 9, m->confirmed >= 2 ? "PRESS A2" : "PRESS A1");
        row(v, 10, "BUTTONS %08X", (unsigned)m->buttons);
        if (profile->type == HID_BUTTONS)
            row(v, 11, "LEARN TWICE %u/4", m->confirmed);
    } else if (m->state == READY) {
        row(v, 9, "%u %s %s", (unsigned)m->goal, m->origin == CMD ? "CMD" : "EDGE",
            group_name(m->group));
        row(v, 11, m->allowed ? "A1 SIZE / HOLD START" : "MONITOR ONLY");
    } else if (running(m)) {
        row(v, 8, "WARM %u TRY %u/%u", (unsigned)r->warmups, (unsigned)r->count, (unsigned)r->goal);
        if (r->count) {
            const Pair *last = &m->storage->pair[r->count - 1];
            for (unsigned i = 0; i < 2; i++) {
                const Edge *a = &last->edge[i];
                metric(v, 9 + i, i ? "UP" : "DOWN", latency(a, r->origin), outcome(a) == OK);
            }
        }
        row(v, 11, "OK D%u U%u ERR %u", (unsigned)r->stats[0].ok, (unsigned)r->stats[1].ok,
            (unsigned)(r->stats[0].attempts - r->stats[0].ok + r->stats[1].attempts -
                       r->stats[1].ok));
        row(v, 12, "A2 STOP");
    } else
        row(v, 10, "RAW INPUT ONLY");
}

// Five columns per glyph, low bit at the top. Only the dashboard's ASCII subset.
static const uint8_t font[][5] = {
    {62, 81, 73, 69, 62},  {0, 66, 127, 64, 0},       {98, 81, 73, 73, 70},  {34, 65, 73, 73, 54},
    {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57},      {60, 74, 73, 73, 48},  {1, 113, 9, 5, 3},
    {54, 73, 73, 73, 54},  {6, 73, 73, 41, 30},       {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54},
    {62, 65, 65, 65, 34},  {127, 65, 65, 34, 28},     {127, 73, 73, 73, 65}, {127, 9, 9, 9, 1},
    {62, 65, 73, 73, 122}, {127, 8, 8, 8, 127},       {0, 65, 127, 65, 0},   {32, 64, 65, 63, 1},
    {127, 8, 20, 34, 65},  {127, 64, 64, 64, 64},     {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},
    {62, 65, 65, 65, 62},  {127, 9, 9, 9, 6},         {62, 65, 81, 33, 94},  {127, 9, 25, 41, 70},
    {38, 73, 73, 73, 50},  {1, 1, 127, 1, 1},         {63, 64, 64, 64, 63},  {31, 32, 64, 32, 31},
    {63, 64, 56, 64, 63},  {99, 20, 8, 20, 99},       {3, 4, 120, 4, 3},     {97, 81, 73, 69, 67},
    {0, 0, 96, 0, 0},      {0, 0, 36, 0, 0},          {64, 32, 16, 8, 4},    {8, 8, 8, 8, 8},
    {8, 8, 62, 8, 8},      {127, 127, 127, 127, 127}, {64, 64, 64, 64, 64}};
void draw_tile(uint16_t *out, const View *v, unsigned tile) {
    memset(out, 0, TILE_PIXELS * sizeof(*out));
    if (tile >= 30)
        return;
    const char *s = v->row[tile / 2];
    uint16_t c = tile < 2 ? 0x07ff : tile >= 28 ? 0xfd20 : 0xffff;
    for (unsigned i = 0; i < TEXT_W && s[i]; i++) {
        char ch = s[i] == 's' ? 'S' : s[i];
        unsigned k;
        if (ch >= '0' && ch <= '9')
            k = ch - '0';
        else if (ch >= 'A' && ch <= 'Z')
            k = 10 + ch - 'A';
        else {
            static const char extra[] = ".:/-+#_";
            const char *ptr = strchr(extra, ch);
            if (!ptr)
                continue;
            k = 36 + (ptr - extra);
        }
        for (unsigned x = 0; x < 5; x++)
            for (unsigned y = 0; y < 8; y++) {
                if (font[k][x] & (1u << (y / 2 + (tile & 1) * 4))) {
                    unsigned pos = 320 * y + 4 + 12 * i + 2 * x;
                    out[pos] = out[pos + 1] = c;
                }
            }
    }
}
