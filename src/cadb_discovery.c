/* SPDX-License-Identifier: MIT */
#include "cadb/discovery.h"

#include <stdio.h>
#include <string.h>

cadb_err_t cadb_discover_ipv4_range(cadb_net_t *net,
                                    const cadb_discovery_options_t *options,
                                    cadb_device_found_fn callback,
                                    void *context, const cadb_cancel_t *cancel)
{
    char prefix[256];
    unsigned int i;
    unsigned int host_idx;

    if (net == NULL || options == NULL || callback == NULL ||
        options->ipv4_subnet_prefix == NULL ||
        options->ipv4_subnet_prefix[0] == '\0' || options->port == 0u ||
        options->first_host == 0u || options->last_host < options->first_host ||
        options->last_host > 254u) {
        return CADB_ERR_INVALID_ARGUMENT;
    }

    if (strchr(options->ipv4_subnet_prefix, '/') != NULL ||
        snprintf(prefix, sizeof(prefix), "%s", options->ipv4_subnet_prefix) >=
            (int)sizeof(prefix)) {
        return CADB_ERR_INVALID_ARGUMENT;
    }

    for (i = 0; prefix[i] != '\0'; ++i) {
        if (!((prefix[i] >= '0' && prefix[i] <= '9') || prefix[i] == '.')) {
            return CADB_ERR_INVALID_ARGUMENT;
        }
    }

    for (host_idx = options->first_host; host_idx <= options->last_host;
         ++host_idx) {
        cadb_endpoint_t ep = {0};
        cadb_socket_t handle = CADB_INVALID_SOCKET;
        cadb_err_t err;
        cadb_device_info_t info = {0};

        if (cadb_cancel_is_triggered(cancel)) {
            return CADB_ERR_CANCELLED;
        }
        if (snprintf(ep.host, sizeof(ep.host), "%s.%u", prefix, host_idx) >=
            (int)sizeof(ep.host)) {
            return CADB_ERR_INVALID_ARGUMENT;
        }

        ep.port = options->port;
        err = cadb_net_connect(net, &ep, options->timeout_ms, cancel, &handle);
        if (err == CADB_OK) {
            cadb_net_close(net, handle);
            info.kind = CADB_DEVICE_KIND_GENERIC_LAN;
            info.state = CADB_DEVICE_DISCONNECTED;
            info.endpoint = ep;
            err = callback(context, &info);
            if (err != CADB_OK) {
                return err;
            }
        } else if (err == CADB_ERR_CANCELLED) {
            return err;
        }
    }

    return CADB_OK;
}
