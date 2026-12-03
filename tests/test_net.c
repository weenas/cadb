/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include "cadb/net.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct mock {
    unsigned send_calls;
    unsigned recv_calls;
    unsigned closes;
    uint8_t sent[8];
    size_t sent_n;
    uint8_t source[8];
    size_t source_n;
    size_t source_at;
    uint32_t timeout;
    const cadb_cancel_t *cancel;
    bool zero_send;
} mock_t;

static cadb_err_t mconnect(void *v, const cadb_endpoint_t *e, uint32_t t,
                           const cadb_cancel_t *c, cadb_socket_t *h)
{
    mock_t *m = v;
    (void)e;
    m->timeout = t;
    m->cancel = c;
    *h = 9;
    return CADB_OK;
}

static cadb_err_t msend(void *v, cadb_socket_t h, const uint8_t *b, size_t n,
                        uint32_t t, const cadb_cancel_t *c, size_t *out)
{
    mock_t *m = v;
    (void)h;
    m->send_calls++;
    m->timeout = t;
    m->cancel = c;
    if (m->zero_send) {
        *out = 0;
        return CADB_OK;
    }
    *out = n > 2u ? 2u : n;
    memcpy(m->sent + m->sent_n, b, *out);
    m->sent_n += *out;
    return CADB_OK;
}

static cadb_err_t mrecv(void *v, cadb_socket_t h, uint8_t *b, size_t n,
                        uint32_t t, const cadb_cancel_t *c, size_t *out)
{
    mock_t *m = v;
    (void)h;
    m->recv_calls++;
    m->timeout = t;
    m->cancel = c;
    *out = n > 1u ? 1u : n;
    if (*out > m->source_n - m->source_at) {
        *out = m->source_n - m->source_at;
    }
    if (*out > 0u) {
        memcpy(b, m->source + m->source_at, *out);
    }
    m->source_at += *out;
    return CADB_OK;
}

static void mclose(void *v, cadb_socket_t h)
{
    mock_t *m = v;
    (void)h;
    m->closes++;
}

static void test_short_io(void)
{
    mock_t m = {0};
    const cadb_net_ops_t ops = {mconnect, msend, mrecv, mclose, NULL};
    cadb_net_config_t c = {&ops, &m, 77u};
    cadb_net_t *n = NULL;
    cadb_cancel_t *cancel = NULL;
    uint8_t data[] = {1u, 2u, 3u, 4u};
    uint8_t out[4] = {0};

    assert(cadb_cancel_create(&cancel) == CADB_OK);
    assert(!cadb_cancel_is_triggered(cancel));
    assert(cadb_net_create(&c, &n) == CADB_OK);
    assert(cadb_net_send_all(n, 9, data, 4u, 0u, cancel) == CADB_OK);
    assert(m.sent_n == 4u && memcmp(m.sent, data, 4u) == 0 &&
           m.send_calls == 2u);

    memcpy(m.source, data, 4u);
    m.source_n = 4u;
    assert(cadb_net_receive_exact(n, 9, out, 4u, 0u, cancel) == CADB_OK);
    assert(memcmp(data, out, 4u) == 0 && m.recv_calls == 4u);
    assert(m.timeout == 77u && m.cancel == cancel);

    cadb_net_close(n, 9);
    assert(m.closes == 1u);
    cadb_net_destroy(n);
    cadb_cancel_destroy(cancel);
}

static void test_no_progress(void)
{
    mock_t m = {0};
    const cadb_net_ops_t ops = {mconnect, msend, mrecv, mclose, NULL};
    cadb_net_config_t c = {&ops, &m, 10u};
    cadb_net_t *n = NULL;
    uint8_t x = 1u;

    m.zero_send = true;
    assert(cadb_net_create(&c, &n) == CADB_OK);
    assert(cadb_net_send_all(n, 1, &x, 1u, 5u, NULL) == CADB_ERR_IO);
    cadb_net_destroy(n);
}

static void test_pre_cancelled_io(void)
{
    mock_t m = {0};
    const cadb_net_ops_t ops = {mconnect, msend, mrecv, mclose, NULL};
    cadb_net_config_t c = {&ops, &m, 10u};
    cadb_net_t *n = NULL;
    cadb_cancel_t *cancel = NULL;
    uint8_t x = 1u;

    assert(cadb_cancel_create(&cancel) == CADB_OK);
    cadb_cancel_trigger(cancel);
    assert(cadb_cancel_is_triggered(cancel));
    assert(cadb_net_create(&c, &n) == CADB_OK);
    assert(cadb_net_send_all(n, 1, &x, 1u, 5u, cancel) == CADB_ERR_CANCELLED);
    assert(m.send_calls == 0u);

    cadb_cancel_reset(cancel);
    assert(!cadb_cancel_is_triggered(cancel));
    cadb_net_destroy(n);
    cadb_cancel_destroy(cancel);
}

int main(void)
{
    test_short_io();
    test_no_progress();
    test_pre_cancelled_io();
    puts("Net abstraction tests passed");
    return 0;
}
