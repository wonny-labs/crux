/* SPDX-License-Identifier: Apache-2.0 */
/*
 * How the provider closes a connection on Zephyr's own TCP, when the client does not answer the
 * close. TEST ONLY. Both ends are in this image (native_stack.conf). A closed TCP connection keeps
 * its network context until the client has closed too, or until the stack gives up, so each case
 * counts the contexts of the server's port. Zephyr's client TCP answers a FIN by itself, so a
 * packet filter takes its answer away, as from a client that keeps its socket open.
 */
#include "crux_ssh_callbacks.h"
#include "crux_ssh_wolf_provider.h"
#include "test_support.h"

#include <zephyr/kernel.h>
#include <zephyr/net/net_context.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/net_pkt_filter.h>
#include <zephyr/net/socket.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define SERVER_PORT 2222 /* The port of the scripted client. */
#define OTHER_PORT 2300
#define TCP_FLAG_FIN 0x01u
#define TCP_FLAG_RST 0x04u

#define ATTEMPTS_MAX 3
#define LOGIN_LIMIT_MS 1000
#define REFUSAL_HOLD_MS 500 /* WOLF_REFUSAL_HOLD_MS */
#define CLOSE_LIMIT_MS 1000 /* WOLF_CLOSE_LIMIT_S */
#define SETTLE_MS 200       /* A few ticks of the provider and of the stack. */

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #condition);                            \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)

static unsigned failures;
static const crux_ssh_test_client_t *client;

/* ---- The packet filter ---- */

static atomic_t
    drop_client_close;           /* The client acknowledges the server's FIN, and closes nothing. */
static atomic_t drop_client_all; /* The client has gone, and answers nothing. */
static atomic_t drop_server_output; /* What the server sends is lost, until it sends it again. */

static bool is_dropped(struct npf_test *test, struct net_pkt *pkt)
{
    const struct net_ipv4_hdr *ip = NET_IPV4_HDR(pkt);
    const struct net_tcp_hdr *tcp = (const struct net_tcp_hdr *)(ip + 1);

    ARG_UNUSED(test);
    if (pkt->buffer->len < sizeof(*ip) + sizeof(*tcp) || ip->proto != NET_IPPROTO_TCP) {
        return false;
    }
    if (tcp->dst_port == net_htons(SERVER_PORT)) {
        return atomic_get(&drop_client_all) != 0 ||
               (atomic_get(&drop_client_close) != 0 &&
                (tcp->flags & (TCP_FLAG_FIN | TCP_FLAG_RST)) != 0u);
    }
    return tcp->src_port == net_htons(SERVER_PORT) && atomic_get(&drop_server_output) != 0;
}

static struct npf_test dropped = {.fn = is_dropped};
static struct npf_rule drop_rule = {.result = NET_DROP, .nb_tests = 1, .tests = {&dropped}};

/* ---- Counting ---- */

static void count_context(struct net_context *context, void *user_data)
{
    if (net_sin(&context->local)->sin_port == net_htons(SERVER_PORT) &&
        net_context_get_state(context) != NET_CONTEXT_LISTENING) {
        ++*(int *)user_data;
    }
}

static int server_contexts(void)
{
    int count = 0;

    net_context_foreach(count_context, &count);
    return count;
}

/* How long until the server's port has no more than this many contexts, or -1 after the limit. */
static int time_until_contexts(int at_most, int limit_ms)
{
    const int64_t from = k_uptime_get();

    while (server_contexts() > at_most) {
        if (k_uptime_get() - from >= limit_ms) {
            return -1;
        }
        k_msleep(10);
    }
    return (int)(k_uptime_get() - from);
}

/* ---- The server ---- */

static atomic_t session_over;
static atomic_t lose_output_at_the_end;
static atomic_t passwords_to_deny; /* What the client answers to the last denial is lost. */

static crux_ssh_auth_result_t accept_password(void *context, const crux_ssh_peer_t *peer,
                                              const char *user, const uint8_t *password,
                                              size_t password_length,
                                              crux_ssh_attachment_t **attachment)
{
    static int any_attachment;

    ARG_UNUSED(context);
    ARG_UNUSED(peer);
    ARG_UNUSED(user);
    ARG_UNUSED(password);
    ARG_UNUSED(password_length);
    if (atomic_get(&passwords_to_deny) > 0) {
        if (atomic_dec(&passwords_to_deny) == 1) {
            atomic_set(&drop_client_all, 1);
        }
        return CRUX_SSH_AUTH_DENIED;
    }
    *attachment = (crux_ssh_attachment_t *)&any_attachment;
    return CRUX_SSH_AUTH_ACCEPTED;
}

