#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>

enum { PACKET = 64, QUEUE = 128, HID_LIMIT = 512 };
typedef enum { RAW, V2_HID, V2_XUSB, HID_BUTTONS } Protocol;
typedef struct {
    uint16_t vid, pid, mps, descriptor_len;
    uint8_t number, cls, sub, proto, in, interval;
    bool full_speed;
} Endpoint;
typedef struct {
    Endpoint ep;
    Protocol type;
    uint8_t id, bytes, count;
    uint16_t offsets[32]; // physical bit positions after any ID, in button usage order
    uint32_t a1, a2;
} Profile;
// Limit support to one unambiguous IN pipe on the selected alternate setting.
bool endpoint_read(Endpoint *out, const uint8_t *cfg, size_t n, uint8_t number);
Profile profile_read(Endpoint ep, const uint8_t *desc, size_t n);
bool decode(const Profile *p, const uint8_t *data, size_t n, uint32_t *buttons);
const char *protocol_name(Protocol type);

typedef enum { DATA, NAK, TRANSFER_ERROR, STALL } Transfer;
typedef struct {
    uint32_t tick, session, serial;
    uint16_t frame;
    uint8_t size, status, data[PACKET];
} Event;
typedef struct {
    Event slots[QUEUE];
    atomic_uint head, tail;
    unsigned peak;
} Ring;
void ring_init(Ring *q);
bool ring_put(Ring *q, const Event *e);
bool ring_get(Ring *q, Event *e);
bool ring_empty(const Ring *q);
typedef struct {
    uint32_t serial, session, missed, duplicate_irq, data, nak, errors, interval_ticks, last_data;
    uint16_t next;
    uint8_t period;
    bool active, started;
} Poll;
void poll_init(Poll *p, uint32_t session, uint8_t interval);
// HFNUM refers to the current frame. HCD chooses the parity of the NEXT frame.
bool poll_begin(Poll *p, uint16_t frame);
bool poll_finish(Poll *p, Ring *q, uint32_t serial, Transfer status, uint32_t now, uint16_t frame,
                 const uint8_t *buf, size_t len);
