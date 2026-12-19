#include "receiver.h"
#include <string.h>

static uint16_t le(const uint8_t *b) {
    return b[0] | ((uint16_t)b[1] << 8);
}
bool endpoint_read(Endpoint *e, const uint8_t *b, size_t n, uint8_t number) {
    if (!b || n < 9 || b[0] != 9 || b[1] != 2 || le(b + 2) != n)
        return false;
    Endpoint v = {.vid = e->vid, .pid = e->pid, .full_speed = e->full_speed};
    bool match = false, found = false;
    unsigned count = 0, expected = 0;
    for (size_t k = 9; k < n; k += b[k]) {
        const uint8_t *p = b + k;
        if (n - k < 2 || p[0] < 2 || p[0] > n - k)
            return false;
        if (p[1] == 4) {
            if (p[0] < 9)
                return false;
            match = p[2] == number && p[3] == 0;
            if (match) {
                if (found)
                    return false;
                found = true;
                v.number = number;
                expected = p[4];
                v.cls = p[5];
                v.sub = p[6];
                v.proto = p[7];
            }
        } else if (match && p[1] == 0x21 && v.cls == 3) {
            if (p[0] < 9 || p[5] != 1 || p[6] != 0x22 || v.descriptor_len)
                return false;
            v.descriptor_len = le(p + 7);
        } else if (match && p[1] == 5) {
            if (p[0] < 7)
                return false;
            count++;
            if (!(p[2] & 128) || (p[3] & 3) != 3)
                continue;
            if (v.in || !(p[2] & 15) || (p[2] & 0x70))
                return false;
            v.in = p[2];
            v.mps = le(p + 4);
            v.interval = p[6];
        }
    }
    if (!found || count != expected || !v.in || !v.mps || v.mps > PACKET || !v.interval)
        return false;
    *e = v;
    return true;
}

const char *protocol_name(Protocol t) {
    static const char *const names[] = {"MON", "V2-HID", "XUSB", "HID"};
    return (unsigned)t < 4 ? names[t] : "?";
}

// Bounded subset of HID short items. Never infer buttons by XOR-ing arbitrary reports.
static bool parse_hid(Profile *p, const uint8_t *b, size_t n) {
    uint32_t page = 0, width = 0, count = 0, min = 0, max = 0, logical = 0, upper = 0;
    unsigned cursor = 0, level = 0, usages = 0;
    bool id_seen = false, layout = true, app = false;
    uint32_t explicit_usage[32];
    if (!b || !n || n > HID_LIMIT || n != p->ep.descriptor_len)
        return false;
    for (size_t i = 0; i < n;) {
        uint8_t tag = b[i++];
        unsigned size = tag & 3u;
        if (size == 3)
            size = 4;
        if (tag == 0xfe || size > n - i)
            return false;
        uint32_t x = 0;
        for (unsigned j = 0; j < size; j++)
            x |= (uint32_t)b[i++] << (8 * j);
        switch (tag & 0xfc) {
        case 0x04:
            page = x;
            break;
        case 0x14:
            logical = x;
            break;
        case 0x24:
            upper = x;
            break;
        case 0x34:
        case 0x44:
        case 0x54:
        case 0x64:
            break;
        case 0x74:
            width = x;
            break;
        case 0x94:
            count = x;
            break;
        case 0x84:
            if (id_seen || cursor || !x || x > 255)
                return false;
            p->id = x;
            id_seen = true;
            break;
        case 0x08:
            if (usages >= 32 || x > 65535)
                return false;
            explicit_usage[usages++] = x;
            break;
        case 0x18:
            min = x;
            break;
        case 0x28:
            max = x;
            break;
        case 0xa0:
            if (level++ == 0) {
                if (app || x != 1 || page != 1 || usages != 1 ||
                    (explicit_usage[0] != 4 && explicit_usage[0] != 5))
                    return false;
                app = true;
            }
            break;
        case 0xc0:
            if (!level)
                return false;
            level--;
            break;
        case 0x80:
            if (!level || !width || width > 32 || !count || count > 512 ||
                cursor + width * count > 512)
                return false;
            if (x & 1) {
                // A constant trailer may be expressed either as one 9-bit field or 9 single bits.
                if (cursor != 23 || width * count != 9)
                    layout = false;
            } else if (page == 9) {
                if (x != 2 || width != 1 || logical != 0 || upper != 1 || count > 32u - p->count)
                    return false;
                if (usages) {
                    if (usages != count || min || max)
                        return false;
                } else if (!min || min > 65535 || max != min + count - 1)
                    return false;
                for (unsigned j = 0; j < count; j++) {
                    uint32_t u = usages ? explicit_usage[j] : min + j;
                    if (u != p->count + 1u)
                        return false;
                    p->offsets[p->count++] = cursor + j;
                }
                if (cursor != 0 || count != 23)
                    layout = false;
            } else {
                if (page != 1 || (x & 3) != 2)
                    return false;
                layout = false;
            }
            cursor += width * count;
            break;
        case 0x90:
        case 0xb0:
            break;
        default:
            return false;
        }
        if ((tag & 12) == 0) {
            min = max = usages = 0;
        }
    }
    if (level || !app || !p->count)
        return false;
    unsigned bytes = (cursor + 7) / 8 + id_seen;
    if (bytes > p->ep.mps)
        return false;
    p->bytes = bytes;
    if (layout && p->count == 23 && cursor == 32 && !id_seen && p->ep.in == 0x81 &&
        p->ep.mps == 4) {
        p->type = V2_HID;
        p->a1 = 16;
        p->a2 = 32;
    } else {
        if (p->ep.pid == 0x4841 && p->ep.vid == 0x1209)
            return false;
        p->type = HID_BUTTONS;
    }
    return true;
}

