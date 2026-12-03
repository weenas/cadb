/* SPDX-License-Identifier: MIT */
/*
 * Minimal zero-dependency cadb sample.
 * Connects directly to an unauthenticated adbd endpoint over TCP (e.g. an
 * emulator or ro.adb.secure=0 device) and executes a shell command.
 *
 * For devices requiring ADB RSA AUTH, see examples/adb_cli.c for how to supply
 * cadb_auth_provider_t callbacks.
 */
#include "cadb/cadb.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <host> <port> [shell command]\n", prog);
}

int main(int argc, char **argv)
{
    const char *host;
    const char *command = "getprop ro.product.model";
    char *end = NULL;
    unsigned long port;
    char service[2048];
    uint8_t response[16384];
    size_t response_len = 0;

    cadb_net_t *net = NULL;
    cadb_t *adb = NULL;
    cadb_socket_t sock = CADB_INVALID_SOCKET;
    cadb_net_config_t net_cfg = {0};
    cadb_endpoint_t endpoint = {0};
    cadb_config_t adb_cfg = {0};
    cadb_err_t err = CADB_OK;
    int exit_code = 1;

    if (argc < 3 || argc > 4) {
        print_usage(argv[0]);
        return 2;
    }

    host = argv[1];
    if (argc == 4) {
        command = argv[3];
    }

    errno = 0;
    port = strtoul(argv[2], &end, 10);
    if (errno != 0 || end == NULL || *end != '\0' || port == 0 ||
        port > 65535 || strlen(host) >= sizeof(endpoint.host) ||
        snprintf(service, sizeof(service), "shell:%s", command) >=
            (int)sizeof(service)) {
        print_usage(argv[0]);
        return 2;
    }

    memcpy(endpoint.host, host, strlen(host) + 1);
    endpoint.port = (uint16_t)port;

    net_cfg.default_timeout_ms = 5000;
    err = cadb_net_create(&net_cfg, &net);
    if (err != CADB_OK) {
        goto fail;
    }

    err = cadb_net_connect(net, &endpoint, 5000, NULL, &sock);
    if (err != CADB_OK) {
        goto fail;
    }

    adb_cfg.net = net;
    adb_cfg.socket_handle = sock;
    adb_cfg.timeout_ms = 5000;
    /* Set adb_cfg.auth.sign / adb_cfg.auth.get_public_key for RSA AUTH. */
    err = cadb_create(&adb_cfg, &adb);
    if (err != CADB_OK) {
        goto fail;
    }

    err = cadb_connect(adb, NULL);
    if (err != CADB_OK) {
        goto fail;
    }

    fprintf(stderr, "Connected (peer: %s, max_payload: %u)\n",
            cadb_get_peer_banner(adb), (unsigned int)cadb_get_max_payload(adb));

    err = cadb_exec(adb, service, response, sizeof(response) - 1, &response_len,
                    NULL);
    if (err != CADB_OK) {
        goto fail;
    }

    response[response_len] = '\0';
    if (response_len > 0) {
        fwrite(response, 1, response_len, stdout);
    }
    exit_code = 0;
    goto cleanup;

fail:
    fprintf(stderr, "cadb error: %s (%d)\n", cadb_err_str(err), (int)err);

cleanup:
    cadb_destroy(adb);
    if (sock != CADB_INVALID_SOCKET) {
        cadb_net_close(net, sock);
    }
    cadb_net_destroy(net);
    return exit_code;
}
