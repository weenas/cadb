/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#define _POSIX_C_SOURCE 200809L
#include "cadb/sync.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct mock_peer {
    uint8_t incoming[131072];
    size_t incoming_length;
    size_t incoming_offset;
    uint8_t sync_record[70000];
    size_t sync_length;
    size_t data_chunks;
    size_t max_data_chunk;
    size_t min_data_chunk;
    size_t total_data_bytes;
    uint32_t local_id;
    uint32_t remote_id;
    uint32_t pending_payload_length;
    uint32_t pending_command;
    uint32_t pending_arg0;
    uint32_t pending_arg1;
} mock_peer_t;

static void queue_packet(mock_peer_t *peer, uint32_t command, uint32_t arg0,
                         uint32_t arg1, const uint8_t *payload, uint32_t length)
{
    cadb_packet_t packet = {command, arg0, arg1, payload, length, 0u};
    uint8_t header[CADB_HEADER_SIZE];
    assert(peer->incoming_length + sizeof(header) + length <=
           sizeof(peer->incoming));
    assert(cadb_encode_header(&packet, header) == CADB_OK);
    memcpy(peer->incoming + peer->incoming_length, header, sizeof(header));
    peer->incoming_length += sizeof(header);
    if (length > 0u) {
        memcpy(peer->incoming + peer->incoming_length, payload, length);
        peer->incoming_length += length;
    }
}

static cadb_err_t mock_connect(void *context, const cadb_endpoint_t *endpoint,
                               uint32_t timeout_ms, const cadb_cancel_t *cancel,
                               cadb_socket_t *out_handle)
{
    (void)context;
    (void)endpoint;
    (void)timeout_ms;
    (void)cancel;
    *out_handle = 1;
    return CADB_OK;
}

static void consume_sync_records(mock_peer_t *peer)
{
    while (peer->sync_length >= 8u) {
        uint32_t length = (uint32_t)peer->sync_record[4] |
                          ((uint32_t)peer->sync_record[5] << 8) |
                          ((uint32_t)peer->sync_record[6] << 16) |
                          ((uint32_t)peer->sync_record[7] << 24);
        size_t record_length;

        /* DONE has no payload: its size field is the file size, not a
           payload length, so the record is exactly 8 bytes. */
        if (memcmp(peer->sync_record, "DONE", 4) == 0) {
            record_length = 8u;
        } else {
            record_length = 8u + (size_t)length;
        }
        assert(record_length <= sizeof(peer->sync_record));
        if (peer->sync_length < record_length) {
            return;
        }
        if (memcmp(peer->sync_record, "DATA", 4) == 0) {
            peer->data_chunks++;
            peer->total_data_bytes += length;
            if (length > peer->max_data_chunk) {
                peer->max_data_chunk = length;
            }
            if (peer->min_data_chunk == 0u || length < peer->min_data_chunk) {
                peer->min_data_chunk = length;
            }
        } else if (memcmp(peer->sync_record, "DONE", 4) == 0) {
            static const uint8_t reply[8] = {'O', 'K', 'A', 'Y', 0, 0, 0, 0};

            assert(length == (uint32_t)peer->total_data_bytes);
            queue_packet(peer, CADB_CMD_WRTE, peer->remote_id, peer->local_id,
                         reply, sizeof(reply));
        }
        memmove(peer->sync_record, peer->sync_record + record_length,
                peer->sync_length - record_length);
        peer->sync_length -= record_length;
    }
}

static cadb_err_t mock_send(void *context, cadb_socket_t handle,
                            const uint8_t *data, size_t length,
                            uint32_t timeout_ms, const cadb_cancel_t *cancel,
                            size_t *out_sent)
{
    mock_peer_t *peer = context;
    cadb_packet_t packet;
    (void)handle;
    (void)timeout_ms;
    (void)cancel;
    *out_sent = length;

    if (peer->pending_payload_length > 0u) {
        assert(length <= peer->pending_payload_length);
        if (peer->pending_command == CADB_CMD_WRTE) {
            assert(peer->sync_length + length <= sizeof(peer->sync_record));
            memcpy(peer->sync_record + peer->sync_length, data, length);
            peer->sync_length += length;
            peer->pending_payload_length -= (uint32_t)length;
            if (peer->pending_payload_length == 0u) {
                queue_packet(peer, CADB_CMD_OKAY, peer->remote_id,
                             peer->local_id, NULL, 0u);
                consume_sync_records(peer);
            }
        } else {
            peer->pending_payload_length -= (uint32_t)length;
            if (peer->pending_payload_length == 0u &&
                peer->pending_command == CADB_CMD_CNXN) {
                queue_packet(peer, CADB_CMD_CNXN, CADB_PROTOCOL_VERSION, 4096u,
                             NULL, 0u);
            } else if (peer->pending_payload_length == 0u &&
                       peer->pending_command == CADB_CMD_OPEN) {
                peer->local_id = peer->pending_arg0;
                peer->remote_id++;
                queue_packet(peer, CADB_CMD_OKAY, peer->remote_id,
                             peer->local_id, NULL, 0u);
            }
        }
        return CADB_OK;
    }

    if (length != CADB_HEADER_SIZE ||
        cadb_decode_header(data, &packet) != CADB_OK) {
        return CADB_OK;
    }
    if (packet.payload_length > 0u) {
        peer->pending_payload_length = packet.payload_length;
        peer->pending_command = packet.command;
        peer->pending_arg0 = packet.arg0;
        peer->pending_arg1 = packet.arg1;
        if (packet.command == CADB_CMD_WRTE) {
            peer->local_id = packet.arg0;
            peer->remote_id = packet.arg1;
        }
        return CADB_OK;
    }
    if (packet.command == CADB_CMD_CNXN) {
        queue_packet(peer, CADB_CMD_CNXN, CADB_PROTOCOL_VERSION, 4096u, NULL,
                     0u);
    } else if (packet.command == CADB_CMD_OPEN) {
        peer->local_id = packet.arg0;
        peer->remote_id++;
        queue_packet(peer, CADB_CMD_OKAY, peer->remote_id, peer->local_id, NULL,
                     0u);
    }
    return CADB_OK;
}

