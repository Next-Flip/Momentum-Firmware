/**
 * @file nfc_emulation_sync.h
 * @brief Live (dynamic) card emulation: propagate reader-made changes back into the
 *        application data and (when idle) into the emulated .nfc file on the SD card.
 *
 * Without this module the edits performed by a reader only live inside the listener's
 * private copy of the card data and are flushed to a .shd shadow file when the
 * emulation is stopped. With it enabled, the application data is kept in sync in
 * real time, the changes are shown in the emulation log, and the original .nfc file
 * is rewritten once the emulated image has been stable for a short while.
 */
#pragma once

#include "nfc/nfc_app.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Start watching the running emulation for changes made by a reader.
 *
 * Does nothing when live emulation is disabled in the Momentum settings.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
void nfc_emulation_sync_start(NfcApp* instance);

/**
 * @brief Stop watching, push the last pending changes and save them to the SD card.
 *
 * Safe to call when the sync was never started.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
void nfc_emulation_sync_stop(NfcApp* instance);

/**
 * @brief One polling iteration: pull changes from the listener, log them, save when idle.
 *
 * Exposed for the timer callback and for the shutdown path.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
void nfc_emulation_sync_tick(NfcApp* instance);

#ifdef __cplusplus
}
#endif