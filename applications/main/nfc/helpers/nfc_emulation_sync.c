#include "nfc_emulation_sync.h"

#include "nfc_emulation_sync_core.h"
#include "../nfc_app_i.h"

#include <momentum/momentum.h>

#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>

#include <storage/storage.h>
#include <toolbox/path.h>

#define TAG "NfcEmuSync"

#define NFC_EMU_SYNC_PERIOD_MS (250U)
#define NFC_EMU_SYNC_IDLE_MS   (2500U)
#define NFC_EMU_SYNC_PATH_SIZE (256)
#define NFC_EMU_SYNC_LOG_LIMIT ((size_t)(NFC_LOG_SIZE_MAX - 64))

static bool nfc_emulation_sync_get_live(
    NfcApp* instance,
    NfcProtocol* protocol,
    const NfcDeviceData** live) {
    furi_assert(instance);

    if(!instance->listener) return false;

    NfcProtocol live_protocol = nfc_listener_get_protocol(instance->listener);
    if(nfc_device_get_protocol(instance->nfc_device) != live_protocol) return false;

    const NfcDeviceData* live_data = nfc_listener_get_data(instance->listener, live_protocol);
    if(!live_data) return false;

    *protocol = live_protocol;
    *live = live_data;

    return true;
}

/** Append a line to the emulation log shown on the "Log" screen. */
static void nfc_emulation_sync_log(NfcApp* instance, FuriString* line) {
    if(!instance->text_box_store || !line) return;

    if(furi_string_size(instance->text_box_store) > NFC_EMU_SYNC_LOG_LIMIT) {
        furi_string_reset(instance->text_box_store);
    }

    furi_string_cat(instance->text_box_store, line);
    furi_string_cat(instance->text_box_store, "\n");

    view_dispatcher_send_custom_event(
        instance->view_dispatcher, NfcCustomEventListenerUpdate);
}

static void nfc_emulation_sync_log_diff(
    NfcApp* instance,
    NfcProtocol protocol,
    const NfcDeviceData* live) {
    const NfcDeviceData* current = nfc_device_get_data(instance->nfc_device, protocol);
    if(!current) return;

    NfcEmuDiff diff = {0};
    const char* unit_name = "chunk";

    if(protocol == NfcProtocolMfClassic) {
        const MfClassicData* old_data = current;
        const MfClassicData* new_data = live;

        diff = nfc_emu_diff_units(
            (const uint8_t*)old_data->block,
            (const uint8_t*)new_data->block,
            MF_CLASSIC_BLOCK_SIZE,
            COUNT_OF(old_data->block));
        unit_name = "block";
    } else if(protocol == NfcProtocolMfUltralight) {
        const MfUltralightData* old_data = current;
        const MfUltralightData* new_data = live;

        diff = nfc_emu_diff_units(
            (const uint8_t*)old_data->page,
            (const uint8_t*)new_data->page,
            MF_ULTRALIGHT_PAGE_SIZE,
            COUNT_OF(old_data->page));
        unit_name = "page";
    }

    FuriString* line = furi_string_alloc();

    if(diff.count == 1) {
        furi_string_printf(
            line,
            "W #%lu %s %u written by reader",
            instance->emu_sync_writes + 1,
            unit_name,
            (unsigned)diff.first);
    } else if(diff.count > 1) {
        furi_string_printf(
            line,
            "W #%lu %s %u..%u (%u %ss) written by reader",
            instance->emu_sync_writes + 1,
            unit_name,
            (unsigned)diff.first,
            (unsigned)diff.last,
            (unsigned)diff.count,
            unit_name);
    } else {
        furi_string_printf(
            line, "W #%lu card data changed by reader", instance->emu_sync_writes + 1);
    }

    nfc_emulation_sync_log(instance, line);
    furi_string_free(line);
}

