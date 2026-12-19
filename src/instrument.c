#include "instrument.h"
#include <string.h>
#include <limits.h>

const char *state_name(State s) {
    static const char *const list[] = {"OFFLINE", "MON",     "LEARN",   "READY",  "QUIET", "ARMED",
                                       "HOLD",    "RELEASE", "RECOVER", "RESULT", "FAULT"};
    return list[s];
}
const char *stop_name(Stop s) {
    static const char *const list[] = {
        "NONE",  "STOP",     "UNPLUG",      "QUEUE FULL", "TIMEBASE", "45MS GUARD", "3 FAILURES",
        "STUCK", "CHECK A1", "NO RESPONSE", "USB ERROR",  "ENUM",     "BAD STREAM"};
    return list[s];
}
const char *result_name(Result r) {
    static const char *const list[] = {"EMPTY",        "PENDING",   "OK",       "TIMEOUT",
                                       "CONTACT_LOST", "CANCELLED", "UNPAIRED", "INVALID"};
    return list[r];
}
const char *group_name(Group g) {
    static const char *const list[] = {"NORMAL", "IDLE_2.5s", "IDLE_305s"};
    return list[g];
}

static uint32_t random32(Meter *m) {
    uint32_t x = m->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return m->rng = x;
}
static void result(Edge *v, Result r) {
    v->flags = (v->flags & ~VALUE_MASK) | r;
}
static Pair *current(Meter *m) {
    Run *r = &m->run;
    if (r->warmups < WARMUP)
        return &r->warm[r->warmups];
    return r->count ? &m->storage->pair[r->count - 1] : NULL;
}
static uint16_t *phase(Meter *m) {
    Run *r = &m->run;
    if (r->warmups < WARMUP)
        return r->phases[r->warmups];
    return m->storage->phase[r->count - 1];
}

