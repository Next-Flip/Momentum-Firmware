#include "calsonic_kansei_corp.h"

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"

#include "../blocks/custom_btn_i.h"

/*
 * Calsonic Kansei Corp / Subaru PWM keyfob (e.g. model TF001, CMIIT ID 2007DJ4539)
 *
 * Physical layer: OOK/AM, 433.92 MHz (also seen on 315 MHz), PWM with constant
 * bit period (~2430 us):
 *   bit 1 = LOW 1600 us + HIGH  800 us
 *   bit 0 = LOW  800 us + HIGH 1600 us
 *   bit value is carried by the LOW part, the HIGH part is its complement.
 *
 * Frame: >= 21 (nominally 75) pairs of 1600/1600 us preamble, LOW 2800 us gap,
 * HIGH 2800 us sync, then 64 data bits (MSB first), then gap/sync again.
 *
 * The 64 bit payload is NOT plain text fields: the 16 bit rolling counter and
 * parts of the high counter byte are stored inverted and scattered over the
 * bytes 4..7, mixed with a serial number dependent rotating mask.
 * Layout of the plain bytes (kb[0] = first transmitted byte):
 *   kb[0] high nibble : fixed key group / relation nibble (0xE on TF001)
 *   kb[0] low  nibble : button (0x1 lock, 0x2 unlock, 0xA third button)
 *   kb[1..3]          : 24 bit serial number (0x411E5B on the reference key)
 *   kb[4..7]          : counter + rotation mask
 * See calsonic_kansei_corp_decode_fields() / _encode_count() for the exact
 * mapping, which is a straight port of the verified reference implementation.
 *
 * There is no checksum in this protocol.
 */

#define TAG "SubGhzProtocolCalsonicKanseiCorp"

#define CALSONIC_TE_SHORT 800
#define CALSONIC_TE_LONG 1600
#define CALSONIC_TE_DELTA 200
#define CALSONIC_SYNC 2800
#define CALSONIC_SYNC_DELTA 800
#define CALSONIC_MIN_HEADER_COUNT 21
#define CALSONIC_PREAMBLE_PAIRS 75
#define CALSONIC_KEY_BITS 64
#define CALSONIC_BTN_LENGTH_BIT 4
#define CALSONIC_CNT_LENGTH_BIT 16
#define CALSONIC_DEFAULT_REPEAT 3

static const SubGhzBlockConst subghz_protocol_calsonic_kansei_corp_const = {
    .te_short = CALSONIC_TE_SHORT,
    .te_long = CALSONIC_TE_LONG,
    .te_delta = CALSONIC_TE_DELTA,
    .min_count_bit_for_found = CALSONIC_KEY_BITS,
};

struct SubGhzProtocolDecoderCalsonicKanseiCorp {
    SubGhzProtocolDecoderBase base;

    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint16_t header_count;
};

struct SubGhzProtocolEncoderCalsonicKanseiCorp {
    SubGhzProtocolEncoderBase base;

    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    uint8_t key_bytes[sizeof(uint64_t)];
};

typedef enum {
    CalsonicKanseiCorpDecoderStepReset = 0,
    CalsonicKanseiCorpDecoderStepHeader,
    CalsonicKanseiCorpDecoderStepSync,
    CalsonicKanseiCorpDecoderStepSaveDuration,
    CalsonicKanseiCorpDecoderStepCheckDuration,
} CalsonicKanseiCorpDecoderStep;

const SubGhzProtocolDecoder subghz_protocol_calsonic_kansei_corp_decoder = {
    .alloc = subghz_protocol_decoder_calsonic_kansei_corp_alloc,
    .free = subghz_protocol_decoder_calsonic_kansei_corp_free,

    .feed = subghz_protocol_decoder_calsonic_kansei_corp_feed,
    .reset = subghz_protocol_decoder_calsonic_kansei_corp_reset,

    .get_hash_data = NULL,
    .get_hash_data_long = subghz_protocol_decoder_calsonic_kansei_corp_get_hash_data,
    .serialize = subghz_protocol_decoder_calsonic_kansei_corp_serialize,
    .deserialize = subghz_protocol_decoder_calsonic_kansei_corp_deserialize,
    .get_string = subghz_protocol_decoder_calsonic_kansei_corp_get_string,
    .get_string_brief = NULL,
};

