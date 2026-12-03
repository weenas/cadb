/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include "cadb/discovery.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct scan_mock {
    unsigned close_count;
    unsigned found_count;
} scan_mock_t;

static cadb_err_t mock_connect(void *context, const cadb_endpoint_t *endpoint,
                               uint32_t timeout_ms, const cadb_cancel_t *cancel,
                               cadb_socket_t *out_handle)
{
    (void)context;
    (void)timeout_ms;
    (void)cancel;
    if (strcmp(endpoint->host, "10.0.0.2") != 0) {
        return CADB_ERR_IO;
    }
    *out_handle = 2;
    return CADB_OK;
}

static cadb_err_t mock_send(void *context, cadb_socket_t handle,
                            const uint8_t *data, size_t length,
                            uint32_t timeout_ms, const cadb_cancel_t *cancel,
                            size_t *out_sent)
{
    (void)context;
    (void)handle;
    (void)data;
    (void)length;
    (void)timeout_ms;
    (void)cancel;
    (void)out_sent;
    return CADB_ERR_IO;
}

static cadb_err_t mock_receive(void *context, cadb_socket_t handle,
                               uint8_t *buffer, size_t capacity,
                               uint32_t timeout_ms, const cadb_cancel_t *cancel,
                               size_t *out_received)
{
    (void)context;
    (void)handle;
    (void)buffer;
    (void)capacity;
    (void)timeout_ms;
    (void)cancel;
    (void)out_received;
    return CADB_ERR_IO;
}

static void mock_close(void *context, cadb_socket_t handle)
{
    scan_mock_t *mock = context;
    assert(handle == 2);
    mock->close_count++;
}

static cadb_err_t on_found(void *context, const cadb_device_info_t *device)
{
    scan_mock_t *mock = context;
    assert(device->kind == CADB_DEVICE_KIND_GENERIC_LAN);
    assert(device->state == CADB_DEVICE_DISCONNECTED);
    assert(strcmp(device->endpoint.host, "10.0.0.2") == 0);
    assert(device->endpoint.port == 5555u);
    mock->found_count++;
    return CADB_OK;
}

int main(void)
{
    scan_mock_t mock = {0};
    cadb_net_ops_t ops = {mock_connect, mock_send, mock_receive, mock_close,
                          NULL};
    cadb_net_config_t config = {&ops, &mock, 100u};
    cadb_discovery_options_t options = {"10.0.0", 1u, 3u, 5555u, 100u};
    cadb_net_t *net = NULL;
    cadb_cancel_t *cancel = NULL;

    assert(cadb_cancel_create(&cancel) == CADB_OK);
    assert(cadb_net_create(&config, &net) == CADB_OK);
    assert(cadb_discover_ipv4_range(net, &options, on_found, &mock, cancel) ==
           CADB_OK);
    assert(mock.found_count == 1u && mock.close_count == 1u);

    cadb_cancel_trigger(cancel);
    assert(cadb_discover_ipv4_range(net, &options, on_found, &mock, cancel) ==
           CADB_ERR_CANCELLED);
    assert(mock.found_count == 1u && mock.close_count == 1u);

    cadb_net_destroy(net);
    cadb_cancel_destroy(cancel);
    puts("IPv4 ADB discovery tests passed");
    return 0;
}