void meter_init(Meter *m, Storage *storage, Port port, bool allow, bool capture_ok, uint32_t tick) {
    *m = (Meter){.storage = storage,
                 .port = port,
                 .allowed = allow,
                 .capture_ok = capture_ok,
                 .goal = 1000,
                 .seed = 0x750beef,
                 .last_tick = tick};
    port.off(port.ctx);
}
static void reset_learn(Meter *m) {
    m->candidate = 0;
    m->confirmed = 0;
    m->tracking = false;
    m->poisoned = false;
    m->neutral = false;
    if (m->live.type == HID_BUTTONS)
        m->live.a1 = m->live.a2 = 0;
    m->state = m->live.type == RAW ? MONITOR : LEARN;
}
void meter_stop(Meter *m, Stop why) {
    m->port.off(m->port.ctx);
    if (running(m)) {
        Pair *pair = current(m);
        if (pair)
            for (unsigned i = 0; i < 2; i++) {
                Edge *v = &pair->edge[i];
                if (outcome(v) == PENDING)
                    result(v, CANCELLED);
            }
        m->run.elapsed = m->now - m->start;
        m->run.stop = why;
        m->run.incomplete = why != NONE;
    }
    m->reason = why;
    m->tracking = false;
    m->pressed = false;
    m->neutral = false;
    if (why == UNPLUG) {
        m->live = (Profile){0};
        m->session = 0;
        m->have_usb = false;
        m->valid = false;
        m->seen_serial = false;
        m->last = (Event){0};
        m->state = WAIT;
    } else if (why == WRONG_KEY)
        reset_learn(m);
    else if (why == NONE || why == USER_STOP)
        m->state = m->run.id ? RESULTS : WAIT;
    else
        m->state = FAULT;
}
void meter_attach(Meter *m, Profile p, uint32_t session) {
    meter_stop(m, UNPLUG);
    m->live = p;
    m->session = session;
    m->reason = NONE;
    m->buttons = 0;
    m->malformed = m->duplicates = m->stale = 0;
    reset_learn(m);
}
bool meter_start(Meter *m, uint32_t goal) {
    if (!m->allowed || !m->session || !m->valid || !m->neutral || m->buttons || !m->live.a1 ||
        !m->live.a2 || (m->origin == EDGE && !m->capture_ok) ||
        (m->state != READY && m->state != RESULTS) ||
        (goal != 1 && goal != 100 && goal != 1000 && goal != 10000))
        return false;
    uint32_t id = m->run.id + 1;
    m->run = (Run){.id = id,
                   .session = m->session,
                   .profile = m->live,
                   .seed = m->seed,
                   .goal = goal,
                   .origin = m->origin,
                   .group = m->group};
    m->start = m->gap_base = m->now;
    m->rng = m->seed;
    m->gap = NEUTRAL;
    m->reason = NONE;
    m->page = m->streak = 0;
    m->state = QUIET;
    m->live_run = true;
    return true;
}
static void learn(Meter *m, uint32_t keys, uint32_t t) {
    if (keys) {
        if (!m->tracking) {
            m->tracking = true;
            m->poisoned = !m->neutral || t - m->neutral_since < NEUTRAL || (keys & (keys - 1)) ||
                          (m->live.type != HID_BUTTONS && keys != m->live.a1) ||
                          (m->live.type == HID_BUTTONS && m->confirmed >= 2 && keys == m->live.a1);
            if (!m->poisoned) {
                if ((m->confirmed & 1) && m->candidate != keys)
                    m->poisoned = true;
                m->candidate = keys;
            }
        } else if (keys != m->candidate)
            m->poisoned = true;
    } else if (m->tracking) {
        m->tracking = false;
        if (m->poisoned) {
            reset_learn(m);
            m->reason = WRONG_KEY;
            return;
        }
        m->confirmed++;
        if (m->live.type == HID_BUTTONS) {
            if (m->confirmed == 2)
                m->live.a1 = m->candidate;
            if (m->confirmed < 4)
                return;
            m->live.a2 = m->candidate;
        }
        m->reason = NONE;
        m->state = READY;
    }
}
static void action(Meter *m, uint32_t keys, uint32_t tick) {
    if (keys == m->live.a1 && !m->buttons) {
        m->key_down = tick;
        m->tracking = true;
    } else if (keys && keys != m->live.a1)
        m->tracking = false;
    else if (!keys && m->tracking) {
        m->tracking = false;
        if (tick - m->key_down >= 12000000) {
            // The release itself is the first new neutral sample.
            m->buttons = 0;
            m->neutral = true;
            m->neutral_since = tick;
            (void)meter_start(m, m->goal);
        } else if (m->state == READY)
            m->goal = m->goal == 100 ? 1000 : m->goal == 1000 ? 10000 : 100;
        else
            m->page = (m->page + 1) % 4;
    }
}
void meter_command(Meter *m, bool release, uint32_t before, uint32_t after, uint32_t sof) {
    Run *r = &m->run;
    if ((release && m->state != HELD) || (!release && (m->state != ARMED || r->count >= r->goal))) {
        meter_stop(m, CLOCK_FAULT);
        return;
    }
    if (!release) {
        if (r->warmups == WARMUP)
            r->count++;
        *current(m) = (Pair){0};
        phase(m)[0] = phase(m)[1] = 0;
        m->pressed = false;
    }
    Pair *pair = current(m);
    Edge *v = &pair->edge[release];
    *v = (Edge){.cmd = before,
                .flags = HAS_CMD | PENDING,
                .span = after - before > 255 ? 255 : after - before};
    phase(m)[release] = (before - sof) % TICKS_MS;
    m->state = release ? RELEASE : HELD;
    if (after - before > 255 || before - sof > 2 * TICKS_MS ||
        (release ? (before - pair->edge[0].cmd - HOLD > 2000) : (before - m->schedule_at > 2000))) {
        result(v, INVALID);
        meter_stop(m, CLOCK_FAULT);
    }
}
void meter_contact(Meter *m, bool release, uint32_t tick) {
    if (!running(m) || m->run.origin != EDGE || (m->state != HELD && m->state != RELEASE))
        return;
    Edge *v = &current(m)->edge[release];
    if ((v->flags & HAS_CMD) && !(v->flags & HAS_CONTACT) && tick - v->cmd < HOLD &&
        (!(v->flags & HAS_USB) || tick - v->cmd <= v->usb - v->cmd)) {
        v->contact = tick;
        v->flags |= HAS_CONTACT;
        if (outcome(v) == CONTACT_LOST)
            result(v, OK);
    }
}
static void match(Meter *m, const Event *e, bool down) {
    if (m->state != HELD && m->state != RELEASE)
        return;
    Edge *v = &current(m)->edge[!down];
    if (outcome(v) != PENDING || e->tick - v->cmd >= HOLD || (!down && !m->pressed))
        return;
    v->usb = e->tick;
    v->frame = e->frame;
    v->flags |= HAS_USB;
    if (down)
        m->pressed = true;
    result(v, m->run.origin == EDGE &&
                      (!(v->flags & HAS_CONTACT) || v->contact - v->cmd > v->usb - v->cmd)
                  ? CONTACT_LOST
                  : OK);
}
void meter_event(Meter *m, const Event *e) {
    if (!m->session || e->session != m->session ||
        (m->seen_serial && (e->serial == m->serial || !due(e->serial, m->serial))) ||
        (m->have_usb && m->now - m->last_data_now < UINT32_C(0x80000000) &&
         !due(e->tick, m->last_usb))) {
        m->stale++;
        if (running(m))
            m->run.stale++;
        return;
    }
    m->serial = e->serial;
    m->seen_serial = true;
    if (e->status == NAK) {
        if (running(m))
            m->run.nak++;
        return;
    }
    if (e->status != DATA) {
        m->valid = false;
        if (running(m)) {
            m->run.errors++;
            meter_stop(m, USB_FAULT);
        }
        return;
    }
    if ((m->state == HELD || m->state == RELEASE) && !due(e->tick, current(m)->edge[0].cmd)) {
        m->stale++;
        m->run.stale++;
        return;
    }
    m->last = *e;
    uint32_t keys;
    if (!decode(&m->live, e->data, e->size, &keys)) {
        m->valid = false;
        m->neutral = false;
        if (m->state == LEARN)
            reset_learn(m);
        m->tracking = false;
        if (m->live.type != RAW) {
            m->malformed++;
            if (running(m)) {
                m->run.invalid++;
                meter_stop(m, BAD_STREAM);
            }
        }
        return;
    }
    if (m->have_usb && keys == m->buttons) {
        m->duplicates++;
        if (running(m))
            m->run.repeats++;
    }
    m->last_data_now = m->now;
    m->last_usb = e->tick;
    m->have_usb = true;
    m->valid = true;
    if (m->state == LEARN)
        learn(m, keys, e->tick);
    else if (m->state == READY || m->state == RESULTS)
        action(m, keys, e->tick);
    else if (running(m)) {
        if (keys & m->live.a2)
            meter_stop(m, USER_STOP);
        else if ((keys & ~m->live.a1) ||
                 (keys && (m->state == QUIET || m->state == ARMED || m->state == RECOVER)))
            meter_stop(m, WRONG_KEY);
        else if ((keys ^ m->buttons) & m->live.a1)
            match(m, e, keys != 0);
    }
    m->buttons = keys;
    if (keys)
        m->neutral = false;
    else if (!m->neutral) {
        m->neutral = true;
        m->neutral_since = e->tick;
    }
}