const SubGhzProtocolEncoder subghz_protocol_calsonic_kansei_corp_encoder = {
    .alloc = subghz_protocol_encoder_calsonic_kansei_corp_alloc,
    .free = subghz_protocol_encoder_calsonic_kansei_corp_free,

    .deserialize = subghz_protocol_encoder_calsonic_kansei_corp_deserialize,
    .stop = subghz_protocol_encoder_calsonic_kansei_corp_stop,
    .yield = subghz_protocol_encoder_calsonic_kansei_corp_yield,
};

const SubGhzProtocol subghz_protocol_calsonic_kansei_corp = {
    .name = SUBGHZ_PROTOCOL_CALSONIC_KANSEI_CORP_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_315 | SubGhzProtocolFlag_AM |
            SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save |
            SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_calsonic_kansei_corp_decoder,
    .encoder = &subghz_protocol_calsonic_kansei_corp_encoder,

    .filter = 0,
};

/** Rotate three bytes left by count bits (port of rotate_left_3bytes). */
static void calsonic_kansei_corp_rotate_left_3bytes(uint8_t* b0, uint8_t* b1, uint8_t* b2, uint8_t count) {
    for(uint8_t i = 0; i < count; i++) {
        uint8_t t = *b0;
        *b0 = (uint8_t)((*b0 << 1) | (*b1 >> 7));
        *b1 = (uint8_t)((*b1 << 1) | (*b2 >> 7));
        *b2 = (uint8_t)((*b2 << 1) | (t >> 7));
    }
}

/** Scattered, inverted counter bits of the low counter byte. byte, mask, bit. */
static const uint8_t calsonic_kansei_corp_lo_map[8][3] = {
    {4, 0x40, 0x01},
    {4, 0x80, 0x02},
    {5, 0x01, 0x04},
    {5, 0x02, 0x08},
    {6, 0x01, 0x10},
    {6, 0x02, 0x20},
    {5, 0x40, 0x40},
    {5, 0x80, 0x80},
};

/**
 * Split a 64 bit payload in its plain fields.
 * @param data 64 bit payload, data >> 56 is the first transmitted byte
 * @param serial 24 bit serial number out
 * @param btn button nibble out
 * @param cnt 16 bit rolling counter out
 */
static void calsonic_kansei_corp_decode_fields(uint64_t data, uint32_t* serial, uint8_t* btn, uint16_t* cnt) {
    uint8_t kb[sizeof(uint64_t)];
    for(size_t i = 0; i < sizeof(uint64_t); i++) {
        kb[i] = (uint8_t)((data >> (56 - 8 * i)) & 0xFF);
    }

    uint8_t lo = 0;
    for(size_t i = 0; i < 8; i++) {
        if((kb[calsonic_kansei_corp_lo_map[i][0]] & calsonic_kansei_corp_lo_map[i][1]) == 0) {
            lo |= calsonic_kansei_corp_lo_map[i][2];
        }
    }

    uint8_t reg_sh1 = (uint8_t)(((kb[7] & 0x0F) << 4) | (kb[5] & 0x0C) | ((kb[6] >> 6) & 0x03));
    uint8_t reg_sh2 = (uint8_t)(((kb[6] & 0x3C) << 2) | ((kb[7] >> 4) & 0x0F));

    uint8_t ser0 = kb[3];
    uint8_t ser1 = kb[1];
    uint8_t ser2 = kb[2];
    calsonic_kansei_corp_rotate_left_3bytes(&ser0, &ser1, &ser2, (uint8_t)(4 + lo));

    uint8_t t1 = ser1 ^ reg_sh1;
    uint8_t t2 = ser2 ^ reg_sh2;

    uint8_t hi = 0;
    if((t1 & 0x10) == 0) hi |= 0x04;
    if((t1 & 0x20) == 0) hi |= 0x08;
    if((t2 & 0x80) == 0) hi |= 0x02;
    if((t2 & 0x40) == 0) hi |= 0x01;
    if((t1 & 0x01) == 0) hi |= 0x40;
    if((t1 & 0x02) == 0) hi |= 0x80;
    if((t2 & 0x08) == 0) hi |= 0x20;
    if((t2 & 0x04) == 0) hi |= 0x10;

    *serial = ((uint32_t)kb[1] << 16) | ((uint32_t)kb[2] << 8) | kb[3];
    *btn = kb[0] & 0x0F;
    *cnt = (uint16_t)(((uint16_t)hi << 8) | lo);
}

