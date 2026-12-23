/**
 * @file nfc_emulation_sync_core.h
 * @brief SDK-independent building blocks for live (dynamic) NFC card emulation.
 *
 * This module deliberately depends on nothing but the C standard library so that
 * it can be unit-tested on a regular PC (see selftest/ in the patch bundle).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Result of comparing two emulated memory images. */
typedef struct {
    size_t count; /**< Number of differing units (blocks/pages). */
    size_t first; /**< Index of the first differing unit (valid if count > 0). */
    size_t last; /**< Index of the last differing unit (valid if count > 0). */
} NfcEmuDiff;

/**
 * @brief Compare two images split into fixed-size units.
 *
 * @param[in] old_data image currently held by the application.
 * @param[in] new_data image currently used by the listener (may be modified by a reader).
 * @param[in] unit_size size of one unit in bytes (16 for MIFARE Classic blocks, 4 for UL pages).
 * @param[in] unit_count number of units in each image.
 * @returns diff description; count == 0 when the images are identical.
 */
NfcEmuDiff nfc_emu_diff_units(
    const uint8_t* old_data,
    const uint8_t* new_data,
    size_t unit_size,
    size_t unit_count);

/** Convert "name.nfc" / "name.shd" to the path of the original .nfc file. */
bool nfc_emu_original_path(const char* path, char* out, size_t out_size);

/** Convert "name.nfc" (or "name.shd") to the path of the companion .shd file. */
bool nfc_emu_shadow_path(const char* path, char* out, size_t out_size);

/** Debounce state: prevents writing to the SD card while a reader is talking to us. */
typedef struct {
    uint32_t idle_ticks; /**< Silence required before the state is considered settled. */
    uint32_t last_change; /**< Tick of the most recent observed modification. */
} NfcEmuFlushState;

void nfc_emu_flush_state_reset(NfcEmuFlushState* state, uint32_t idle_ticks, uint32_t now);

void nfc_emu_flush_state_mark_changed(NfcEmuFlushState* state, uint32_t now);

/**
 * @brief Decide whether the pending changes may be written to the SD card right now.
 *
 * @returns true if there are pending changes and the emulated image has been
 *          stable for at least idle_ticks.
 */
bool nfc_emu_flush_state_should_save(
    const NfcEmuFlushState* state,
    bool dirty,
    uint32_t now);

#ifdef __cplusplus
}
#endif