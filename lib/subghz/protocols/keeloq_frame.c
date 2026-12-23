#include "keeloq_frame.h"

#include <stdlib.h>
#include <string.h>

/* Capture window for the elemental period.
 * DS21143B Table 8-4: TE = 260..660 us for the 400 us device,
 * DS40189D (HCS362/410) Table: BSEL[1:0] -> TE = 100 / 200 / 400 / 800 us
 * with +/-10% oscillator. The official reference decoders (HCS512/HCS515)
 * only accept 100..400 us, we also cover the 800 us devices and let the
 * bit checks reject the rest. */
#define KEELOQ_TE_MIN_US 90u
#define KEELOQ_TE_MAX_US 900u

/* header low time = 10 TE -> 0.9 ms .. 9.0 ms, keep some slack */
#define KEELOQ_HEADER_MIN_US 800u
#define KEELOQ_HEADER_MAX_US 9600u

/* the header low must be clearly longer than a preamble element */
#define KEELOQ_HEADER_RATIO 3u

/* soft timing errors we still accept inside one code word */
#define KEELOQ_MAX_SOFT_ERRORS 1u

typedef enum {
    KeeloqRxStageWait = 0,
    KeeloqRxStageBits,
} KeeloqRxStage;

struct KeeloqRx {
    uint8_t stage;
    uint32_t te; /* calibrated elemental period */
    uint32_t last_high;
    bool have_high;
    uint32_t sync_high; /* candidate 10 TE high sync pulse (HCS361 variant) */
    bool have_sync;
    uint8_t preamble;
    uint8_t preamble_used;
    uint8_t nbits;
    uint64_t data;
    uint32_t tail;
    uint8_t errors;
    uint32_t guard_us;
    KeeloqFrame frame;
};

static void keeloq_rx_clear_word(KeeloqRx* rx) {
    rx->nbits = 0;
    rx->data = 0;
    rx->tail = 0;
    rx->errors = 0;
    rx->guard_us = 0;
    rx->have_high = false;
    rx->have_sync = false;
}

KeeloqRx* keeloq_rx_alloc(void) {
    KeeloqRx* rx = malloc(sizeof(KeeloqRx));
    if(rx) {
        memset(rx, 0, sizeof(KeeloqRx));
        keeloq_rx_reset(rx);
    }
    return rx;
}

void keeloq_rx_free(KeeloqRx* rx) {
    free(rx);
}

void keeloq_rx_reset(KeeloqRx* rx) {
    if(!rx) return;
    memset(rx, 0, sizeof(KeeloqRx));
    rx->stage = KeeloqRxStageWait;
}

uint32_t keeloq_rx_last_te(const KeeloqRx* rx) {
    return rx ? rx->te : 0;
}

const KeeloqFrame* keeloq_rx_frame(const KeeloqRx* rx) {
    return rx ? &rx->frame : NULL;
}

/* Bit value from the high and low width of one PWM bit.
 * bit 1 : 1 TE high + 2 TE low      (AN662: the second element is the
 *        complement of the data bit, so a wide low means a logical one)
 * bit 0 : 2 TE high + 1 TE low
 * @return 0/1, or -1 when the bit is outside the acceptance window */
static int8_t
    keeloq_rx_classify(uint32_t te, uint32_t high, uint32_t low, bool* soft_error) {
    uint32_t total = high + low;
    uint32_t te3 = te * 3u;
    *soft_error = false;
    if(total * 100u < te3 * 80u) return -1;
    if(total * 100u > te3 * 135u) return -1;

    uint8_t bit = (high * 2u < total) ? 1u : 0u;
    if(bit == 1u) {
        if(high * 100u > te * 160u || high * 100u < te * 50u) *soft_error = true;
    } else {
        if(high * 100u < te * 140u || high * 100u > te * 250u) *soft_error = true;
    }
    return (int8_t)bit;
}

/* Bit value when only the high time is known (the low merged into the guard). */
static int8_t keeloq_rx_classify_high_only(uint32_t te, uint32_t high) {
    if(high * 100u >= te * 55u && high * 100u <= te * 155u) return 1;
    if(high * 100u > te * 150u && high * 100u <= te * 250u) return 0;
    return -1;
}

static bool keeloq_rx_push_bit(KeeloqRx* rx, uint8_t bit) {
    if(rx->nbits >= KEELOQ_FRAME_BITS_MAX) return false;
    if(rx->nbits < KEELOQ_FRAME_DATA_BITS) {
        rx->data = (rx->data << 1) | (uint64_t)bit;
    } else {
        rx->tail |= (uint32_t)bit << (rx->nbits - KEELOQ_FRAME_DATA_BITS);
    }
    rx->nbits++;
    return true;
}

