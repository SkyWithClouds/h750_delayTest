#include "output.h"
#include <stdio.h>
#include <stdlib.h>
#define REQUIRE(c)                                                                                 \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "Frame %u, line %d: %s\n", frame, __LINE__, #c);                       \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

// A synthetic FS link. Issue commands at their compare time and complete one URB per frame.
// The fixture changes its report only after a physical command. No direct Meter state writes.
typedef struct {
    bool armed, closed;
    uint32_t when, issued, opens;
} Fixture;
static unsigned frame;
static Storage storage;
static bool arm(void *ctx, uint32_t when, bool edge) {
    Fixture *f = ctx;
    REQUIRE(!edge && !f->armed && !f->closed);
    f->when = when;
    f->armed = true;
    return true;
}
static void open_fixture(void *ctx) {
    Fixture *f = ctx;
    f->opens++;
    f->closed = f->armed = false;
}
static void compare(Meter *m, Fixture *f, uint32_t sof, uint32_t limit) {
    if (!f->armed || !due(limit, f->when))
        return;
    REQUIRE(due(f->when, sof));
    bool up = f->closed;
    meter_command(m, up, f->when, f->when + 2, sof);
    f->closed = !up;
    f->armed = !up;
    if (!up) {
        f->issued++;
        f->when += HOLD;
    }
}
static void play(Profile p) {
    Fixture f = {0};
    Meter m;
    Poll poll;
    Ring ring;
    meter_init(&m, &storage, (Port){&f, arm, open_fixture}, true, false, 0);
    meter_attach(&m, p, 42);
    ring_init(&ring);
    poll_init(&poll, 42, p.ep.interval);
    for (frame = 0; frame < 15000; frame++) {
        uint32_t sof = frame * TICKS_MS;
        meter_sof_step(&m, sof, sof, true, ring_empty(&ring));
        if (m.state == RESULTS)
            break;
        REQUIRE(m.state != FAULT);
        REQUIRE(poll_begin(&poll, (frame - 1) & 2047));
        compare(&m, &f, sof, sof + 2000);
        bool down = (frame >= 221 && frame < 231) || f.closed;
        uint8_t bytes[20] = {0};
        if (p.type == V2_XUSB) {
            bytes[1] = 20;
            bytes[3] = down ? 16 : 0;
        } else
            bytes[0] = down ? 16 : 0;
        bool nak = frame % 17 == 13;
        REQUIRE(poll_finish(&poll, &ring, poll.serial, nak ? NAK : DATA, sof + 2000, frame & 2047,
                            bytes, nak ? 0 : p.bytes));
        if (frame % 23 == 0)
            REQUIRE(poll_finish(&poll, &ring, poll.serial, DATA, sof + 2001, frame & 2047, bytes,
                                p.bytes));
        Event e;
        REQUIRE(ring_get(&ring, &e) && ring_empty(&ring));
        meter_event(&m, &e);
        if (m.state == READY)
            REQUIRE(command(&m, "RUN 100"));
        compare(&m, &f, sof, sof + TICKS_MS - 1);
    }
    REQUIRE(m.state == RESULTS && !m.run.incomplete && !f.closed && !f.armed);
    REQUIRE(f.issued == 103 && m.run.count == 100 && poll.missed == 0 && poll.errors == 0);
    REQUIRE(poll.nak && m.run.nak && poll.duplicate_irq && m.run.repeats && ring.peak == 1);
    summarize(&m);
    for (unsigned side = 0; side < 2; side++) {
        REQUIRE(m.run.stats[side].ok == 100 && m.run.stats[side].max <= 2 * TICKS_MS);
    }
    for (unsigned i = 0; i < 100; i++) {
        Pair *r = &storage.pair[i];
        REQUIRE(r->edge[1].cmd - r->edge[0].cmd == HOLD);
        if (i) {
            uint32_t gap = r->edge[0].cmd - storage.pair[i - 1].edge[1].cmd;
            REQUIRE(gap >= 500000u &&
                    gap < 710500u); // foreground advances only once per synthetic frame
        }
    }
    printf("%s synthetic: %u frames, %u NAKs, %u suppressed duplicates, 100 pairs\n",
           protocol_name(p.type), frame, (unsigned)poll.nak, (unsigned)poll.duplicate_irq);
}
int main(void) {
    const uint8_t hid[] = {5, 1,   9, 5,   161, 1,   5, 9,   25, 1,   41, 23,  21, 0,  37,
                           1, 117, 1, 149, 23,  129, 2, 117, 9,  149, 1,  129, 3,  192};
    Endpoint e = {.vid = 0x1209,
                  .pid = 0x4841,
                  .cls = 3,
                  .in = 129,
                  .mps = 4,
                  .descriptor_len = sizeof hid,
                  .full_speed = true,
                  .interval = 1};
    Profile p = profile_read(e, hid, sizeof hid);
    REQUIRE(p.type == V2_HID);
    play(p);
    e.pid = 0x4842;
    e.cls = 255;
    e.sub = 0x5d;
    e.proto = 1;
    e.mps = 32;
    p = profile_read(e, NULL, 0);
    REQUIRE(p.type == V2_XUSB);
    play(p);
    return 0;
}
