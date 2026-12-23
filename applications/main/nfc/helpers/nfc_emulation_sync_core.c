#include "nfc_emulation_sync_core.h"

#include <string.h>

NfcEmuDiff nfc_emu_diff_units(
    const uint8_t* old_data,
    const uint8_t* new_data,
    size_t unit_size,
    size_t unit_count) {
    NfcEmuDiff diff = {.count = 0, .first = 0, .last = 0};

    if(!old_data || !new_data || unit_size == 0 || unit_count == 0) {
        return diff;
    }

    bool have_first = false;
    for(size_t i = 0; i < unit_count; i++) {
        const uint8_t* old_unit = old_data + i * unit_size;
        const uint8_t* new_unit = new_data + i * unit_size;

        if(memcmp(old_unit, new_unit, unit_size) == 0) continue;

        if(!have_first) {
            diff.first = i;
            have_first = true;
        }
        diff.last = i;
        diff.count++;
    }

    return diff;
}

/** Replace the file name extension with `ext` (which must start with a dot). */
static bool nfc_emu_replace_extension(const char* path, const char* ext, char* out, size_t out_size) {
    if(!path || !out || out_size == 0) return false;

    size_t len = strlen(path);
    if(len == 0) return false;

    // Find the last '.' that belongs to the file name, not to a directory name.
    size_t dot = len;
    for(size_t i = len; i > 0; i--) {
        char c = path[i - 1];
        if(c == '/') break;
        if(c == '.') {
            dot = i - 1;
            break;
        }
    }

    if(dot == len) return false; // no extension at all

    size_t base_len = dot;
    size_t ext_len = strlen(ext);
    if(base_len + ext_len + 1 > out_size) return false;

    memcpy(out, path, base_len);
    memcpy(out + base_len, ext, ext_len);
    out[base_len + ext_len] = '\0';

    return true;
}

bool nfc_emu_original_path(const char* path, char* out, size_t out_size) {
    if(!path) return false;

    size_t len = strlen(path);
    if(len == 0) return false;

    // Already an .nfc path: keep it as is (but still validate the buffer size).
    if(len > 4 && strcmp(path + len - 4, ".nfc") == 0) {
        if(len + 1 > out_size) return false;
        memcpy(out, path, len + 1);
        return true;
    }

    return nfc_emu_replace_extension(path, ".nfc", out, out_size);
}

bool nfc_emu_shadow_path(const char* path, char* out, size_t out_size) {
    return nfc_emu_replace_extension(path, ".shd", out, out_size);
}

void nfc_emu_flush_state_reset(NfcEmuFlushState* state, uint32_t idle_ticks, uint32_t now) {
    if(!state) return;

    state->idle_ticks = idle_ticks;
    state->last_change = now;
}

void nfc_emu_flush_state_mark_changed(NfcEmuFlushState* state, uint32_t now) {
    if(!state) return;

    state->last_change = now;
}

bool nfc_emu_flush_state_should_save(
    const NfcEmuFlushState* state,
    bool dirty,
    uint32_t now) {
    if(!state || !dirty) return false;

    // Unsigned arithmetic keeps this correct across tick counter wrap-around.
    return (uint32_t)(now - state->last_change) >= state->idle_ticks;
}