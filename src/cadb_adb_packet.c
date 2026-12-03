/* SPDX-License-Identifier: MIT */
#include "cadb/adb.h"
#include "cadb_internal.h"

static uint32_t payload_checksum(const uint8_t *payload, uint32_t length)
{
    uint32_t sum = 0;
    uint32_t i;

    for (i = 0; i < length; ++i) {
        sum += payload[i];
    }
    return sum;
}

cadb_err_t cadb_encode_header(const cadb_packet_t *packet,
                              uint8_t header[CADB_HEADER_SIZE])
{
    if (packet == NULL || header == NULL ||
        (packet->payload_length > 0u && packet->payload == NULL)) {
        return CADB_ERR_INVALID_ARGUMENT;
    }
    if (packet->payload_length > CADB_MAX_PAYLOAD) {
        return CADB_ERR_PROTOCOL;
    }

    cadb_store_le32(&header[0], packet->command);
    cadb_store_le32(&header[4], packet->arg0);
    cadb_store_le32(&header[8], packet->arg1);
    cadb_store_le32(&header[12], packet->payload_length);
    cadb_store_le32(&header[16],
                    payload_checksum(packet->payload, packet->payload_length));
    cadb_store_le32(&header[20], packet->command ^ UINT32_MAX);
    return CADB_OK;
}

cadb_err_t cadb_decode_header(const uint8_t header[CADB_HEADER_SIZE],
                              cadb_packet_t *out_packet)
{
    uint32_t command;

    if (header == NULL || out_packet == NULL) {
        return CADB_ERR_INVALID_ARGUMENT;
    }

    command = cadb_load_le32(&header[0]);
    if (cadb_load_le32(&header[20]) != (command ^ UINT32_MAX)) {
        return CADB_ERR_PROTOCOL;
    }

    out_packet->command = command;
    out_packet->arg0 = cadb_load_le32(&header[4]);
    out_packet->arg1 = cadb_load_le32(&header[8]);
    out_packet->payload_length = cadb_load_le32(&header[12]);
    if (out_packet->payload_length > CADB_MAX_PAYLOAD) {
        return CADB_ERR_PROTOCOL;
    }
    out_packet->checksum = cadb_load_le32(&header[16]);
    out_packet->payload = NULL;
    return CADB_OK;
}

cadb_err_t cadb_validate_payload(const cadb_packet_t *packet,
                                 const uint8_t *payload, size_t length)
{
    if (packet == NULL || (length > 0u && payload == NULL)) {
        return CADB_ERR_INVALID_ARGUMENT;
    }
    if (length != packet->payload_length || length > CADB_MAX_PAYLOAD) {
        return CADB_ERR_PROTOCOL;
    }
    /* ADB protocol >= 0x01000001 permits omitting checksums (0). */
    if (packet->checksum == 0u) {
        return CADB_OK;
    }
    return payload_checksum(payload, (uint32_t)length) == packet->checksum
               ? CADB_OK
               : CADB_ERR_PROTOCOL;
}