/**
 * Write a rolling counter back into the plain key bytes (inverse of
 * calsonic_kansei_corp_decode_fields, port of the reference encode_count).
 * This assumes kb[0] and kb[1..3] already hold the wanted button and serial.
 * @param kb 8 plain key bytes, modified in place
 * @param count 16 bit counter to store
 */
static void calsonic_kansei_corp_encode_count(uint8_t* kb, uint16_t count) {
    uint8_t lo = (uint8_t)(count & 0xFF);
    uint8_t hi = (uint8_t)(count >> 8);

    kb[4] &= (uint8_t)~0xC0;
    kb[5] &= (uint8_t)~0xC3;
    kb[6] &= (uint8_t)~0x03;
    for(size_t i = 0; i < 8; i++) {
        if((lo & calsonic_kansei_corp_lo_map[i][2]) == 0) {
            kb[calsonic_kansei_corp_lo_map[i][0]] |= calsonic_kansei_corp_lo_map[i][1];
        }
    }

    uint8_t ser0 = kb[3];
    uint8_t ser1 = kb[1];
    uint8_t ser2 = kb[2];
    calsonic_kansei_corp_rotate_left_3bytes(&ser0, &ser1, &ser2, (uint8_t)(4 + lo));

    uint8_t rel = ser0 ^ kb[0];
    kb[4] = (uint8_t)((kb[4] & 0xC0) | ((rel >> 2) & 0x3F));
    kb[5] = (uint8_t)((kb[5] & 0xCF) | ((rel << 4) & 0x30));

    uint8_t t1 = 0xFF;
    uint8_t t2 = 0xFF;
    if(hi & 0x04) t1 &= (uint8_t)~0x10;
    if(hi & 0x08) t1 &= (uint8_t)~0x20;
    if(hi & 0x02) t2 &= (uint8_t)~0x80;
    if(hi & 0x01) t2 &= (uint8_t)~0x40;
    if(hi & 0x40) t1 &= (uint8_t)~0x01;
    if(hi & 0x80) t1 &= (uint8_t)~0x02;
    if(hi & 0x20) t2 &= (uint8_t)~0x08;
    if(hi & 0x10) t2 &= (uint8_t)~0x04;

    // Bits the reader ignores still carry the inverted low byte on a real key
    uint8_t nlo = (uint8_t)~lo;
    t1 = (uint8_t)((t1 & 0x33) | ((nlo << 2) & 0xCC));
    t2 = (uint8_t)((t2 & 0xCC) | ((nlo >> 2) & 0x33));

    uint8_t new_sh1 = t1 ^ ser1;
    uint8_t new_sh2 = t2 ^ ser2;

    kb[5] &= (uint8_t)~0x0C;
    kb[6] &= (uint8_t)~0xC0;
    kb[7] = (uint8_t)((kb[7] & 0xF0) | ((new_sh1 >> 4) & 0x0F));
    if(new_sh1 & 0x04) kb[5] |= 0x04;
    if(new_sh1 & 0x08) kb[5] |= 0x08;
    if(new_sh1 & 0x02) kb[6] |= 0x80;
    if(new_sh1 & 0x01) kb[6] |= 0x40;
    kb[6] = (uint8_t)((kb[6] & 0xC3) | ((new_sh2 >> 2) & 0x3C));
    kb[7] = (uint8_t)((kb[7] & 0x0F) | ((new_sh2 << 4) & 0xF0));
}

