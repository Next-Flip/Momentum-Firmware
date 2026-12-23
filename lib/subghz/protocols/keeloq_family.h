/*
 * keeloq_family.h - KeeLoq code word family identification, status and CRC bits
 *
 * Pure C, no Flipper Zero dependencies.
 *
 * Field layout (all families, transmitted LSB first, bit 0 on air first):
 *   bit  0..31  hopping code (encrypted)
 *   bit 32..59  serial number, 28 bit
 *   bit 60..63  function code, 4 bit
 *   bit 64      VLOW (HCS200: fixed '1')
 *   bit 65..66  CRC[0], CRC[1]                    HCS360/361, HCS362/410
 *   bit 65..68  CRC[0], CRC[1], QUE[0], QUE[1]    HCS362/410 only
 *
 * The 32 bit fixed part (bits 32..63) is byte compatible with the stock
 * decoder: serial = fix & 0x0FFFFFFF, btn = fix >> 28.
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "keeloq_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KEELOQ_FAMILY_DESC_LEN 72u

typedef enum {
    KeeloqFamilyNone = 0,
    KeeloqFamily66, /**< HCS200/201/300/301/320 : 66 bit, 2 status bits   */
    KeeloqFamily67, /**< HCS360/361             : 67 bit, VLOW + 2 CRC    */
    KeeloqFamily69, /**< HCS362/410             : 69 bit, VLOW + CRC + QUE */
} KeeloqFamily;

typedef struct {
    KeeloqFamily family;
    const char* family_name; /**< "HCS200/201/300/301/320" */
    const char* chip_hint; /**< best guess, e.g. "HCS300/301/320" */
    uint8_t total_bits;
    bool vlow;
    bool crc_present;
    uint8_t crc_rx;
    uint8_t crc_calc;
    bool crc_ok;
    bool queue_present;
    uint8_t queue; /**< 2 bit button queue */
    bool disc_ok;
    uint8_t disc_matched; /**< 8, 10 or 12 matching discrimination bits */
} KeeloqFamilyInfo;

/** Family implied by the code word length, KeeloqFamilyNone when illegal. */
KeeloqFamily keeloq_family_from_bits(uint8_t total_bits);

/** Printable family name of all encoders sharing this word length. */
const char* keeloq_family_name(KeeloqFamily family);

/**
 * CRC over the 65 transmitted bits before the CRC field (DS40189D EQUATION 3-1).
 * @param data   transmitted bits 0..63 (bit 63 = first bit on air)
 * @param vlow   transmitted bit 64
 * @return 2 bit CRC, bit0 = CRC[0], bit1 = CRC[1]
 */
uint8_t keeloq_crc2(uint64_t data, uint8_t vlow);

/**
 * Decode everything the frame carries besides the 32 bit hopping code.
 * @param frame   received frame
 * @param decrypt 32 bit decrypted hopping code, 0 when no key is known
 * @param serial  28 bit serial number taken from the fixed part
 * @param out     result, untouched content is not defined when false is returned
 * @return true when the frame length maps to a known family
 */
bool keeloq_family_analyze(
    const KeeloqFrame* frame,
    uint32_t decrypt,
    uint32_t serial,
    KeeloqFamilyInfo* out);

/** One line summary for get_string(), e.g. "HCS300/301/320 TE400 VLOW:0 DISC:8/8" */
size_t keeloq_family_describe(const KeeloqFamilyInfo* info, char* buf, size_t len);

/** Status bit string ("V:0" / "V:0 CRC:2/2" / "V:0 CRC:2/2 Q:1"), for the UI. */
size_t keeloq_family_status_text(const KeeloqFamilyInfo* info, char* buf, size_t len);

#ifdef __cplusplus
}
#endif