/** Write the current application data into the original .nfc file. */
static bool nfc_emulation_sync_save(NfcApp* instance) {
    furi_assert(instance);

    if(!instance->emu_sync_dirty) return true;

    if(furi_string_empty(instance->file_path)) {
        // Emulating a card that has never been saved: nothing to flush into.
        instance->emu_sync_dirty = false;
        return false;
    }

    char path[NFC_EMU_SYNC_PATH_SIZE];
    if(!nfc_emu_original_path(
           furi_string_get_cstr(instance->file_path), path, sizeof(path))) {
        FURI_LOG_W(TAG, "Cannot derive original path, changes are kept in RAM only");
        instance->emu_sync_dirty = false;
        return false;
    }

    // Suppress the "loading" popup: the save happens in the background, while the
    // emulation screen must stay visible and responsive.
    nfc_device_set_loading_callback(instance->nfc_device, NULL, NULL);
    bool saved = nfc_device_save(instance->nfc_device, path);
    nfc_device_set_loading_callback(instance->nfc_device, nfc_show_loading_popup, instance);

    if(saved) {
        // The .nfc file is now the source of truth: a stale .shd would shadow it on load.
        char shadow_path[NFC_EMU_SYNC_PATH_SIZE];
        if(nfc_emu_shadow_path(path, shadow_path, sizeof(shadow_path))) {
            Storage* storage = furi_record_open(RECORD_STORAGE);
            if(storage_common_exists(storage, shadow_path)) {
                storage_common_remove(storage, shadow_path);
            }
            furi_record_close(RECORD_STORAGE);
        }

        instance->emu_sync_dirty = false;

        FuriString* full_path = furi_string_alloc_set_str(path);
        FuriString* name = furi_string_alloc();
        path_extract_filename(full_path, name, true);
        FuriString* line = furi_string_alloc_printf("Saved to %s.nfc", furi_string_get_cstr(name));
        nfc_emulation_sync_log(instance, line);
        furi_string_free(line);
        furi_string_free(name);
        furi_string_free(full_path);

        FURI_LOG_I(TAG, "Emulated card state saved to %s", path);
    } else {
        FURI_LOG_E(TAG, "Failed to save emulated card state to %s", path);
    }

    return saved;
}

void nfc_emulation_sync_tick(NfcApp* instance) {
    furi_assert(instance);

    NfcProtocol protocol;
    const NfcDeviceData* live;
    if(!nfc_emulation_sync_get_live(instance, &protocol, &live)) return;

    const uint32_t now = furi_get_tick();

    if(nfc_device_is_equal_data(instance->nfc_device, protocol, live)) {
        if(nfc_emu_flush_state_should_save(&instance->emu_sync_flush, instance->emu_sync_dirty, now)) {
            nfc_emulation_sync_save(instance);
        }
        return;
    }

    nfc_emulation_sync_log_diff(instance, protocol, live);

    // Pull the reader-modified image into the application data.
    nfc_device_set_data(instance->nfc_device, protocol, live);

    instance->emu_sync_writes++;
    instance->emu_sync_dirty = true;
    nfc_emu_flush_state_mark_changed(&instance->emu_sync_flush, now);
}

static void nfc_emulation_sync_timer_callback(void* context) {
    NfcApp* instance = context;
    nfc_emulation_sync_tick(instance);
}

void nfc_emulation_sync_start(NfcApp* instance) {
    furi_assert(instance);

    if(!momentum_settings.nfc_live_emulation) return;

    instance->emu_sync_writes = 0;
    instance->emu_sync_dirty = false;
    nfc_emu_flush_state_reset(
        &instance->emu_sync_flush, furi_ms_to_ticks(NFC_EMU_SYNC_IDLE_MS), furi_get_tick());

    if(!instance->emu_sync_timer) {
        instance->emu_sync_timer = furi_timer_alloc(
            nfc_emulation_sync_timer_callback, FuriTimerTypePeriodic, instance);
    }

    furi_timer_start(instance->emu_sync_timer, furi_ms_to_ticks(NFC_EMU_SYNC_PERIOD_MS));
    instance->emu_sync_active = true;
}

void nfc_emulation_sync_stop(NfcApp* instance) {
    furi_assert(instance);

    if(instance->emu_sync_timer) {
        furi_timer_stop(instance->emu_sync_timer);
        furi_timer_free(instance->emu_sync_timer);
        instance->emu_sync_timer = NULL;
    }

    if(!instance->emu_sync_active) return;

    // Pick up whatever happened between the last tick and the scene exit, then flush.
    if(instance->listener) {
        nfc_emulation_sync_tick(instance);
    }

    if(!nfc_emulation_sync_save(instance) && instance->emu_sync_dirty) {
        // Last resort: keep the changes in a shadow file so that they are not lost.
        nfc_save_shadow_file(instance);
        instance->emu_sync_dirty = false;
    }

    instance->emu_sync_active = false;
}