/** Pack 8 plain key bytes into a 64 bit payload (kb[0] becomes the MSB). */
static uint64_t calsonic_kansei_corp_bytes_to_data(const uint8_t* kb) {
    uint64_t data = 0;
    for(size_t i = 0; i < sizeof(uint64_t); i++) {
        data = (data << 8) | kb[i];
    }
    return data;
}

void* subghz_protocol_encoder_calsonic_kansei_corp_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderCalsonicKanseiCorp* instance =
        malloc(sizeof(SubGhzProtocolEncoderCalsonicKanseiCorp));

    instance->base.protocol = &subghz_protocol_calsonic_kansei_corp;
    instance->generic.protocol_name = instance->base.protocol->name;

    instance->encoder.repeat = CALSONIC_DEFAULT_REPEAT;
    // preamble + gap + sync + 64 bits * 2 + gap + sync
    instance->encoder.size_upload =
        (CALSONIC_PREAMBLE_PAIRS * 2) + 2 + (CALSONIC_KEY_BITS * 2) + 2;
    instance->encoder.upload = malloc(instance->encoder.size_upload * sizeof(LevelDuration));
    instance->encoder.front = 0;
    instance->encoder.is_running = false;
    return instance;
}

void subghz_protocol_encoder_calsonic_kansei_corp_free(void* context) {
    furi_assert(context);
    SubGhzProtocolEncoderCalsonicKanseiCorp* instance = context;
    free(instance->encoder.upload);
    free(instance);
}

/**
 * Generating an upload from the current plain key bytes.
 * @param instance Pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 * @return true On success
 */
static bool
    subghz_protocol_encoder_calsonic_kansei_corp_get_upload(
        SubGhzProtocolEncoderCalsonicKanseiCorp* instance) {
    furi_assert(instance);

    size_t index = 0;

    // Preamble: continuous 800/800 us square wave (high part of the bit cell)
    for(size_t i = 0; i < CALSONIC_PREAMBLE_PAIRS; i++) {
        instance->encoder.upload[index++] = level_duration_make(false, CALSONIC_TE_LONG);
        instance->encoder.upload[index++] = level_duration_make(true, CALSONIC_TE_LONG);
    }

    // Gap and sync
    instance->encoder.upload[index++] = level_duration_make(false, CALSONIC_SYNC);
    instance->encoder.upload[index++] = level_duration_make(true, CALSONIC_SYNC);

    // Payload, first transmitted bit (bit 63) first
    for(size_t i = 0; i < CALSONIC_KEY_BITS; i++) {
        bool bit = (instance->key_bytes[i / 8] >> (7 - (i % 8))) & 0x01;
        if(bit) {
            instance->encoder.upload[index++] = level_duration_make(false, CALSONIC_TE_LONG);
            instance->encoder.upload[index++] = level_duration_make(true, CALSONIC_TE_SHORT);
        } else {
            instance->encoder.upload[index++] = level_duration_make(false, CALSONIC_TE_SHORT);
            instance->encoder.upload[index++] = level_duration_make(true, CALSONIC_TE_LONG);
        }
    }

    // Trailing gap and sync, so back to back repeats look like the real key
    instance->encoder.upload[index++] = level_duration_make(false, CALSONIC_SYNC);
    instance->encoder.upload[index++] = level_duration_make(true, CALSONIC_SYNC);

    furi_assert(index == instance->encoder.size_upload);
    instance->encoder.front = 0;

    return true;
}