static bool keeloq_rx_finish(KeeloqRx* rx) {
    bool ok = false;
    rx->frame.data = 0;
    rx->frame.tail = 0;
    rx->frame.total_bits = rx->nbits;
    rx->frame.te_us = rx->te;
    rx->frame.preamble_pulses = rx->preamble_used;
    rx->frame.bit_errors = rx->errors;
    rx->frame.guard_us = rx->guard_us;
    rx->frame.valid = false;

    if(rx->nbits >= KEELOQ_FRAME_BITS_MIN && rx->nbits <= KEELOQ_FRAME_BITS_MAX &&
       rx->errors <= KEELOQ_MAX_SOFT_ERRORS) {
        rx->frame.valid = true;
        rx->frame.data = rx->data;
        rx->frame.tail = rx->tail;
        ok = true;
    }
    return ok;
}

bool keeloq_rx_feed(KeeloqRx* rx, bool level, uint32_t duration) {
    if(!rx || duration == 0) return false;

    /* ---- rising edge: remember the width, the decision is taken on the low ---- */
    if(level) {
        if(rx->stage == KeeloqRxStageBits && rx->have_high) {
            /* a high directly after a high: the signal broke, drop the word */
            keeloq_rx_clear_word(rx);
            rx->stage = KeeloqRxStageWait;
            rx->preamble = 0;
        }
        rx->last_high = duration;
        rx->have_high = true;
        /* HCS361 on Superrollo style remotes puts the sync *before* the gap as a 10 TE
         * high pulse (10 TE high, then the usual 10 TE low). Remember it here, the
         * decision is taken on the following low. */
        if(rx->stage == KeeloqRxStageWait && rx->preamble > 2u &&
           duration >= KEELOQ_HEADER_MIN_US && duration <= KEELOQ_HEADER_MAX_US &&
           duration / 10u >= KEELOQ_TE_MIN_US && duration / 10u <= KEELOQ_TE_MAX_US) {
            rx->sync_high = duration;
            rx->have_sync = true;
        }
        return false;
    }

    /* ---- falling edge ---- */
    if(!rx->have_high) {
        /* low without a preceding high: ignore, but do not keep a stale state */
        return false;
    }
    rx->have_high = false;

    if(rx->stage == KeeloqRxStageWait) {
        /* header: a low of 10 TE, clearly longer than the preamble elements */
        if(duration >= KEELOQ_HEADER_MIN_US && duration <= KEELOQ_HEADER_MAX_US &&
           duration > rx->last_high * KEELOQ_HEADER_RATIO) {
            uint32_t te = duration / 10u;
            if(te >= KEELOQ_TE_MIN_US && te <= KEELOQ_TE_MAX_US) {
                rx->te = te;
                rx->preamble_used = rx->preamble;
                keeloq_rx_clear_word(rx);
                rx->stage = KeeloqRxStageBits;
                return false;
            }
        }
        /* header variant: 10 TE high sync, then a low of about the same length
         * (HCS361 as used by Superrollo GW60, TE 450 us) */
        if(rx->have_sync) {
            uint32_t hi = rx->sync_high;
            rx->have_sync = false;
            if(duration >= KEELOQ_HEADER_MIN_US && duration <= KEELOQ_HEADER_MAX_US &&
               duration * 2u >= hi && duration <= hi * 2u) {
                uint32_t te = hi / 10u;
                if(te >= KEELOQ_TE_MIN_US && te <= KEELOQ_TE_MAX_US) {
                    rx->te = te;
                    rx->preamble_used = rx->preamble;
                    keeloq_rx_clear_word(rx);
                    rx->stage = KeeloqRxStageBits;
                    return false;
                }
            }
        }
        /* preamble element (or noise): keep counting for the quality report */
        if(duration > rx->last_high * KEELOQ_HEADER_RATIO) {
            rx->preamble = 0;
        } else if(rx->preamble < 0xFFu) {
            rx->preamble++;
        }
        return false;
    }

    /* ---- inside a code word ---- */
    if(duration * 100u > rx->te * 300u) {
        /* guard time: the pending high is the last bit of the word */
        int8_t bit = keeloq_rx_classify_high_only(rx->te, rx->last_high);
        if(bit < 0) {
            keeloq_rx_clear_word(rx);
            rx->stage = KeeloqRxStageWait;
            rx->preamble = 0;
            return false;
        }
        if(!keeloq_rx_push_bit(rx, (uint8_t)bit)) {
            keeloq_rx_clear_word(rx);
            rx->stage = KeeloqRxStageWait;
            rx->preamble = 0;
            return false;
        }
        rx->guard_us = duration;
        bool ok = keeloq_rx_finish(rx);
        keeloq_rx_clear_word(rx);
        rx->stage = KeeloqRxStageWait;
        rx->preamble = 0;
        return ok;
    }

    bool soft_error = false;
    int8_t bit = keeloq_rx_classify(rx->te, rx->last_high, duration, &soft_error);
    if(bit < 0) {
        keeloq_rx_clear_word(rx);
        rx->stage = KeeloqRxStageWait;
        rx->preamble = 0;
        return false;
    }
    if(soft_error) rx->errors++;
    if(!keeloq_rx_push_bit(rx, (uint8_t)bit)) {
        keeloq_rx_clear_word(rx);
        rx->stage = KeeloqRxStageWait;
        rx->preamble = 0;
    }
    return false;
}