static void ignore_closed(void *context, crux_ssh_attachment_t *attachment)
{
    ARG_UNUSED(context);
    ARG_UNUSED(attachment);
}

static bool session_alive(void *context, crux_ssh_attachment_t *attachment)
{
    ARG_UNUSED(context);
    ARG_UNUSED(attachment);
    if (atomic_get(&session_over) == 0) {
        return true;
    }
    if (atomic_get(&lose_output_at_the_end) != 0) {
        atomic_set(&drop_server_output, 1);
    }
    return false;
}

static bool start_server(uint8_t max_connections)
{
    crux_ssh_callbacks_t callbacks = *crux_ssh_callback_table();
    const crux_ssh_config_t config = {
        .port = SERVER_PORT,
        .max_connections = max_connections,
        .max_auth_attempts = ATTEMPTS_MAX,
        .auth_timeout_ms = LOGIN_LIMIT_MS,
        .io_timeout_ms = 100,
        .host_key_type = client->host_key_type,
        .host_key = client->host_key,
        .host_key_length = client->host_key_length,
    };

    test_sessions_fill(&callbacks);
    callbacks.password = accept_password;
    callbacks.connection_closed = ignore_closed;
    callbacks.session_alive = session_alive;
    return crux_ssh_wolf_provider()->start(&config, &callbacks) == CRUX_OK;
}

static bool log_in(int *id)
{
    return client->connect(&client->peer_a, id) && client->password(*id, "operator", 8, "secret") &&
           client->open_channel(*id, "session");
}

static bool open_sftp(int *id)
{
    return log_in(id) && client->channel_request(*id, "subsystem", "sftp", 4) &&
           client->file_handle(*id) != NULL;
}

/* ---- Clients that only connect ---- */

#define RAW_CLIENTS_MAX 16

static int raw_clients[RAW_CLIENTS_MAX];

static int raw_connect(uint16_t port, bool wait)
{
    struct net_sockaddr_in to = {.sin_family = NET_AF_INET,
                                 .sin_port = net_htons(port),
                                 .sin_addr = NET_INADDR_LOOPBACK_INIT};
    int socket = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

    if (socket < 0) {
        return -1;
    }
    if (!wait) {
        (void)zsock_fcntl(socket, ZVFS_F_SETFL, ZVFS_O_NONBLOCK);
    }
    if (zsock_connect(socket, (struct net_sockaddr *)&to, sizeof(to)) != 0 &&
        (wait || errno != EINPROGRESS)) {
        (void)zsock_close(socket);
        return -1;
    }
    return socket;
}

/* Frees the client's own context at once, so that only the server's are left to count. */
static void raw_close(int *socket)
{
    const struct net_linger linger = {.l_onoff = 1, .l_linger = 0};

    if (*socket >= 0) {
        (void)zsock_setsockopt(*socket, ZSOCK_SOL_SOCKET, ZSOCK_SO_LINGER, &linger, sizeof(linger));
        (void)zsock_close(*socket);
        *socket = -1;
    }
}

static void reset_all(void)
{
    /* In this order: the server's closes then meet clients that answer again. */
    atomic_clear(&drop_client_close);
    atomic_clear(&drop_client_all);
    atomic_clear(&drop_server_output);
    atomic_clear(&session_over);
    atomic_clear(&lose_output_at_the_end);
    atomic_clear(&passwords_to_deny);
    for (size_t i = 0; i < ARRAY_SIZE(raw_clients); ++i) {
        raw_close(&raw_clients[i]);
    }
    test_client_reset();
    k_sleep(K_SECONDS(30)); /* Every timer of the stack has run out, whatever the case left. */
}