static cadb_err_t mock_receive(void *context, cadb_socket_t handle,
                               uint8_t *buffer, size_t capacity,
                               uint32_t timeout_ms, const cadb_cancel_t *cancel,
                               size_t *out_received)
{
    mock_peer_t *peer = context;
    size_t available = peer->incoming_length - peer->incoming_offset;
    size_t count = available < capacity ? available : capacity;
    (void)handle;
    (void)timeout_ms;
    (void)cancel;
    if (count == 0u) {
        return CADB_ERR_IO;
    }
    memcpy(buffer, peer->incoming + peer->incoming_offset, count);
    peer->incoming_offset += count;
    *out_received = count;
    if (peer->incoming_offset == peer->incoming_length) {
        peer->incoming_offset = 0u;
        peer->incoming_length = 0u;
    }
    return CADB_OK;
}

static void mock_close(void *context, cadb_socket_t handle)
{
    (void)context;
    (void)handle;
}

static void check_file_size(size_t size, size_t expected_chunks)
{
    mock_peer_t peer = {0};
    cadb_net_ops_t ops = {mock_connect, mock_send, mock_receive, mock_close,
                          NULL};
    cadb_net_config_t net_config = {&ops, &peer, 100u};
    cadb_endpoint_t endpoint = {{0}, 1u};
    cadb_config_t adb_config = {0};
    cadb_sync_config_t sync_config = {0};
    cadb_net_t *net = NULL;
    cadb_t *adb = NULL;
    cadb_sync_t *sync = NULL;
    char path[] = "/tmp/cadb-sync-boundary-XXXXXX";
    int file = mkstemp(path);
    uint8_t data[65537];
    size_t written = 0;

    assert(file >= 0);
    memset(data, 'X', sizeof(data));
    while (written < size) {
        ssize_t count = write(file, data + written, size - written);
        assert(count > 0);
        written += (size_t)count;
    }
    assert(close(file) == 0);

    assert(cadb_net_create(&net_config, &net) == CADB_OK);
    assert(cadb_net_connect(net, &endpoint, 100u, NULL,
                            &adb_config.socket_handle) == CADB_OK);
    adb_config.net = net;
    adb_config.max_payload = 4096u;
    assert(cadb_create(&adb_config, &adb) == CADB_OK);
    assert(cadb_connect(adb, NULL) == CADB_OK);

    sync_config.adb = adb;
    sync_config.chunk_size = CADB_SYNC_MAX_CHUNK_SIZE;
    assert(cadb_sync_create(&sync_config, &sync) == CADB_OK);
    assert(cadb_sync_push_file(sync, path, "/data/local/tmp/../bad.apk",
                               0644u, NULL) == CADB_ERR_INVALID_ARGUMENT);
    assert(cadb_sync_push_file(sync, path, "/data/local/tmp/a,b.apk", 0644u,
                               NULL) == CADB_ERR_INVALID_ARGUMENT);
    assert(cadb_sync_push_file(sync, path, "/data/local/tmp/./bad.apk",
                               0644u, NULL) == CADB_ERR_INVALID_ARGUMENT);
    assert(cadb_sync_push_file(sync, path, "/", 0644u, NULL) ==
           CADB_ERR_INVALID_ARGUMENT);
    assert(cadb_sync_push_file(sync, path, "relative.apk", 0644u, NULL) ==
           CADB_ERR_INVALID_ARGUMENT);
    assert(peer.data_chunks == 0u);
    assert(cadb_sync_push_file(sync, path, "/data/local/tmp/test.apk", 0644u,
                               NULL) == CADB_OK);
    assert(peer.data_chunks == expected_chunks);
    assert(peer.max_data_chunk <= CADB_SYNC_MAX_CHUNK_SIZE);
    assert(peer.total_data_bytes == size);
    if (size <= CADB_SYNC_MAX_CHUNK_SIZE) {
        assert(peer.max_data_chunk == size);
    }
    if (size == CADB_SYNC_MAX_CHUNK_SIZE + 1u) {
        assert(peer.max_data_chunk == CADB_SYNC_MAX_CHUNK_SIZE);
        assert(peer.min_data_chunk == 1u);
    }

    cadb_sync_destroy(sync);
    cadb_destroy(adb);
    cadb_net_close(net, adb_config.socket_handle);
    cadb_net_destroy(net);
    assert(unlink(path) == 0);
}

int main(void)
{
    check_file_size(0u, 0u);
    check_file_size(65535u, 1u);
    check_file_size(65536u, 1u);
    check_file_size(65537u, 2u);
    puts("SYNC chunk boundary tests passed");
    return 0;
}