Profile profile_read(Endpoint ep, const uint8_t *desc, size_t n) {
    Profile p = {.ep = ep};
    if (!ep.full_speed || !(ep.in & 128) || !(ep.in & 15) || (ep.in & 112) || !ep.mps ||
        ep.mps > 64 || !ep.interval)
        return p;
    if (ep.cls == 0xff && ep.sub == 0x5d && ep.proto == 1 && ep.vid == 0x1209 && ep.pid == 0x4842 &&
        ep.mps == 32) {
        p.type = V2_XUSB;
        p.bytes = 20;
        p.a1 = 16;
        p.a2 = 32;
        return p;
    }
    if (ep.cls == 3 && !ep.sub && !ep.proto && ep.mps < 64 && parse_hid(&p, desc, n))
        return p;
    return (Profile){.ep = ep};
}

bool decode(const Profile *p, const uint8_t *d, size_t n, uint32_t *buttons) {
    if (!d || n != p->bytes || !n || p->type == RAW)
        return false;
    if (p->type == V2_XUSB) {
        if (d[0] || d[1] != 20)
            return false;
        *buttons = d[3] | ((uint32_t)d[2] << 8);
        return true;
    }
    if (p->id && *d++ != p->id)
        return false;
    uint32_t bits = 0;
    for (unsigned i = 0; i < p->count; i++) {
        unsigned k = p->offsets[i];
        if (d[k / 8] & (1u << (k % 8)))
            bits |= UINT32_C(1) << i;
    }
    *buttons = bits;
    return true;
}

void ring_init(Ring *q) {
    atomic_init(&q->head, 0);
    atomic_init(&q->tail, 0);
    q->peak = 0;
}
bool ring_put(Ring *q, const Event *e) {
    unsigned h = atomic_load_explicit(&q->head, memory_order_relaxed);
    unsigned fill = h - atomic_load_explicit(&q->tail, memory_order_acquire);
    if (fill >= QUEUE)
        return false;
    q->slots[h % QUEUE] = *e;
    if (fill + 1 > q->peak)
        q->peak = fill + 1;
    atomic_store_explicit(&q->head, h + 1, memory_order_release);
    return true;
}
bool ring_get(Ring *q, Event *e) {
    unsigned t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    if (t == atomic_load_explicit(&q->head, memory_order_acquire))
        return false;
    *e = q->slots[t % QUEUE];
    atomic_store_explicit(&q->tail, t + 1, memory_order_release);
    return true;
}
bool ring_empty(const Ring *q) {
    return atomic_load(&q->head) == atomic_load(&q->tail);
}
void poll_init(Poll *p, uint32_t session, uint8_t interval) {
    *p = (Poll){.session = session, .period = interval};
}
bool poll_begin(Poll *p, uint16_t frame) {
    // Use the FS frame field for wrap arithmetic even when HFNUM exposes more bits.
    uint16_t candidate = (frame + 1u) & 0x7ffu;
    if (!p->period || p->active)
        return false;
    if (p->started) {
        uint16_t late = (candidate - p->next) & 0x7ffu;
        if (late >= 0x400)
            return false;
        p->missed += (late + p->period - 1) / p->period;
    }
    p->started = p->active = true;
    p->next = (candidate + p->period) & 0x7ffu;
    p->serial++;
    return true;
}
bool poll_finish(Poll *p, Ring *q, uint32_t serial, Transfer status, uint32_t now, uint16_t frame,
                 const uint8_t *buf, size_t len) {
    if (!p->active || serial != p->serial) {
        p->duplicate_irq++;
        return true;
    }
    p->active = false;
    Event e = {
        .tick = now, .session = p->session, .serial = serial, .frame = frame, .status = status};
    if (len > PACKET || (!buf && len))
        e.status = TRANSFER_ERROR;
    if (e.status == DATA) {
        if (p->data++)
            p->interval_ticks = now - p->last_data;
        p->last_data = now;
        e.size = len;
        if (len)
            memcpy(e.data, buf, len);
    } else if (e.status == NAK)
        p->nak++;
    else
        p->errors++;
    return ring_put(q, &e);
}
