/*
 * keeloq_frame.h - KeeLoq (Microchip HCS2xx/HCS3xx/HCS4xx) full-frame receiver
 *
 * Pure C, no Flipper Zero dependencies: compiles on the firmware and on a PC.
 *
 * Differences against the stock Momentum keeloq decoder:
 *  - elemental period (TE) is calibrated from the header low time (TE = header_low / 10)
 *    instead of being hard coded to 400 us, so 200 us and 100 us remotes decode too
 *  - the whole code word is captured: 66 bit (HCS200/201/300/301/320),
 *    67 bit (HCS360/361) and 69 bit (HCS362/410). The first 64 bits are kept in
 *    `data` with exactly the same bit order as SubGhzBlockGeneric.data, so .sub
 *    files and the keystore code stay valid; the trailing 2/3/5 bits go to `tail`
 *  - every bit is validated against the calibrated TE (width + complement), and
 *    the AN662 "three sample" rule is applied in edge form
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KEELOQ_FRAME_BITS_MIN 66u /**< shortest legal code word (HCS200..HCS320) */
#define KEELOQ_FRAME_BITS_MAX 69u /**< longest legal code word (HCS362/HCS410) */
#define KEELOQ_FRAME_DATA_BITS 64u /**< bits held in the 64 bit data word          */
#define KEELOQ_FRAME_TAIL_MAX 5u /**< bits that do not fit into data (2/3/5)     */

/**
 * One received KeeLoq code word.
 *
 * data  : transmitted bits 0..63. Bit 63 is the first bit on air, bit 0 the 64th.
 *         Identical layout to SubGhzBlockGeneric.data (which is fed MSB first),
 *         therefore subghz_protocol_blocks_reverse_key(data, 64) still yields
 *         hop = low 32 bit, fix = high 32 bit.
 * tail  : transmitted bits 64.. , bit 0 of `tail` is the first extra bit.
 *         bit0 = VLOW, then CRC[0], CRC[1], then QUE[0], QUE[1] (family pending).
 * te_us : elemental period measured on the header, 0 when not measured.
 */
typedef struct {
    bool valid;
    uint64_t data;
    uint32_t tail;
    uint8_t total_bits; /**< 66 / 67 / 69 */
    uint32_t te_us; /**< calibrated TE */
    uint8_t preamble_pulses; /**< preamble half periods counted before the header */
    uint8_t bit_errors; /**< bits accepted outside the nominal window */
    uint32_t guard_us; /**< low time that terminated the frame */
} KeeloqFrame;

typedef struct KeeloqRx KeeloqRx;

KeeloqRx* keeloq_rx_alloc(void);
void keeloq_rx_free(KeeloqRx* rx);
void keeloq_rx_reset(KeeloqRx* rx);

/**
 * Feed one edge.
 * @param rx       receiver instance
 * @param level    true for a high (carrier on) pulse, false for low
 * @param duration pulse width in microseconds
 * @return true when this edge completed a code word (keeloq_rx_frame() is valid)
 */
bool keeloq_rx_feed(KeeloqRx* rx, bool level, uint32_t duration);

/** Frame completed by the last feed() call (valid until the next feed()). */
const KeeloqFrame* keeloq_rx_frame(const KeeloqRx* rx);

/** Last implemented TE, useful for the UI before a frame is complete. */
uint32_t keeloq_rx_last_te(const KeeloqRx* rx);

#ifdef __cplusplus
}
#endif