static void next_pair(Meter *m, Pair *pair) {
    Run *r = &m->run;
    bool good = outcome(&pair->edge[0]) == OK && outcome(&pair->edge[1]) == OK;
    if (r->warmups < WARMUP) {
        if (!good) {
            meter_stop(m, WRONG_KEY);
            return;
        }
        r->warmups++;
    } else {
        // Provisional display counts; final distributions are computed after opening the switch.
        for (unsigned side = 0; side < 2; side++) {
            if (side && !(pair->edge[0].flags & HAS_USB))
                continue;
            r->stats[side].attempts++;
            if (outcome(&pair->edge[side]) == OK)
                r->stats[side].ok++;
        }
        m->streak = good ? 0 : m->streak + 1;
        if (m->streak == 3) {
            meter_stop(m, THREE_FAILURES);
            return;
        }
        if (r->count == r->goal) {
            meter_stop(m, NONE);
            return;
        }
    }
    m->gap_base = m->now - (uint32_t)(m->last_tick - pair->edge[1].cmd);
    m->gap = r->group == NORMAL ? 500000u + random32(m) % 189501u
             : r->group == WAKE ? 25000000u
                                : 3050000000u;
    m->state = QUIET;
}
void meter_sof_step(Meter *m, uint32_t now, uint32_t sof, bool sof_valid, bool drained) {
    uint32_t delta = now - m->last_tick;
    m->last_tick = now;
    m->now += delta;
    if (!running(m))
        return;
    if (!sof_valid || delta >= UINT32_C(0x80000000) || now - sof > 2 * TICKS_MS) {
        meter_stop(m, CLOCK_FAULT);
        return;
    }
    if (!drained)
        return;
    if (m->state == QUIET) {
        if (m->now - m->gap_base < m->gap || !m->valid || !m->neutral || m->buttons)
            return;
        if (!m->run.warmups && now - m->neutral_since < NEUTRAL)
            return;
        uint32_t desired = random32(m) % TICKS_MS;
        m->schedule_at =
            now + 500 + (desired + TICKS_MS - ((now + 500 - sof) % TICKS_MS)) % TICKS_MS;
        m->state = ARMED;
        if (!m->port.schedule(m->port.ctx, m->schedule_at, m->run.origin == EDGE))
            meter_stop(m, CLOCK_FAULT);
        return;
    }
    if (m->state == ARMED) {
        if (due(now, m->schedule_at + 2000))
            meter_stop(m, CLOCK_FAULT);
        return;
    }
    Pair *pair = current(m);
    if (!pair) {
        meter_stop(m, CLOCK_FAULT);
        return;
    }
    Edge *down = &pair->edge[0], *up = &pair->edge[1];
    if (m->state == HELD) {
        if (now - down->cmd >= GUARD)
            meter_stop(m, GUARD_TRIP);
        return;
    }
    if (outcome(down) == PENDING) {
        result(down, TIMEOUT);
        result(up, UNPAIRED);
        m->state = RECOVER;
    }
    if (m->state == RECOVER) {
        if (!m->buttons && m->valid && due(m->last_usb, up->cmd))
            next_pair(m, pair);
        else if (now - up->cmd >= HOLD)
            meter_stop(m, m->buttons ? STUCK : NO_RESPONSE);
    } else if (outcome(up) != PENDING) {
        if (m->buttons)
            meter_stop(m, STUCK);
        else
            next_pair(m, pair);
    } else if (now - up->cmd >= HOLD) {
        result(up, TIMEOUT);
        meter_stop(m, STUCK);
    }
}

