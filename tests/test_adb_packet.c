/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include "cadb/cadb.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void test_round_trip_and_wire_fields(void)
{
    const uint8_t payload[] = {0x01u, 0x7fu, 0xffu};
    cadb_packet_t input = {CADB_CMD_WRTE, 0x12345678u, 7u, payload,
                           (uint32_t)sizeof(payload), 0u};
    cadb_packet_t output;
    uint8_t header[CADB_HEADER_SIZE];

    assert(cadb_encode_header(&input, header) == CADB_OK);
    assert(load_le32(&header[0]) == CADB_CMD_WRTE);
    assert(load_le32(&header[4]) == 0x12345678u);
    assert(load_le32(&header[8]) == 7u);
    assert(load_le32(&header[12]) == sizeof(payload));
    assert(load_le32(&header[16]) == 0x17fu);
    assert(load_le32(&header[20]) == (CADB_CMD_WRTE ^ UINT32_MAX));

    assert(cadb_decode_header(header, &output) == CADB_OK);
    assert(output.command == input.command);
    assert(output.arg0 == input.arg0);
    assert(output.arg1 == input.arg1);
    assert(output.payload_length == input.payload_length);
    assert(output.payload == NULL);

    output.checksum = 0u;
    assert(cadb_validate_payload(&output, payload, sizeof(payload)) == CADB_OK);
    output.checksum = 0xdeadbeefu;
    assert(cadb_validate_payload(&output, payload, sizeof(payload)) ==
           CADB_ERR_PROTOCOL);
}

static void test_empty_payload(void)
{
    cadb_packet_t input = {CADB_CMD_CNXN, 0u, 0u, NULL, 0u, 0u};
    cadb_packet_t output;
    uint8_t header[CADB_HEADER_SIZE];

    assert(cadb_encode_header(&input, header) == CADB_OK);
    assert(load_le32(&header[12]) == 0u);
    assert(load_le32(&header[16]) == 0u);
    assert(cadb_decode_header(header, &output) == CADB_OK);
}

static void test_reject_bad_magic_and_arguments(void)
{
    cadb_packet_t input = {CADB_CMD_OKAY, 1u, 2u, NULL, 0u, 0u};
    cadb_packet_t output;
    uint8_t header[CADB_HEADER_SIZE];

    assert(cadb_encode_header(&input, header) == CADB_OK);
    input.payload_length = CADB_MAX_PAYLOAD + 1u;
    input.payload = (const uint8_t *)"x";
    assert(cadb_encode_header(&input, header) == CADB_ERR_PROTOCOL);

    input.payload_length = 0u;
    input.payload = NULL;
    assert(cadb_encode_header(&input, header) == CADB_OK);

    header[12] = (uint8_t)((CADB_MAX_PAYLOAD + 1u) & 0xffu);
    header[13] = (uint8_t)(((CADB_MAX_PAYLOAD + 1u) >> 8) & 0xffu);
    header[14] = (uint8_t)(((CADB_MAX_PAYLOAD + 1u) >> 16) & 0xffu);
    header[15] = (uint8_t)(((CADB_MAX_PAYLOAD + 1u) >> 24) & 0xffu);
    assert(cadb_decode_header(header, &output) == CADB_ERR_PROTOCOL);

    assert(cadb_encode_header(&input, header) == CADB_OK);
    header[20] ^= 0x01u;
    assert(cadb_decode_header(header, &output) == CADB_ERR_PROTOCOL);
    assert(cadb_encode_header(NULL, header) == CADB_ERR_INVALID_ARGUMENT);
    assert(cadb_decode_header(header, NULL) == CADB_ERR_INVALID_ARGUMENT);
    input.payload_length = 1u;
    assert(cadb_encode_header(&input, header) == CADB_ERR_INVALID_ARGUMENT);
}

static void test_version_and_error_strings(void)
{
    assert(strcmp(cadb_version_string(), CADB_VERSION_STRING) == 0);
    assert(cadb_version_number() > 0u);
    assert(strcmp(cadb_err_str(CADB_OK), "CADB_OK") == 0);
    assert(strcmp(cadb_err_str(CADB_ERR_CANCELLED), "CADB_ERR_CANCELLED") == 0);
}

int main(void)
{
    test_round_trip_and_wire_fields();
    test_empty_payload();
    test_reject_bad_magic_and_arguments();
    test_version_and_error_strings();
    puts("ADB packet header tests passed");
    return 0;
}
