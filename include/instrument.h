#pragma once
#include "receiver.h"

enum {
    MAX_PAIRS = 10000,
    TICKS_MS = 10000,
    HOLD = 400000,
    GUARD = 450000,
    NEUTRAL = 2000000,
    SLOW = 100000,
    BINS = 8,
    PHASES = 20,
    WARMUP = 3
};
typedef enum { CMD, EDGE } Origin;
typedef enum { NORMAL, WAKE, DEEP } Group;
typedef enum {
    WAIT,
    MONITOR,
    LEARN,
    READY,
    QUIET,
    ARMED,
    HELD,
    RELEASE,
    RECOVER,
    RESULTS,
    FAULT
} State;
typedef enum {
    NONE,
    USER_STOP,
    UNPLUG,
    OVERFLOW,
    CLOCK_FAULT,
    GUARD_TRIP,
    THREE_FAILURES,
    STUCK,
    WRONG_KEY,
    NO_RESPONSE,
    USB_FAULT,
    ENUM_FAILED,
    BAD_STREAM
} Stop;
typedef enum { EMPTY, PENDING, OK, TIMEOUT, CONTACT_LOST, CANCELLED, UNPAIRED, INVALID } Result;
enum { VALUE_MASK = 15, HAS_CMD = 16, HAS_CONTACT = 32, HAS_USB = 64 };
typedef struct {
    uint32_t cmd, contact, usb;
    uint16_t frame;
    uint8_t flags, span;
} Edge;
typedef struct {
    Edge edge[2];
} Pair;
_Static_assert(sizeof(Pair) == 32, "AXI budget exceeded");
typedef struct {
    Pair pair[MAX_PAIRS];
    uint16_t phase[MAX_PAIRS][2];
    uint32_t sort[MAX_PAIRS];
} Storage;
typedef struct {
    uint32_t issued, attempts, ok, timeouts, contact_lost, cancelled, invalid, unpaired, slow;
    uint32_t min, mean, p50, p95, p99, max, hist[BINS], phase[PHASES];
} Stats;
typedef struct {
    Profile profile;
    uint32_t id, session, seed, goal, count, warmups;
    Origin origin;
    Group group;
    Pair warm[WARMUP];
    uint16_t phases[WARMUP][2];
    Stop stop;
    bool incomplete;
    uint64_t elapsed;
    uint32_t nak, errors, invalid, stale, repeats, missed, irq_duplicates, peak;
    Stats stats[2];
} Run;
typedef struct {
    void *ctx;
    bool (*schedule)(void *ctx, uint32_t at, bool capture);
    void (*off)(void *ctx); // cancel both compares and force open
} Port;
typedef struct {
    Storage *storage;
    Port port;
    Profile live;
    Run run;
    Event last;
    State state;
    Origin origin;
    Group group;
    Stop reason;
    uint32_t goal, session, seed, rng, serial, buttons, candidate, key_down, neutral_since;
    uint32_t last_tick, schedule_at, last_usb, malformed, duplicates, stale;
    uint64_t now, start, gap_base, gap, last_data_now;
    uint8_t streak, confirmed, page, stage;
    bool allowed, capture_ok, have_usb, valid, neutral, tracking, poisoned, pressed, seen_serial,
        live_run;
} Meter;
static inline Result outcome(const Edge *v) {
    return (Result)(v->flags & VALUE_MASK);
}
static inline bool running(const Meter *m) {
    return m->state >= QUIET && m->state <= RECOVER;
}
static inline bool due(uint32_t now, uint32_t at) {
    return now - at < UINT32_C(0x80000000);
}
void meter_init(Meter *m, Storage *s, Port port, bool allow, bool capture_ok, uint32_t tick);
void meter_attach(Meter *m, Profile profile, uint32_t session);
void meter_stop(Meter *m, Stop why);
void meter_sof_step(Meter *m, uint32_t now, uint32_t sof, bool sof_valid, bool drained);
bool meter_start(Meter *m, uint32_t goal);
void meter_event(Meter *m, const Event *e);
// Foreground consumes the ISR mailbox in command order before draining USB.
void meter_command(Meter *m, bool release, uint32_t before, uint32_t after, uint32_t sof);
void meter_contact(Meter *m, bool release, uint32_t tick);
bool command(Meter *m, const char *line);
void summarize(Meter *m);
uint32_t latency(const Edge *v, Origin source);
const char *state_name(State s);
const char *stop_name(Stop s);
const char *result_name(Result r);
const char *group_name(Group g);
