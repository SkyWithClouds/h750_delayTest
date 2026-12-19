#include "output.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static const uint8_t hid[] = {5,    1,  9,    5, 0xa1, 1, 5,    9, 0x19, 1,
                              0x29, 23, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 23,
                              0x81, 2,  0x75, 1, 0x95, 9, 0x81, 3, 0xc0};
static uint8_t cfg[] = {9, 2, 34, 0,  1, 1, 0, 128, 50,         9, 4, 0, 0,   1, 3, 0, 0,
                        0, 9, 33, 17, 1, 0, 1, 34,  sizeof hid, 0, 7, 5, 129, 3, 4, 0, 1};
static Profile v2(void) {
    Endpoint e = {.vid = 0x1209, .pid = 0x4841, .full_speed = true};
    CHECK(endpoint_read(&e, cfg, sizeof cfg, 0));
    Profile p = profile_read(e, hid, sizeof hid);
    CHECK(p.type == V2_HID);
    return p;
}
static Profile generic(void) {
    static const uint8_t pad[] = {5,    1, 9,    4, 0xa1, 1, 0x85, 7, 9,    0x30, 0x75, 8, 0x95, 1,
                                  0x81, 2, 5,    9, 0x19, 1, 0x29, 2, 0x15, 0,    0x25, 1, 0x75, 1,
                                  0x95, 2, 0x81, 2, 0x95, 6, 0x81, 3, 0xc0};
    Endpoint e = v2().ep;
    e.vid = 1;
    e.descriptor_len = sizeof pad;
    Profile p = profile_read(e, pad, sizeof pad);
    CHECK(p.type == HID_BUTTONS);
    return p;
}
static void profiles(void) {
    Profile p = v2();
    uint8_t d[64] = {16, 0, 0, 255};
    uint32_t keys;
    CHECK(decode(&p, d, 4, &keys) && keys == 16);
    CHECK(!decode(&p, d, 64, &keys));
    d[0] = 32;
    CHECK(decode(&p, d, 4, &keys) && keys == 32);
    Endpoint e = p.ep;
    for (size_t i = 0; i < sizeof cfg; i++)
        CHECK(!endpoint_read(&e, cfg, i, 0));
    for (size_t i = 0; i < sizeof hid; i++) {
        e.descriptor_len = i;
        CHECK(profile_read(e, hid, i).type == RAW);
    }
    e = p.ep;
    cfg[9] = 0;
    CHECK(!endpoint_read(&e, cfg, sizeof cfg, 0));
    cfg[9] = 9;
    e.full_speed = false;
    CHECK(profile_read(e, hid, sizeof hid).type == RAW);
    e = p.ep;
    e.mps = 64;
    CHECK(profile_read(e, hid, sizeof hid).type == RAW);
    e.pid = 0x4842;
    e.cls = 255;
    e.sub = 0x5d;
    e.proto = 1;
    e.mps = 32;
    p = profile_read(e, NULL, 0);
    CHECK(p.type == V2_XUSB);
    memset(d, 0, sizeof d);
    d[1] = 20;
    d[3] = 16;
    CHECK(decode(&p, d, 20, &keys) && keys == 16);
    CHECK(!decode(&p, d, 32, &keys));
    d[0] = 1;
    CHECK(!decode(&p, d, 20, &keys));
    p = generic();
    d[0] = 7;
    d[1] = 199;
    d[2] = 0xfd;
    CHECK(decode(&p, d, 3, &keys) && keys == 1);
    d[0] = 8;
    CHECK(!decode(&p, d, 3, &keys));
    for (unsigned j = 0; j < sizeof hid; j++)
        for (unsigned i = 0; i < 256; i++) {
            uint8_t broken[sizeof hid];
            memcpy(broken, hid, sizeof hid);
            broken[j] = i;
            Profile q = profile_read(v2().ep, broken, sizeof broken);
            (void)decode(&q, d, q.bytes, &keys);
        }
}
static void transport(void) {
    Ring q;
    ring_init(&q);
    Poll p;
    poll_init(&p, 9, 1);
    CHECK(poll_begin(&p, 65535));
    CHECK(!poll_begin(&p, 65535));
    uint8_t d[4] = {16};
    CHECK(poll_finish(&p, &q, 1, DATA, UINT32_MAX - 9, 0, d, 4));
    CHECK(poll_finish(&p, &q, 1, DATA, 15, 0, d, 4));
    CHECK(p.duplicate_irq == 1);
    CHECK(poll_begin(&p, 0));
    CHECK(poll_finish(&p, &q, 1, DATA, 16, 0, d, 4) && p.active);
    CHECK(poll_finish(&p, &q, 2, NAK, 19, 1, NULL, 0));
    CHECK(poll_begin(&p, 1));
    CHECK(poll_finish(&p, &q, 3, DATA, 30, 2, d, 4));
    CHECK(p.data == 2 && p.interval_ticks == 40 && p.nak == 1 && p.missed == 0);
    CHECK(poll_begin(&p, 4));
    CHECK(p.missed == 2);
    CHECK(poll_finish(&p, &q, 4, DATA, 40, 5, d, 65) && p.errors == 1);
    Event a;
    CHECK(ring_get(&q, &a) && a.session == 9 && a.serial == 1 && a.data[0] == 16 && a.frame == 0);
    CHECK(ring_get(&q, &a) && a.status == NAK);
    CHECK(ring_get(&q, &a) && a.serial == 3);
    CHECK(ring_get(&q, &a) && a.status == TRANSFER_ERROR);
    CHECK(ring_empty(&q));
    for (unsigned bits = 11; bits <= 16; bits++) {
        poll_init(&p, 10, 1);
        CHECK(poll_begin(&p, (1u << bits) - 1));
        CHECK(poll_finish(&p, &q, 1, NAK, 0, 0, NULL, 0));
        CHECK(poll_begin(&p, 0) && p.missed == 0);
    }
    poll_init(&p, 10, 4);
    CHECK(poll_begin(&p, 65534));
    CHECK(poll_finish(&p, &q, 1, NAK, 0, 65535, NULL, 0));
    CHECK(!poll_begin(&p, 0) && poll_begin(&p, 2));
    ring_init(&q);
    atomic_store(&q.tail, UINT32_MAX - 50);
    atomic_store(&q.head, UINT32_MAX - 50);
    for (unsigned i = 0; i < QUEUE; i++) {
        a.serial = i;
        CHECK(ring_put(&q, &a));
    }
    CHECK(!ring_put(&q, &a) && q.peak == 128);
    for (unsigned i = 0; i < QUEUE; i++)
        CHECK(ring_get(&q, &a) && a.serial == i);
    CHECK(!ring_get(&q, &a));
}
static Meter m;
static Storage store;
static unsigned calls, opens;
static uint32_t at, t, serial;
static bool schedule(void *ctx, uint32_t time, bool capture) {
    CHECK(ctx == &m && capture == (m.origin == EDGE));
    at = time;
    calls++;
    return true;
}
static void off(void *ctx) {
    CHECK(ctx == &m);
    opens++;
}
static void init(Profile p, bool allowed) {
    calls = opens = serial = 0;
    t = 0xfeb00000;
    meter_init(&m, &store, (Port){&m, schedule, off}, allowed, true, t);
    meter_attach(&m, p, 7);
}
static void advance(uint32_t delta) {
    t += delta;
    meter_sof_step(&m, t, t - t % TICKS_MS, true, true);
}
static Event sample(uint8_t b) {
    Event e = {.tick = t,
               .frame = 123,
               .serial = ++serial,
               .session = 7,
               .status = DATA,
               .size = m.live.bytes};
    if (m.live.id) {
        e.data[0] = m.live.id;
        e.data[2] = b;
    } else
        e.data[0] = b;
    return e;
}
static void send(uint8_t b) {
    Event e = sample(b);
    meter_event(&m, &e);
}
static void key(uint8_t b, uint32_t hold) {
    advance(NEUTRAL);
    send(b);
    advance(hold);
    send(0);
}
static void ready(bool unlock) {
    init(v2(), unlock);
    send(0);
    key(16, 50000);
    CHECK(m.state == READY);
}
static void gestures(void) {
    init(v2(), true);
    send(0);
    send(16);
    send(0);
    CHECK(m.state == LEARN);
    key(48, 2000);
    CHECK(m.state == LEARN);
    key(16, 1000);
    CHECK(m.state == READY);
    key(16, 50000);
    CHECK(m.goal == 10000);
    key(16, 50000);
    CHECK(m.goal == 100);
    key(16, 12000000);
    CHECK(m.state == QUIET && !calls);
    advance(NEUTRAL - 1);
    CHECK(!calls);
    advance(1);
    CHECK(calls == 1);
    CHECK(command(&m, "STATUS") && !command(&m, "DUMP CSV") && !command(&m, "RUN 1"));
    CHECK(command(&m, "STOP") && !running(&m));
    init(generic(), true);
    send(0);
    key(1, 2000);
    key(1, 2000);
    CHECK(m.live.a1 == 1 && m.state == LEARN);
    key(2, 2000);
    key(2, 2000);
    CHECK(m.state == READY && m.live.a2 == 2);
}
static void arm(void) {
    while (m.state == QUIET) {
        uint64_t d = m.now - m.gap_base;
        uint64_t wait = m.gap > d ? m.gap - d : 1000;
        advance(wait > 1000000000 ? 1000000000 : (uint32_t)wait);
    }
    CHECK(m.state == ARMED);
    advance(at - t);
    CHECK(m.state == ARMED);
    meter_command(&m, false, t, t + 2, t - t % TICKS_MS);
    CHECK(m.state == HELD);
}
static void release(void) {
    advance(HOLD - (t - at));
    CHECK(m.state == HELD);
    meter_command(&m, true, t, t + 3, t - t % TICKS_MS);
    CHECK(m.state == RELEASE);
}
static void pair(unsigned i, bool edge, bool omit) {
    arm();
    if (edge && !omit) {
        meter_contact(&m, false, t + 17);
        meter_contact(&m, false, t + 33);
    }
    advance(500 + i % 201 * 73);
    send(16);
    advance(1);
    send(16);
    release();
    if (edge)
        meter_contact(&m, true, t + 11);
    advance(i % 41 == 0 ? 210000 : 3000 + i % 43);
    send(0);
    advance(0);
}
static void start(unsigned goal, bool edge) {
    ready(true);
    if (edge)
        CHECK(command(&m, "MODE EDGE"));
    CHECK(meter_start(&m, goal));
    for (unsigned i = 0; i < WARMUP; i++)
        pair(2, edge, false);
    CHECK(m.run.count == 0 && m.run.warmups == 3);
}
static void safety(void) {
    ready(false);
    CHECK(!command(&m, "RUN 1000"));
    key(16, 13000000);
    CHECK(!calls);
    init((Profile){0}, true);
    send(0);
    CHECK(m.state == MONITOR && !meter_start(&m, 1));
    start(100, false);
    arm();
    unsigned n = opens;
    send(32);
    CHECK(!running(&m) && opens > n);
    CHECK(outcome(&store.pair[0].edge[0]) == CANCELLED);
    summarize(&m);
    CHECK(m.run.stats[0].cancelled == 1 && m.run.stats[1].attempts == 0);
    start(100, false);
    arm();
    advance(GUARD);
    CHECK(m.reason == GUARD_TRIP);
    start(100, false);
    arm();
    Ring full;
    ring_init(&full);
    Poll p;
    poll_init(&p, 7, 1);
    for (unsigned i = 0; i <= QUEUE; i++) {
        CHECK(poll_begin(&p, i));
        if (!poll_finish(&p, &full, p.serial, NAK, t, i, NULL, 0)) {
            CHECK(i == QUEUE);
            meter_stop(&m, OVERFLOW);
        }
    }
    CHECK(m.run.incomplete && m.reason == OVERFLOW);
    start(100, false);
    arm();
    meter_stop(&m, UNPLUG);
    CHECK(!m.session && m.state == WAIT);
    meter_attach(&m, v2(), 8);
    send(16);
    CHECK(!m.have_usb && m.state == LEARN && !meter_start(&m, 1));
    start(100, false);
    arm();
    meter_sof_step(&m, t, t, false, true);
    CHECK(m.reason == CLOCK_FAULT);
    start(100, false);
    arm();
    Event e = sample(16);
    e.size = 3;
    meter_event(&m, &e);
    CHECK(m.reason == BAD_STREAM);
    start(1, false);
    arm();
    e = sample(0);
    e.status = TRANSFER_ERROR;
    meter_event(&m, &e);
    CHECK(m.reason == USB_FAULT && m.run.errors == 1);
    start(1, false);
    arm();
    advance(45);
    send(16);
    release();
    advance(1);
    send(0);
    advance(0);
    CHECK(m.state == RESULTS && m.run.stats[1].ok == 1);
    start(1, false);
    m.state = ARMED;
    m.schedule_at = t;
    meter_command(&m, false, t, t + 256, t);
    CHECK(m.reason == CLOCK_FAULT && outcome(&store.pair[0].edge[0]) == INVALID);
    start(1, false);
    arm();
    advance(999);
    send(16);
    release();
    advance(100);
    send(0);
    send(16);
    advance(0);
    CHECK(m.reason == STUCK);
    start(1, false);
    arm();
    CHECK(command(&m, "STOP"));
    CHECK(m.reason == USER_STOP);
}
static void failure(void) {
    start(100, false);
    for (unsigned i = 0; i < 3; i++) {
        arm();
        advance(10000);
        send(0);
        release();
        advance(0);
        CHECK(m.state == RECOVER);
        advance(10000);
        send(0);
        advance(0);
    }
    CHECK(m.reason == THREE_FAILURES && m.run.count == 3);
    summarize(&m);
    CHECK(m.run.stats[0].timeouts == 3 && !m.run.stats[0].ok);
    CHECK(!m.run.stats[1].attempts && m.run.stats[1].unpaired == 3);
    start(100, false);
    arm();
    advance(1);
    send(16);
    release();
    advance(HOLD);
    CHECK(m.reason == STUCK);
    summarize(&m);
    CHECK(m.run.stats[1].timeouts == 1);
    start(1, false);
    arm();
    release();
    advance(HOLD);
    CHECK(m.reason == NO_RESPONSE);
    ready(true);
    CHECK(meter_start(&m, 1));
    arm();
    release();
    advance(1);
    send(0);
    advance(0);
    CHECK(m.reason == WRONG_KEY && m.state == LEARN && m.run.count == 0);
    start(1, false);
    arm();
    Event e = sample(16);
    e.tick = at - 5;
    meter_event(&m, &e);
    CHECK(!m.pressed);
    advance(1);
    send(0);
    advance(1);
    send(16);
    CHECK(m.pressed);
    e = sample(0);
    e.tick = t - 1;
    meter_event(&m, &e);
    CHECK(m.buttons == 16 && m.stale);
    release();
    advance(1);
    send(0);
    advance(0);
    CHECK(m.state == RESULTS);
}
static void edge_test(void) {
    start(100, true);
    pair(10, true, false);
    pair(2, true, true);
    meter_stop(&m, USER_STOP);
    summarize(&m);
    Edge v = store.pair[0].edge[0];
    CHECK(latency(&v, CMD) == 1230 && latency(&v, EDGE) == 1213);
    CHECK(m.run.stats[0].contact_lost == 1 && m.run.stats[0].ok == 1 && m.run.stats[1].ok == 2);
    CHECK(m.run.stats[0].mean == 1213 && m.run.stats[0].max == 1213);
    start(1, true);
    arm();
    meter_contact(&m, false, t - 3);
    advance(10);
    send(16);
    release();
    advance(20);
    send(0);
    advance(0);
    summarize(&m);
    CHECK(m.run.stats[0].contact_lost == 1 && m.run.stats[1].contact_lost == 1);
    CHECK(!m.run.stats[0].ok && !m.run.stats[1].ok);
    Edge rollover = {.cmd = UINT32_MAX - 10, .contact = UINT32_MAX - 2, .usb = 3};
    CHECK(latency(&rollover, CMD) == 14 && latency(&rollover, EDGE) == 6);
    ready(true);
    CHECK(command(&m, "MODE WAKE") && command(&m, "RUN 1"));
    pair(2, false, false);
    CHECK(m.gap == 25000000);
    ready(true);
    CHECK(command(&m, "MODE DEEP") && command(&m, "RUN 1"));
    pair(1, false, false);
    CHECK(m.gap == 3050000000u);
    for (unsigned i = 0; i < 3; i++)
        pair(i, false, false);
    CHECK(m.state == RESULTS && m.run.count == 1 && m.run.elapsed > UINT64_C(9150000000));
    CHECK(m.run.stale == 0);
}
static void run(unsigned n, bool edge) {
    start(n, edge);
    for (unsigned i = 0; i < n; i++)
        pair(i, edge, false);
    CHECK(m.state == RESULTS && m.run.count == n && !m.run.incomplete);
    summarize(&m);
    CHECK(m.run.stats[0].ok == n && m.run.stats[1].ok == n);
    CHECK(m.run.stats[1].max == 210000 - (edge ? 11 : 0));
    if (n >= 1000)
        for (unsigned i = 0; i < 20; i++)
            CHECK(m.run.stats[0].phase[i]);
}
static void longrun(void) {
    run(1, false);
    run(100, false);
    run(1000, true);
    run(10000, false);
    CHECK(m.now > 2 * UINT64_C(4294967296));
    CHECK(m.run.stats[1].slow == 244);
    uint32_t saved = m.run.stats[1].p99;
    meter_stop(&m, UNPLUG);
    meter_attach(&m, v2(), 9);
    CHECK(m.run.stats[1].p99 == saved);
}
static void display(void) {
    View v;
    Poll p = {0};
    static uint16_t buf[TILE_PIXELS + 1];
    run(100, false);
    view_build(&v, &m, &p);
    CHECK(strstr(v.row[0], "UNCAL") && strstr(v.row[1], "FS 1 MS"));
    buf[TILE_PIXELS] = 123;
    for (unsigned i = 0; i < 30; i++)
        draw_tile(buf, &v, i);
    CHECK(buf[TILE_PIXELS] == 123);
    key(16, 50000);
    CHECK(m.page == 1);
    key(16, 50000);
    view_build(&v, &m, &p);
    CHECK(strchr(v.row[5], '#'));
}
int main(int argc, char **argv) {
    CHECK(argc == 2);
    const char *test = argv[1];
    if (!strcmp(test, "profiles"))
        profiles();
    else if (!strcmp(test, "transport"))
        transport();
    else if (!strcmp(test, "gestures"))
        gestures();
    else if (!strcmp(test, "safety"))
        safety();
    else if (!strcmp(test, "failure"))
        failure();
    else if (!strcmp(test, "edge"))
        edge_test();
    else if (!strcmp(test, "longrun"))
        longrun();
    else if (!strcmp(test, "display"))
        display();
    else if (!strcmp(test, "dump") || !strcmp(test, "dump-failure")) {
        if (!strcmp(test, "dump"))
            run(10000, true);
        else {
            start(100, true);
            pair(1, true, true);
            arm();
            release();
            advance(HOLD);
            summarize(&m);
        }
        char line[LINE];
        for (uint32_t i = 0; csv_line(&m, i, line); i++)
            fputs(line, stdout);
    } else
        return 2;
    return 0;
}