SubGhzProtocolStatus subghz_protocol_encoder_calsonic_kansei_corp_deserialize(
    void* context,
    FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolEncoderCalsonicKanseiCorp* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;
    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic, flipper_format, subghz_protocol_calsonic_kansei_corp_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }

        uint32_t serial = 0;
        uint8_t btn = 0;
        uint16_t cnt = 0;
        calsonic_kansei_corp_decode_fields(instance->generic.data, &serial, &btn, &cnt);

        for(size_t i = 0; i < sizeof(uint64_t); i++) {
            instance->key_bytes[i] = (uint8_t)((instance->generic.data >> (56 - 8 * i)) & 0xFF);
        }

        // Optional values
        flipper_format_read_uint32(
            flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1);

        // Button from the signal settings menu, keep the captured one otherwise
        if(subghz_block_generic_global_button_override_get(&btn)) {
            FURI_LOG_D(TAG, "Button changed to 0x%X", btn);
        }
        instance->key_bytes[0] = (uint8_t)((instance->key_bytes[0] & 0xF0) | (btn & 0x0F));

        // Publish the button so "Signal Settings -> Edit Button" stays usable on a
        // saved key file, which only goes through the encoder deserializer.
        subghz_block_generic_global.btn_is_available = true;
        subghz_block_generic_global.btn_length_bit = CALSONIC_BTN_LENGTH_BIT;
        subghz_block_generic_global.current_btn = btn;

        // Rolling counter: honour a manual value, otherwise advance by the rolling
        // counter multiplier. It is 1 for a normal "Send" and 0 when the signal
        // settings screen re-encodes the file just to change the button, so editing
        // the button never burns a counter value.
        uint32_t cnt_override = 0;
        if(subghz_block_generic_global_counter_override_get(&cnt_override)) {
            cnt = (uint16_t)cnt_override;
        } else {
            int32_t mult = furi_hal_subghz_get_rolling_counter_mult();
            if(mult == -0x7FFFFFFF) mult = 1; // not configured, behave like a normal press
            cnt = (uint16_t)(cnt + mult);
        }

        calsonic_kansei_corp_encode_count(instance->key_bytes, cnt);

        instance->generic.data = calsonic_kansei_corp_bytes_to_data(instance->key_bytes);
        instance->generic.data_count_bit = CALSONIC_KEY_BITS;
        instance->generic.serial = serial;
        instance->generic.btn = btn;
        instance->generic.cnt = cnt;

        if(!subghz_protocol_encoder_calsonic_kansei_corp_get_upload(instance)) {
            ret = SubGhzProtocolStatusErrorEncoderGetUpload;
            break;
        }

        // Keep the file in sync with the counter we are about to transmit
        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            break;
        }
        if(!flipper_format_update_hex(
               flipper_format, "Key", instance->key_bytes, sizeof(uint64_t))) {
            FURI_LOG_E(TAG, "Unable to update Key");
            break;
        }
        uint32_t temp = cnt;
        if(!flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &temp, 1)) {
            FURI_LOG_E(TAG, "Unable to update Cnt");
            break;
        }
        temp = serial;
        flipper_format_insert_or_update_uint32(flipper_format, "Serial", &temp, 1);
        temp = btn;
        flipper_format_insert_or_update_uint32(flipper_format, "Btn", &temp, 1);

        instance->encoder.is_running = true;
    } while(false);

    return ret;
}

void subghz_protocol_encoder_calsonic_kansei_corp_stop(void* context) {
    SubGhzProtocolEncoderCalsonicKanseiCorp* instance = context;
    instance->encoder.is_running = false;
}

LevelDuration subghz_protocol_encoder_calsonic_kansei_corp_yield(void* context) {
    SubGhzProtocolEncoderCalsonicKanseiCorp* instance = context;

    if(instance->encoder.repeat == 0 || !instance->encoder.is_running) {
        instance->encoder.is_running = false;
        return level_duration_reset();
    }

    LevelDuration ret = instance->encoder.upload[instance->encoder.front];

    if(++instance->encoder.front == instance->encoder.size_upload) {
        if(!subghz_block_generic_global.endless_tx) instance->encoder.repeat--;
        instance->encoder.front = 0;
    }

    return ret;
}

void* subghz_protocol_decoder_calsonic_kansei_corp_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance =
        malloc(sizeof(SubGhzProtocolDecoderCalsonicKanseiCorp));
    instance->base.protocol = &subghz_protocol_calsonic_kansei_corp;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->header_count = 0;
    return instance;
}

