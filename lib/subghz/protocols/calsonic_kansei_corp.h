#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_CALSONIC_KANSEI_CORP_NAME "Calsonic Kansei Corp"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SubGhzProtocolDecoderCalsonicKanseiCorp SubGhzProtocolDecoderCalsonicKanseiCorp;
typedef struct SubGhzProtocolEncoderCalsonicKanseiCorp SubGhzProtocolEncoderCalsonicKanseiCorp;

extern const SubGhzProtocolDecoder subghz_protocol_calsonic_kansei_corp_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_calsonic_kansei_corp_encoder;
extern const SubGhzProtocol subghz_protocol_calsonic_kansei_corp;

/**
 * Allocate SubGhzProtocolEncoderCalsonicKanseiCorp.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolEncoderCalsonicKanseiCorp* pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 */
void* subghz_protocol_encoder_calsonic_kansei_corp_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolEncoderCalsonicKanseiCorp.
 * @param context Pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 */
void subghz_protocol_encoder_calsonic_kansei_corp_free(void* context);

/**
 * Deserialize and generating an upload to send.
 * @param context Pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus subghz_protocol_encoder_calsonic_kansei_corp_deserialize(
    void* context,
    FlipperFormat* flipper_format);

/**
 * Forced transmission stop.
 * @param context Pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 */
void subghz_protocol_encoder_calsonic_kansei_corp_stop(void* context);

/**
 * Getting the level and duration of the upload to be loaded into DMA.
 * @param context Pointer to a SubGhzProtocolEncoderCalsonicKanseiCorp instance
 * @return LevelDuration
 */
LevelDuration subghz_protocol_encoder_calsonic_kansei_corp_yield(void* context);

/**
 * Allocate SubGhzProtocolDecoderCalsonicKanseiCorp.
 * @param environment Pointer to a SubGhzEnvironment instance
 * @return SubGhzProtocolDecoderCalsonicKanseiCorp* pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 */
void* subghz_protocol_decoder_calsonic_kansei_corp_alloc(SubGhzEnvironment* environment);

/**
 * Free SubGhzProtocolDecoderCalsonicKanseiCorp.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 */
void subghz_protocol_decoder_calsonic_kansei_corp_free(void* context);

/**
 * Reset decoder SubGhzProtocolDecoderCalsonicKanseiCorp.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 */
void subghz_protocol_decoder_calsonic_kansei_corp_reset(void* context);

/**
 * Parse a raw sequence of levels and durations received from the air.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 * @param level Signal level true-high false-low
 * @param duration Duration of this level in, us
 */
void subghz_protocol_decoder_calsonic_kansei_corp_feed(
    void* context,
    bool level,
    uint32_t duration);

/**
 * Getting the hash sum of the last randomly received parcel.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 * @return hash Hash sum
 */
uint32_t subghz_protocol_decoder_calsonic_kansei_corp_get_hash_data(void* context);

/**
 * Serialize data SubGhzProtocolDecoderCalsonicKanseiCorp.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @param preset The modulation on which the signal was received, SubGhzRadioPreset
 * @return status
 */
SubGhzProtocolStatus subghz_protocol_decoder_calsonic_kansei_corp_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);

/**
 * Deserialize data SubGhzProtocolDecoderCalsonicKanseiCorp.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 * @param flipper_format Pointer to a FlipperFormat instance
 * @return status
 */
SubGhzProtocolStatus subghz_protocol_decoder_calsonic_kansei_corp_deserialize(
    void* context,
    FlipperFormat* flipper_format);

/**
 * Getting a textual representation of the received data.
 * @param context Pointer to a SubGhzProtocolDecoderCalsonicKanseiCorp instance
 * @param output Resulting text
 */
void subghz_protocol_decoder_calsonic_kansei_corp_get_string(void* context, FuriString* output);

#ifdef __cplusplus
}
#endif
