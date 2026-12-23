#include "keeloq_family.h"

#include <string.h>

/* ---------- small bounded string builder (no stdio / no malloc) ---------- */

typedef struct {
    char* buf;
    size_t cap;
    size_t len;
} KeeloqStr;

static void ks_init(KeeloqStr* s, char* buf, size_t cap) {
    s->buf = buf;
    s->cap = cap;
    s->len = 0;
    if(cap) buf[0] = '\0';
}

static void ks_char(KeeloqStr* s, char c) {
    if(s->len + 1 >= s->cap) return;
    s->buf[s->len++] = c;
    s->buf[s->len] = '\0';
}

static void ks_text(KeeloqStr* s, const char* text) {
    while(*text) ks_char(s, *text++);
}

static void ks_u32(KeeloqStr* s, uint32_t value) {
    char tmp[10];
    uint8_t n = 0;
    do {
        tmp[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while(value && n < sizeof(tmp));
    while(n) ks_char(s, tmp[--n]);
}

static void ks_hex2(KeeloqStr* s, uint8_t value) {
    static const char digits[] = "0123456789ABCDEF";
    ks_char(s, digits[(value >> 4) & 0x0Fu]);
    ks_char(s, digits[value & 0x0Fu]);
}

/* ------------------------------- family -------------------------------- */

KeeloqFamily keeloq_family_from_bits(uint8_t total_bits) {
    switch(total_bits) {
    case 66:
        return KeeloqFamily66;
    case 67:
        return KeeloqFamily67;
    case 69:
        return KeeloqFamily69;
    default:
        return KeeloqFamilyNone;
    }
}

const char* keeloq_family_name(KeeloqFamily family) {
    switch(family) {
    case KeeloqFamily66:
        return "HCS200/201/300/301/320";
    case KeeloqFamily67:
        return "HCS360/361";
    case KeeloqFamily69:
        return "HCS362/410";
    default:
        return "Unknown";
    }
}

/* -------------------------------- CRC ---------------------------------- */

uint8_t keeloq_crc2(uint64_t data, uint8_t vlow) {
    uint8_t crc0 = 0;
    uint8_t crc1 = 0;
    for(uint8_t n = 0; n < 65u; n++) {
        uint8_t din = (n < 64u) ? (uint8_t)((data >> (63u - n)) & 1u) : (uint8_t)(vlow & 1u);
        uint8_t next1 = (uint8_t)(crc0 ^ din); /* CRC[1] = CRC[0] ^ Din        */
        uint8_t next0 = (uint8_t)(next1 ^ crc1); /* CRC[0] = (CRC[0]^Din)^CRC[1] */
        crc1 = next1;
        crc0 = next0;
    }
    return (uint8_t)((crc1 << 1) | crc0);
}

/* ------------------------------ analysis -------------------------------- */

bool keeloq_family_analyze(
    const KeeloqFrame* frame,
    uint32_t decrypt,
    uint32_t serial,
    KeeloqFamilyInfo* out) {
    if(!frame || !out) return false;
    memset(out, 0, sizeof(KeeloqFamilyInfo));

    out->family = keeloq_family_from_bits(frame->total_bits);
    out->total_bits = frame->total_bits;
    out->family_name = keeloq_family_name(out->family);
    if(out->family == KeeloqFamilyNone) return false;

    /* bit 64 is always the low voltage flag */
    out->vlow = (frame->tail & 0x01u) != 0;

    switch(out->family) {
    case KeeloqFamily67:
        out->crc_present = true;
        out->crc_rx = (uint8_t)(((frame->tail >> 1) & 0x01u) | (((frame->tail >> 2) & 0x01u) << 1));
        out->crc_calc = keeloq_crc2(frame->data, (uint8_t)out->vlow);
        out->crc_ok = (out->crc_rx == out->crc_calc);
        break;
    case KeeloqFamily69:
        out->crc_present = true;
        out->crc_rx = (uint8_t)(((frame->tail >> 1) & 0x01u) | (((frame->tail >> 2) & 0x01u) << 1));
        out->crc_calc = keeloq_crc2(frame->data, (uint8_t)out->vlow);
        out->crc_ok = (out->crc_rx == out->crc_calc);
        out->queue_present = true;
        out->queue = (uint8_t)(((frame->tail >> 3) & 0x01u) | (((frame->tail >> 4) & 0x01u) << 1));
        break;
    default:
        break;
    }

    /* discrimination bits live in the decrypted word: btn(4) OVR(2) DISC(n) CNT(16) */
    if(decrypt != 0u) {
        uint32_t disc_low = (decrypt >> 16) & 0xFFu;
        if(disc_low == (serial & 0xFFu)) {
            out->disc_ok = true;
            out->disc_matched = 8;
        }
        if((out->family == KeeloqFamily66) && out->disc_ok) {
            /* HCS200/201 carry the full 12 bit serial in the discrimination field,
             * HCS300/301/320 replace the top 2 bits by the overflow counter, so a
             * 12 bit match identifies the HCS200 family. */
            uint32_t disc12 = (((decrypt >> 26) & 0x03u) << 10) | ((decrypt >> 16) & 0x3FFu);
            if(disc12 == (serial & 0xFFFu)) out->disc_matched = 12;
        }
    }

    switch(out->family) {
    case KeeloqFamily66:
        out->chip_hint = (out->disc_matched >= 12) ? "HCS200/201" : "HCS300/301/320";
        break;
    case KeeloqFamily67:
        out->chip_hint = "HCS360/361";
        break;
    default:
        out->chip_hint = "HCS362/410";
        break;
    }
    return true;
}

size_t keeloq_family_status_text(const KeeloqFamilyInfo* info, char* buf, size_t len) {
    KeeloqStr s;
    ks_init(&s, buf, len);
    if(!info) return 0;

    ks_text(&s, "V:");
    ks_u32(&s, info->vlow ? 1u : 0u);
    if(info->crc_present) {
        ks_text(&s, " CRC:");
        ks_u32(&s, info->crc_rx);
        ks_char(&s, '/');
        ks_u32(&s, info->crc_calc);
        ks_text(&s, info->crc_ok ? " ok" : " BAD");
    }
    if(info->queue_present) {
        ks_text(&s, " Q:");
        ks_u32(&s, info->queue);
    }
    return s.len;
}

size_t keeloq_family_describe(const KeeloqFamilyInfo* info, char* buf, size_t len) {
    KeeloqStr s;
    ks_init(&s, buf, len);
    if(!info) return 0;

    ks_text(&s, info->chip_hint ? info->chip_hint : "Unknown");
    ks_char(&s, ' ');
    ks_u32(&s, info->total_bits);
    ks_text(&s, "b");
    if(info->disc_ok) {
        ks_text(&s, " DISC:");
        ks_u32(&s, info->disc_matched);
        ks_text(&s, "/8");
    } else if(info->total_bits) {
        ks_text(&s, " DISC:?");
    }
    if(info->crc_present) {
        ks_text(&s, " CRC:");
        ks_hex2(&s, info->crc_rx);
        ks_char(&s, '/');
        ks_hex2(&s, info->crc_calc);
    }
    return s.len;
}