void subghz_protocol_decoder_calsonic_kansei_corp_free(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;
    free(instance);
}

void subghz_protocol_decoder_calsonic_kansei_corp_reset(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;
    instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
    instance->header_count = 0;
}

void subghz_protocol_decoder_calsonic_kansei_corp_feed(
    void* context,
    bool level,
    uint32_t duration) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;

    switch(instance->decoder.parser_step) {
    case CalsonicKanseiCorpDecoderStepReset:
        if(DURATION_DIFF(duration, CALSONIC_TE_LONG) < CALSONIC_TE_DELTA) {
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepHeader;
            instance->header_count = 1;
        }
        break;
    case CalsonicKanseiCorpDecoderStepHeader:
        if(DURATION_DIFF(duration, CALSONIC_TE_LONG) < CALSONIC_TE_DELTA) {
            if(instance->header_count < UINT16_MAX) instance->header_count++;
        } else if(
            (!level) && (DURATION_DIFF(duration, CALSONIC_SYNC) < CALSONIC_SYNC_DELTA) &&
            (instance->header_count >= CALSONIC_MIN_HEADER_COUNT)) {
            // Preamble followed by the gap, sync comes next
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepSync;
        } else {
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
        }
        break;
    case CalsonicKanseiCorpDecoderStepSync:
        if(level && (DURATION_DIFF(duration, CALSONIC_SYNC) < CALSONIC_SYNC_DELTA)) {
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepSaveDuration;
        } else {
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
        }
        break;
    case CalsonicKanseiCorpDecoderStepSaveDuration:
        if(!level) {
            instance->decoder.te_last = duration;
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepCheckDuration;
        } else {
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
        }
        break;
    case CalsonicKanseiCorpDecoderStepCheckDuration:
        if(level) {
            bool is_bit_1 = DURATION_DIFF(instance->decoder.te_last, CALSONIC_TE_LONG) <
                            CALSONIC_TE_DELTA;
            bool is_bit_0 = DURATION_DIFF(instance->decoder.te_last, CALSONIC_TE_SHORT) <
                            CALSONIC_TE_DELTA;
            // The high part is the complement of the low part
            bool high_ok =
                (is_bit_1 && (DURATION_DIFF(duration, CALSONIC_TE_SHORT) <
                              (CALSONIC_TE_DELTA * 2))) ||
                (is_bit_0 &&
                 (DURATION_DIFF(duration, CALSONIC_TE_LONG) < (CALSONIC_TE_DELTA * 2)));

            if((is_bit_1 || is_bit_0) && high_ok) {
                subghz_protocol_blocks_add_bit(&instance->decoder, is_bit_1 ? 1 : 0);

                if(instance->decoder.decode_count_bit == CALSONIC_KEY_BITS) {
                    instance->generic.data = instance->decoder.decode_data;
                    instance->generic.data_count_bit = instance->decoder.decode_count_bit;

                    uint16_t cnt = 0;
                    calsonic_kansei_corp_decode_fields(
                        instance->generic.data,
                        &instance->generic.serial,
                        &instance->generic.btn,
                        &cnt);
                    instance->generic.cnt = cnt;

                    subghz_block_generic_global.btn_is_available = true;
                    subghz_block_generic_global.btn_length_bit = CALSONIC_BTN_LENGTH_BIT;
                    subghz_block_generic_global.current_btn = instance->generic.btn;

                    subghz_block_generic_global.cnt_is_available = true;
                    subghz_block_generic_global.cnt_length_bit = CALSONIC_CNT_LENGTH_BIT;
                    subghz_block_generic_global.current_cnt = instance->generic.cnt;

                    if(instance->base.callback)
                        instance->base.callback(&instance->base, instance->base.context);

                    // Trailer follows, wait for the next frame
                    instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
                } else {
                    instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepSaveDuration;
                }
            } else {
                instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
            }
        } else {
            instance->decoder.parser_step = CalsonicKanseiCorpDecoderStepReset;
        }
        break;
    }
}