bool command(Meter *m, const char *line) {
    if (!strcmp(line, "STOP")) {
        if (running(m))
            meter_stop(m, USER_STOP);
        else
            m->port.off(m->port.ctx);
        return true;
    }
    if (!strcmp(line, "STATUS"))
        return true;
    if (running(m))
        return false;
    if (!strcmp(line, "DUMP CSV"))
        return m->run.id != 0;
    if (!strcmp(line, "TARGET A1") && m->session && m->state != FAULT && m->live.type != RAW) {
        reset_learn(m);
        return true;
    }
    if (!strcmp(line, "MODE NORMAL"))
        m->group = NORMAL;
    else if (!strcmp(line, "MODE WAKE"))
        m->group = WAKE;
    else if (!strcmp(line, "MODE DEEP"))
        m->group = DEEP;
    else if (!strcmp(line, "MODE CMD"))
        m->origin = CMD;
    else if (!strcmp(line, "MODE EDGE") && m->capture_ok)
        m->origin = EDGE;
    else if (!strcmp(line, "RUN 1"))
        return meter_start(m, 1);
    else if (!strcmp(line, "RUN 100"))
        return meter_start(m, 100);
    else if (!strcmp(line, "RUN 1000"))
        return meter_start(m, 1000);
    else if (!strcmp(line, "RUN 10000"))
        return meter_start(m, 10000);
    else
        return false;
    return true;
}