/* Zephyr's minimal C library has no memmem(). */
static bool contains(const uint8_t *data, size_t length, const char *text)
{
    const size_t size = strlen(text);

    for (size_t at = 0; at + size <= length; ++at) {
        if (memcmp(&data[at], text, size) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- Cases ---- */

static void case_refused_clients(void)
{
    uint8_t text[128];
    ssize_t length;

    CHECK(start_server(1));
    for (size_t i = 0; i < 6; ++i) {
        raw_clients[i] = raw_connect(SERVER_PORT, true);
        CHECK(raw_clients[i] >= 0);
    }
    k_msleep(50);
    /* The first has the slot. The last is still held, and has its message. */
    length = zsock_recv(raw_clients[5], text, sizeof(text), ZSOCK_MSG_DONTWAIT);
    CHECK(length > 0 && contains(text, (size_t)length, "too many connections"));
    CHECK(server_contexts() <= 3);
    CHECK(time_until_contexts(1, REFUSAL_HOLD_MS + SETTLE_MS) >= 0);
}

static void case_login_limit(void)
{
    CHECK(start_server(4));
    for (size_t i = 0; i < 4; ++i) {
        raw_clients[i] = raw_connect(SERVER_PORT, true);
    }
    CHECK(time_until_contexts(0, LOGIN_LIMIT_MS + SETTLE_MS) >= 0);
}

/* The disconnect message follows the last denial, before the client has acknowledged that. */
static void case_last_attempt(void)
{
    int id = -1;

    CHECK(start_server(4));
    CHECK(client->connect(&client->peer_a, &id));
    atomic_set(&passwords_to_deny, ATTEMPTS_MAX);
    for (int i = 0; i < ATTEMPTS_MAX; ++i) {
        CHECK(!client->password(id, "operator", 8, "wrong"));
    }
    CHECK(atomic_get(&passwords_to_deny) == 0);
    CHECK(!client->is_connected(id));
    CHECK(test_client_saw_disconnect(id));
    CHECK(time_until_contexts(0, SETTLE_MS) >= 0);
}

/* Clients connect one after another, for longer than the stack waits for a client that does not
 * close. The server closes each in time, and another server on the device answers as usual.
 */
static void case_many_clients(void)
{
    struct net_sockaddr_in address = {.sin_family = NET_AF_INET, .sin_port = net_htons(OTHER_PORT)};
    int other = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);
    int most = 0;
    int answered = 0;

    CHECK(other >= 0 && zsock_bind(other, (struct net_sockaddr *)&address, sizeof(address)) == 0 &&
          zsock_listen(other, 1) == 0);
    CHECK(start_server(4));
    atomic_set(&drop_client_close, 1);
    for (int i = 0; i < 300; ++i) {
        int *place = &raw_clients[i % 8];
        int own;

        raw_close(place);
        *place = raw_connect(SERVER_PORT, false);
        k_msleep(100);
        most = MAX(most, server_contexts());
        own = raw_connect(OTHER_PORT, false);
        k_msleep(10);
        if (own >= 0) {
            struct zsock_pollfd entry = {.fd = other, .events = ZSOCK_POLLIN};

            if (zsock_poll(&entry, 1, 0) == 1) {
                int accepted = zsock_accept(other, NULL, NULL);

                answered += accepted >= 0;
                raw_close(&accepted);
            }
        }
        raw_close(&own);
    }
    (void)zsock_close(other);
    printf("    %d contexts at most, %d of 300 answers from the other server\n", most, answered);
    /* Four connections, two refused ones and one that the listener is looking at. */
    CHECK(most <= 7);
    CHECK(answered == 300);
}

/* The session is over, so the server closes. The client got everything, and does not close. */
static void case_session_end(void)
{
    int id = -1;
    int took;

    CHECK(start_server(4));
    CHECK(open_sftp(&id));
    atomic_set(&drop_client_close, 1);
    atomic_set(&session_over, 1);
    took = time_until_contexts(0, 100 + CLOSE_LIMIT_MS + SETTLE_MS);
    CHECK(took >= 0);
    CHECK(test_client_saw_disconnect(id));
}

/* The same with a client that has gone, so nothing acknowledges what the server sends. */
static void case_session_end_without_client(void)
{
    int id = -1;

    CHECK(start_server(4));
    CHECK(open_sftp(&id));
    atomic_set(&drop_client_all, 1);
    atomic_set(&session_over, 1);
    CHECK(time_until_contexts(0, 100 + CLOSE_LIMIT_MS + SETTLE_MS) >= 0);
}

/* The last message is lost once. The close leaves the stack the time to send it again. */
static void case_last_message_is_sent_again(void)
{
    int id = -1;

    CHECK(start_server(4));
    CHECK(open_sftp(&id));
    atomic_set(&lose_output_at_the_end, 1);
    atomic_set(&session_over, 1);
    k_msleep(300);
    CHECK(atomic_get(&drop_server_output) != 0);
    atomic_clear(&drop_server_output);
    k_msleep(CLOSE_LIMIT_MS + SETTLE_MS);
    CHECK(test_client_saw_disconnect(id));
    CHECK(server_contexts() == 0);
}

static void case_command_output(void)
{
    char output[1000];
    int status = -1;
    int id = -1;

    CHECK(start_server(4));
    CHECK(log_in(&id));
    atomic_set(&drop_client_close, 1);
    (void)client->channel_request(id, "exec", "output 1000", 11);
    CHECK(time_until_contexts(0, CLOSE_LIMIT_MS + SETTLE_MS) >= 0);
    CHECK(client->received(id, output, sizeof(output)) == sizeof(output));
    for (size_t i = 0; i < sizeof(output); ++i) {
        if (output[i] != (char)('a' + i % 512u % 26u)) {
            CHECK(!"the output is damaged");
            break;
        }
    }
    CHECK(client->received_eof(id));
    CHECK(client->exit_status(id, &status) && status == 0);
}

/* A close that waits for its client holds up nobody while another slot is free. */
static void case_next_client(uint8_t max_connections, int limit_ms)
{
    int first = -1;
    int next = -1;
    int64_t from;

    CHECK(start_server(max_connections));
    CHECK(open_sftp(&first));
    atomic_set(&drop_client_close, 1);
    atomic_set(&session_over, 1);
    k_msleep(150);
    atomic_clear(&session_over);
    from = k_uptime_get();
    CHECK(log_in(&next));
    printf("    the next client was in after %d ms\n", (int)(k_uptime_get() - from));
    CHECK(k_uptime_get() - from <= limit_ms);
}

static void case_next_client_with_a_free_slot(void)
{
    case_next_client(2, SETTLE_MS);
}

static void case_next_client_for_the_same_slot(void)
{
    case_next_client(1, CLOSE_LIMIT_MS + SETTLE_MS);
}

/* A refused client is closed in time also while the next one waits for a slot. */
static void case_refused_client_while_another_waits(void)
{
    int id = -1;

    CHECK(start_server(1));
    CHECK(open_sftp(&id));
    raw_clients[0] = raw_connect(SERVER_PORT, true);
    k_msleep(REFUSAL_HOLD_MS - 200);
    atomic_set(&drop_client_close, 1);
    atomic_set(&session_over, 1);
    k_msleep(150);
    /* The session's connection is closing, for CLOSE_LIMIT_MS, and this client waits for it. */
    raw_clients[1] = raw_connect(SERVER_PORT, true);
    CHECK(server_contexts() == 3);
    CHECK(time_until_contexts(2, 50 + SETTLE_MS) >= 0);
}

/* A session, a silent client, and clients that nobody has accepted yet: this thread runs before the
 * listener, so the clients connect while the listener waits for its turn. */
static void case_stop(void)
{
    int id = -1;
    int64_t from;

    CHECK(start_server(4));
    CHECK(open_sftp(&id));
    raw_clients[0] = raw_connect(SERVER_PORT, true);
    k_msleep(100);
    atomic_set(&drop_client_close, 1);
    for (size_t i = 1; i <= 4; ++i) {
        raw_clients[i] = raw_connect(SERVER_PORT, false);
    }
    k_yield(); /* To the stack's work queue, which sends the SYNs, and not to the listener. */
    CHECK(server_contexts() == 6);
    from = k_uptime_get();
    CHECK(crux_ssh_wolf_provider()->stop() == CRUX_OK);
    CHECK(k_uptime_get() - from <= SETTLE_MS);
    CHECK(time_until_contexts(0, SETTLE_MS) >= 0);
}

#define CASE(name) {#name, case_##name}

int test_closes_run(const char *only)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        CASE(refused_clients),
        CASE(login_limit),
        CASE(last_attempt),
        CASE(many_clients),
        CASE(session_end),
        CASE(session_end_without_client),
        CASE(last_message_is_sent_again),
        CASE(command_output),
        CASE(next_client_with_a_free_slot),
        CASE(next_client_for_the_same_slot),
        CASE(refused_client_while_another_waits),
        CASE(stop),
    };
    unsigned failed = 0;
    unsigned ran = 0;

    client = test_client();
    if (client == NULL) {
        printf("client: could not generate keys\n");
        return 2;
    }
    for (size_t i = 0; i < ARRAY_SIZE(raw_clients); ++i) {
        raw_clients[i] = -1;
    }
    npf_append_send_rule(&drop_rule);
    npf_append_send_rule(&npf_default_ok);
    for (size_t i = 0; i < ARRAY_SIZE(cases); ++i) {
        if (only != NULL && strcmp(only, cases[i].name) != 0) {
            continue;
        }
        failures = 0;
        cases[i].run();
        printf("%-48s %s\n", cases[i].name, failures == 0u ? "ok" : "FAILED");
        failed += failures != 0u;
        ++ran;
        reset_all();
    }
    printf("%u cases, %u failed\n", ran, failed);
    return ran > 0u && failed == 0u ? 0 : 1;
}