uint32_t subghz_protocol_decoder_calsonic_kansei_corp_get_hash_data(void* context) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;
    return subghz_protocol_blocks_get_hash_data_long(
        &instance->decoder, (instance->decoder.decode_count_bit / 8) + 1);
}

SubGhzProtocolStatus subghz_protocol_decoder_calsonic_kansei_corp_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }

    uint32_t temp = CALSONIC_TE_SHORT;
    if(!flipper_format_insert_or_update_uint32(flipper_format, "TE", &temp, 1)) {
        FURI_LOG_E(TAG, "Unable to add TE");
        return SubGhzProtocolStatusErrorParserTe;
    }
    temp = instance->generic.serial;
    if(!flipper_format_insert_or_update_uint32(flipper_format, "Serial", &temp, 1)) {
        FURI_LOG_E(TAG, "Unable to add Serial");
        return SubGhzProtocolStatusErrorParserOthers;
    }
    temp = instance->generic.btn;
    if(!flipper_format_insert_or_update_uint32(flipper_format, "Btn", &temp, 1)) {
        FURI_LOG_E(TAG, "Unable to add Btn");
        return SubGhzProtocolStatusErrorParserOthers;
    }
    temp = instance->generic.cnt;
    if(!flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &temp, 1)) {
        FURI_LOG_E(TAG, "Unable to add Cnt");
        return SubGhzProtocolStatusErrorParserOthers;
    }

    return SubGhzProtocolStatusOk;
}

SubGhzProtocolStatus subghz_protocol_decoder_calsonic_kansei_corp_deserialize(
    void* context,
    FlipperFormat* flipper_format) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;

    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_calsonic_kansei_corp_const.min_count_bit_for_found);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }

    uint16_t cnt = 0;
    calsonic_kansei_corp_decode_fields(
        instance->generic.data,
        &instance->generic.serial,
        &instance->generic.btn,
        &cnt);
    instance->generic.cnt = cnt;

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.btn_length_bit = CALSONIC_BTN_LENGTH_BIT;
    subghz_block_generic_global.current_btn = instance->generic.btn;

    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.cnt_length_bit = CALSONIC_CNT_LENGTH_BIT;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;

    return SubGhzProtocolStatusOk;
}

/** Human readable name for the button nibble, "Other" when unknown. */
static const char* calsonic_kansei_corp_get_btn_name(uint8_t btn) {
    switch(btn) {
    case 0x1:
        return "Unlock";
    case 0x2:
        return "Lock";
    case 0xA:
        return "Trunk";
    default:
        return "Other";
    }
}

void subghz_protocol_decoder_calsonic_kansei_corp_get_string(void* context, FuriString* output) {
    furi_assert(context);
    SubGhzProtocolDecoderCalsonicKanseiCorp* instance = context;

    uint32_t data_hi = (uint32_t)(instance->generic.data >> 32);
    uint32_t data_lo = (uint32_t)instance->generic.data;

    // subghz_protocol_decoder_base_get_string() wipes subghz_block_generic_global right before
    // calling us, so "Saved -> Signal Settings" only sees Edit Counter / Edit Button as available
    // if we republish the values here (same convention as princeton.c and friends).
    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.btn_length_bit = CALSONIC_BTN_LENGTH_BIT;
    subghz_block_generic_global.current_btn = instance->generic.btn;

    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.cnt_length_bit = CALSONIC_CNT_LENGTH_BIT;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;

    furi_string_printf(
        output,
        "Calsonic Kansei Corp 64bit\r\n"
        "Key:0x%08lX%08lX\r\n"
        "Sn:0x%06lX Btn:0x%X %s\r\n"
        "Cnt:0x%04lX",
        data_hi,
        data_lo,
        instance->generic.serial,
        instance->generic.btn,
        calsonic_kansei_corp_get_btn_name(instance->generic.btn),
        instance->generic.cnt);
}
