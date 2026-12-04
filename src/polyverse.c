#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "pico/unique_id.h"
#include "lwip/altcp.h"
#include "lwip/altcp_tls.h"
#include "lwip/dns.h"
#include "lwip/netif.h"
#include "lwip/apps/mdns.h"
#include "mbedtls/ssl.h"
#include "mbedtls/sha256.h"
#include "pico/bootrom.h"
#include "hardware/regs/otp_data.h"

#include "polyverse.h"
#include "polyverse/pv_proto.h"
#include "polyverse/pv_ca.h"
#include "config.h"
#include "protocol.h"

// Set by the build (CMakeLists.txt, from the Makefile).
#ifndef POLYVERSE_URL
#define POLYVERSE_URL       ""
#endif
#ifndef POLYVERSE_ENV
#define POLYVERSE_ENV       0
#endif
#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION    "dev"
#endif

#define PV_PATH             "/functions/v1/pv-device"
#define PV_PORT             443
#define PV_BODY_MAX         (32 * 1024)     // a request: a backup is the graph's messages as hex, and its nodes
#define PV_RESP_MAX         (32 * 1024)     // an answer: a config is the same
#define PV_TIMEOUT_MS       30000           // a whole request, TLS handshake included
#define PV_POLL_S           30              // until pv-device says otherwise
#define PV_RETRY_MIN_S      15              // after a failure, doubling up to PV_RETRY_MAX_S
#define PV_RETRY_MAX_S      300
#define PV_CLAIMED_RETRY_S  300             // register refused: claimed, and this device lost its token
#define PV_WRITE_CHUNK      1024            // altcp_tls writes one TLS record per call: not over MBEDTLS_SSL_OUT_CONTENT_LEN

void (*polyverse_on_config)(const uint8_t *packet, size_t len);

// What the device token is derived from, with the chip's private random ID. Changing
// it changes every device's token: a claimed device would then be refused (409).
#define PV_TOKEN_SALT       "neoGraph polyverse device token 1"

// OFF: not built in, or no host. OFFLINE: not on a network. DISABLED: turned off in its
// settings (DEV_OPT_NO_POLYVERSE).
static enum { OFF, OFFLINE, DISABLED, IDLE, BUSY } state = OFF;
typedef enum { REGISTER, SYNC } pv_action;
static pv_action next_action = REGISTER;
static absolute_time_t next_at;
static int failures;
static char status[PV_ERROR_MAX + 16] = "off";

static char host[64];
static char board_id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
static char mdns_name[16];                  // neograph-xxxx
static char hostname[24];                   // neograph-xxxx.local
static char token[PV_TOKEN_MAX];
static char device_name[32];                // its settings' name (FIELD_DEVICE_NAME), sent with each request
static bool enabled = true;                 // not DEV_OPT_NO_POLYVERSE
static uint16_t period;                     // seconds between syncs (FIELD_DEVICE_SYNC_PERIOD); 0: polyverse's
static uint16_t server_poll;                // pv-device's poll_seconds, from its last reply; 0: none yet

static bool claimed;
static char code[PV_CODE_MAX];              // the claim code, while unclaimed
static long long applied_id;                // a config applied, to confirm with the next sync
static bool applied_sent;
static long long refused_id;                // a config this firmware can't apply: not tried again
static uint32_t backed_up_hash;             // the graph last backed up (0: none since boot)
static uint32_t sending_hash;               // the graph the request in flight backs up

// The request in flight: one at a time.
static struct altcp_tls_config *tls;
static struct altcp_pcb *pcb;
static pv_action in_flight;
static uint32_t generation;                 // tells a late DNS answer for an old request from the current one's
static char head[320];
static size_t head_len;
static char body[PV_BODY_MAX];
static size_t body_len;
static size_t sent;                         // bytes queued: the head, then the body
static char resp[PV_RESP_MAX + 1];
static size_t resp_len;
static bool resp_overflow;
static bool connected;                      // the TLS handshake is done
static bool finished;
static const char *failure;                 // why it failed; NULL when it got an answer
static absolute_time_t deadline;

const char *polyverse_status(void) {
    return status;
}

/* ── The device token ─────────────────────────────────────────────────────── */

// The device's secret for polyverse, from the chip itself: SHA-256 of a salt, the
// RP2350's private random ID (OTP rows RANDID0-7, set at the factory) and its board ID,
// as 64 hex digits. The same on every boot, whatever has been flashed or erased, so a
// claimed device that was wiped carries on as itself. Only code running on the chip, or
// a computer it is plugged into in BOOTSEL mode, can read the random ID.
static void derive_token(void) {
    uint16_t randid[8];
    otp_cmd_t cmd = { .flags = OTP_DATA_RANDID0_ROW | OTP_CMD_ECC_BITS };
    int rc = rom_func_otp_access((uint8_t *)randid, sizeof randid, cmd);
    if (rc != BOOTROM_OK) {
        // Without one, pv-device issues a token, kept until the next restart.
        printf("polyverse: couldn't read the chip's random ID (%d)\n", rc);
        token[0] = '\0';
        return;
    }
    static uint8_t input[sizeof PV_TOKEN_SALT + sizeof randid + sizeof board_id];
    size_t n = 0;
    memcpy(input + n, PV_TOKEN_SALT, sizeof PV_TOKEN_SALT - 1);
    n += sizeof PV_TOKEN_SALT - 1;
    memcpy(input + n, randid, sizeof randid);
    n += sizeof randid;
    memcpy(input + n, board_id, strlen(board_id));
    n += strlen(board_id);
    uint8_t hash[32];
    mbedtls_sha256(input, n, hash, 0);
    for (int i = 0; i < 32; i++) sprintf(token + 2 * i, "%02x", hash[i]);
    memset(input, 0, sizeof input);
    memset(randid, 0, sizeof randid);
}

/* ── One HTTPS request ────────────────────────────────────────────────────── */

static err_t end_request(const char *why) {
    if (!finished) {
        finished = true;
        failure = why;
    }
    err_t err = ERR_OK;
    if (pcb) {
        altcp_arg(pcb, NULL);
        altcp_recv(pcb, NULL);
        altcp_sent(pcb, NULL);
        altcp_err(pcb, NULL);
        altcp_poll(pcb, NULL, 0);
        if (altcp_close(pcb) != ERR_OK) {
            altcp_abort(pcb);
            err = ERR_ABRT;
        }
        pcb = NULL;
    }
    return err;
}

// Queue as much of the request as lwIP takes now; the rest goes as it is acknowledged.
static err_t write_more(void) {
    size_t total = head_len + body_len;
    while (pcb && sent < total) {
        const char *from = sent < head_len ? head + sent : body + (sent - head_len);
        size_t left = sent < head_len ? head_len - sent : total - sent;
        size_t room = altcp_sndbuf(pcb);
        size_t n = left < PV_WRITE_CHUNK ? left : PV_WRITE_CHUNK;
        if (n > room) n = room;
        if (n == 0) break;
        err_t err = altcp_write(pcb, from, (u16_t)n, TCP_WRITE_FLAG_COPY);
        if (err == ERR_MEM) break;
        if (err != ERR_OK) return end_request("couldn't send the request");
        sent += n;
    }
    if (pcb) altcp_output(pcb);
    return ERR_OK;
}

static err_t on_connected(void *arg, struct altcp_pcb *p, err_t err) {
    (void)arg; (void)p;
    if (err != ERR_OK) return end_request("couldn't connect");
    connected = true;
    return write_more();
}

static err_t on_sent(void *arg, struct altcp_pcb *p, u16_t len) {
    (void)arg; (void)p; (void)len;
    return write_more();
}

static err_t on_recv(void *arg, struct altcp_pcb *p, struct pbuf *buf, err_t err) {
    (void)arg; (void)err;
    if (!buf) return end_request(resp_len ? NULL : "the server closed the connection without an answer");
    size_t room = PV_RESP_MAX - resp_len;
    size_t n = buf->tot_len < room ? buf->tot_len : room;
    if (n < buf->tot_len) resp_overflow = true;
    pbuf_copy_partial(buf, resp + resp_len, (u16_t)n, 0);
    resp_len += n;
    altcp_recved(p, buf->tot_len);
    pbuf_free(buf);
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)arg;
    pcb = NULL;                 // lwIP has freed it
    if (!finished) {
        finished = true;
        // Before the handshake is done, mostly a certificate that isn't trusted.
        failure = connected ? "the connection failed" : "couldn't connect securely";
        printf("polyverse: connection error %d\n", err);
    }
}

static err_t on_poll(void *arg, struct altcp_pcb *p) {
    (void)arg; (void)p;
    if (time_reached(deadline)) return end_request("no answer in time");
    return write_more();
}

static void connect_to(const ip_addr_t *ip) {
    if (altcp_connect(pcb, ip, PV_PORT, on_connected) != ERR_OK) end_request("couldn't connect");
}

static void on_dns(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name;
    if ((uint32_t)(uintptr_t)arg != generation || finished || !pcb) return;
    if (!ip) end_request("couldn't look its address up");
    else connect_to(ip);
}

static const char *lan_ip(void) {
    static char text[16];
    const ip4_addr_t *ip = netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]);
    snprintf(text, sizeof text, "%s", ip4_addr_isany(ip) ? "" : ip4addr_ntoa(ip));
    return text;
}

static uint32_t fnv1a(const uint8_t *data, size_t len) {
    uint32_t h = 0x811C9DC5;
    for (size_t i = 0; i < len; i++) h = (h ^ data[i]) * 0x01000193;
    return h ? h : 1;
}

// Seconds between syncs: the device's own period, else polyverse's, else ours.
static uint16_t sync_interval(void) {
    return period ? period : server_poll ? server_poll : PV_POLL_S;
}

// The request's body: who the device is and, for a sync, its graph if it changed
// since its last backup, and the config it last applied.
static void build_body(pv_action action) {
    pv_out o;
    pv_out_init(&o, body, sizeof body);
    pv_identity id = { POLYVERSE_ENV, board_id, token, FIRMWARE_VERSION, lan_ip(), hostname, device_name };
    pv_request_begin(&o, action == REGISTER ? "register" : "sync", &id);

    sending_hash = 0;
    applied_sent = false;
    if (action == SYNC) {
        if (claimed && stored_config_fresh()) {
            // Its flash had no config (erased and flashed again): it has no graph to
            // send, and asks for the config polyverse says it runs.
            pv_puts(&o, ",\"fresh\":true");
        } else if (claimed) {
            static uint8_t config[FLASH_SIZE];
            uint16_t len = retrieve_store(config);
            uint32_t h = len ? fnv1a(config + PKT_HEADER_LEN, len) : 0;
            if (len && h != backed_up_hash) {
                size_t mark = o.len;
                pv_puts(&o, ",\"backup\":");
                static char name[CONFIG_NAME_MAX + 1];
                stored_config_name(name);
                if (pv_graph_json(&o, config + PKT_HEADER_LEN, len, name) && !o.overflow) {
                    sending_hash = h;
                } else {
                    printf("polyverse: the graph doesn't fit a request; not backed up\n");
                    o.overflow = false;
                    o.len = mark;
                    body[mark] = '\0';
                }
            }
        }
        if (applied_id) {
            pv_printf(&o, ",\"applied_config_id\":%lld", applied_id);
            applied_sent = true;
        }
        // How long until the next sync, as things stand: polyverse shows it as a
        // countdown under the device's Online pill.
        pv_printf(&o, ",\"sync_seconds\":%u", (unsigned)sync_interval());
    }
    pv_puts(&o, "}");
    body_len = o.len;
}

static void begin(pv_action action) {
    build_body(action);
    head_len = (size_t)snprintf(head, sizeof head,
        "POST " PV_PATH " HTTP/1.1\r\n"
        "Host: %s\r\n"
        "User-Agent: neoGraph/" FIRMWARE_VERSION "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %u\r\n"
        "Connection: close\r\n\r\n",
        host, (unsigned)body_len);

    in_flight = action;
    generation++;
    finished = false;
    failure = NULL;
    connected = false;
    sent = 0;
    resp_len = 0;
    resp_overflow = false;
    deadline = make_timeout_time_ms(PV_TIMEOUT_MS);
    state = BUSY;

    pcb = altcp_tls_new(tls, IPADDR_TYPE_V4);
    if (!pcb) {
        end_request("out of memory");
        return;
    }
    mbedtls_ssl_set_hostname(altcp_tls_context(pcb), host);    // SNI, and the name its certificate must have
    altcp_arg(pcb, NULL);
    altcp_recv(pcb, on_recv);
    altcp_sent(pcb, on_sent);
    altcp_err(pcb, on_err);
    altcp_poll(pcb, on_poll, 2);        // every second

    ip_addr_t ip;
    err_t err = dns_gethostbyname(host, &ip, on_dns, (void *)(uintptr_t)generation);
    if (err == ERR_OK) connect_to(&ip);
    else if (err != ERR_INPROGRESS) end_request("couldn't look its address up");
}

/* ── Answers ──────────────────────────────────────────────────────────────── */

static void schedule(pv_action action, int seconds) {
    next_action = action;
    next_at = make_timeout_time_ms((uint32_t)seconds * 1000);
}

static void set_status(const char *what, const char *text) {
    snprintf(status, sizeof status, text && text[0] ? "%s %s" : "%s", what, text);
}

static void failed(const char *why) {
    failures++;
    int wait = PV_RETRY_MIN_S << (failures < 6 ? failures - 1 : 5);
    if (wait > PV_RETRY_MAX_S) wait = PV_RETRY_MAX_S;
    printf("polyverse: %s; trying again in %d s\n", why, wait);
    set_status("error", why);
    schedule(in_flight, wait);
}

static void show_code(const char *c) {
    if (!c[0] || strcmp(c, code) == 0) return;
    snprintf(code, sizeof code, "%s", c);
    printf("\n  +------------------------------+\n");
    printf("  |  polyverse claim code: %-6s|\n", code);
    printf("  +------------------------------+\n");
    printf("  Enter it in polyverse, Add a device, within the hour.\n\n");
}

// A config polyverse queued: store it and run it, as if a browser had saved it.
// Returns false, with *why, if it can't be.
static bool apply(const pv_reply *r, const char **why) {
    static uint8_t graph[PKT_CONFIG_MAX];
    static uint8_t stored[FLASH_SIZE];
    static uint8_t packet[PKT_CONFIG_MAX];
    int n = pv_graph_messages(r->config, r->config_end, graph, sizeof graph, why);
    if (n < 0) return false;
    // Its name in polyverse becomes the config's; a graph file without one keeps the
    // device's.
    static char name[CONFIG_NAME_MAX + 1];
    bool named = pv_json_string(pv_json_get(r->config, r->config_end, "name"), r->config_end, name, sizeof name);
    uint16_t stored_len = retrieve_store(stored);
    size_t len = pv_config_with_graph(stored + PKT_HEADER_LEN, stored_len, graph, (size_t)n,
                                      named ? name : NULL, stored_device_id(), packet, sizeof packet);
    if (!len) {
        *why = "it is more than the device holds";
        return false;
    }
    apply_config(packet, len);
    if (polyverse_on_config) polyverse_on_config(packet, len);
    return true;
}

// The config was renamed in polyverse: the device's takes the name, its graph as it
// is. Saved and sent to the browsers like any config, so the next sync backs it up
// under the new name (and polyverse finds it there, unchanged).
static void rename_config(const char *name) {
    static char now[CONFIG_NAME_MAX + 1];
    stored_config_name(now);
    if (strcmp(now, name) == 0 || stored_device_id() < 0) return;
    static uint8_t stored[FLASH_SIZE];
    static uint8_t packet[PKT_CONFIG_MAX];
    uint16_t stored_len = retrieve_store(stored);
    if (!stored_len) return;
    size_t len = pv_config_with_graph(stored + PKT_HEADER_LEN, stored_len, NULL, 0,
                                      name, stored_device_id(), packet, sizeof packet);
    if (!len) {
        printf("polyverse: config name \"%s\" doesn't fit; kept \"%s\"\n", name, now);
        return;
    }
    printf("polyverse: config renamed \"%s\"\n", name);
    apply_config(packet, len);
    if (polyverse_on_config) polyverse_on_config(packet, len);
}

static void handle_answer(void) {
    state = IDLE;
    if (failure) {
        failed(failure);
        return;
    }
    if (resp_overflow) {
        failed("its answer is too large to read");
        return;
    }
    resp[resp_len] = '\0';
    char *b;
    size_t blen;
    int code_http = pv_http_parse(resp, resp_len, &b, &blen);
    if (code_http < 0) {
        failed("its answer couldn't be read");
        return;
    }
    static pv_reply r;
    bool json = pv_parse_reply(b, blen, &r);
    const char *name = in_flight == REGISTER ? "register" : "sync";

    if (code_http != 200 || !json) {
        printf("polyverse: %s answered %d %s\n", name, code_http, r.error);
        if (in_flight == SYNC && code_http == 401) {
            // The token isn't this device's (any more): register again.
            schedule(REGISTER, 1);
        } else if (in_flight == REGISTER && code_http == 409) {
            // Claimed, and this device lost its token (flash wiped): its owner removes
            // it in polyverse first.
            failures = 0;
            set_status("error", "claimed in polyverse, but this device lost its token: remove it there to add it again");
            schedule(REGISTER, PV_CLAIMED_RETRY_S);
        } else if (code_http == 429) {
            schedule(in_flight, 60);
        } else {
            failed(r.error[0] ? r.error : "it refused the request");
        }
        return;
    }

    failures = 0;
    // A pv-device that issues tokens instead of taking the device's: use its, until restart.
    if (r.token[0]) snprintf(token, sizeof token, "%s", r.token);
    bool was_claimed = claimed;
    claimed = r.claimed;
    if (in_flight == SYNC) {
        if (sending_hash) backed_up_hash = sending_hash;
        if (r.backed_up) printf("polyverse: graph backed up\n");
        if (applied_sent) applied_id = 0;
    }

    if (claimed) {
        code[0] = '\0';
        set_status("claimed", r.name);
        if (!was_claimed) printf("polyverse: claimed as \"%s\"\n", r.name);
    } else {
        if (was_claimed) printf("polyverse: removed from its owner's devices\n");
        show_code(r.claim_code);
        set_status("unclaimed", code);
    }

    if (r.poll_seconds > 0 && r.poll_seconds <= 65535) server_poll = (uint16_t)r.poll_seconds;
    int poll = sync_interval();
    if (r.config_id && r.config_id != refused_id) {
        const char *why = NULL;
        if (apply(&r, &why)) {
            printf("polyverse: applied config #%lld; confirming\n", r.config_id);
            applied_id = r.config_id;
            poll = 1;                   // confirm it, and back the new graph up
        } else {
            printf("polyverse: config #%lld not applied: %s\n", r.config_id, why);
            refused_id = r.config_id;
        }
    }
    else if (claimed && r.has_config_name && in_flight == SYNC) rename_config(r.config_name);
    if (claimed && !was_claimed) poll = 1;      // back its graph up at once
    schedule(SYNC, poll);
}

/* ── Start and run ────────────────────────────────────────────────────────── */

#if LWIP_MDNS_RESPONDER
static void mdns_txt(struct mdns_service *service, void *userdata) {
    (void)userdata;
    mdns_resp_add_service_txtitem(service, "path=/", 6);
}
#endif

void polyverse_start(void) {
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    for (int i = 0; i < PICO_UNIQUE_BOARD_ID_SIZE_BYTES; i++) sprintf(board_id + 2 * i, "%02X", id.id[i]);
    // neograph- and the board ID's last four hex digits, in lower case.
    snprintf(mdns_name, sizeof mdns_name, "neograph-%s", board_id + strlen(board_id) - 4);
    for (char *c = mdns_name; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 'a' - 'A';
    snprintf(hostname, sizeof hostname, "%s.local", mdns_name);

    bool joined = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_UP;
    struct netif *n = &cyw43_state.netif[joined ? CYW43_ITF_STA : CYW43_ITF_AP];

#if LWIP_MDNS_RESPONDER
    // On the LAN by name: http://neograph-xxxx.local, which polyverse links to.
    netif_set_hostname(n, mdns_name);
    mdns_resp_init();
    if (mdns_resp_add_netif(n, mdns_name) == ERR_OK) {
        mdns_resp_add_service(n, "neoGraph", "_http", DNSSD_PROTO_TCP, 80, mdns_txt, NULL);
        printf("mDNS: http://%s\n", hostname);
    }
#endif

    if (!POLYVERSE_URL[0]) {
        printf("polyverse: not built in\n");
        set_status("off", NULL);
        return;
    }
    if (!joined) {
        printf("polyverse: not on a network (the device is its own access point)\n");
        state = OFFLINE;
        set_status("offline", NULL);
        return;
    }

    // The host from the URL: https://<host>[/...]
    const char *u = POLYVERSE_URL;
    if (strncmp(u, "https://", 8) == 0) u += 8;
    size_t len = strcspn(u, "/:");
    if (len == 0 || len >= sizeof host) {
        printf("polyverse: POLYVERSE_URL %s has no host\n", POLYVERSE_URL);
        set_status("error", "no polyverse address built in");
        return;
    }
    memcpy(host, u, len);
    host[len] = '\0';

    // No name server from DHCP (a static address can leave none): ask a public one.
    if (ip_addr_isany(dns_getserver(0))) {
        ip_addr_t fallback;
        IP_ADDR4(&fallback, 1, 1, 1, 1);
        dns_setserver(0, &fallback);
    }

    tls = altcp_tls_create_config_client((const u8_t *)PV_CA_PEM, sizeof PV_CA_PEM);
    if (!tls) {
        printf("polyverse: couldn't set up TLS\n");
        set_status("error", "couldn't set up TLS");
        return;
    }

    derive_token();
    printf("polyverse: board %s, %s, %s\n", board_id, host, POLYVERSE_ENV ? "production" : "staging");
    state = DISABLED;
    enabled = false;
    schedule(REGISTER, 0);
    polyverse_settings();
}

void polyverse_settings(void) {
    stored_device_name(device_name);
    bool on = !(stored_device_options() & DEV_OPT_NO_POLYVERSE);
    uint16_t p = stored_sync_period();
    if (p && p < DEV_SYNC_MIN_S) p = DEV_SYNC_MIN_S;
    bool new_period = p != period;
    period = p;
    if (state == OFF || state == OFFLINE) {
        enabled = on;
        return;
    }
    if (!on) {
        if (enabled) printf("polyverse: turned off\n");
        enabled = false;            // a request in flight finishes; polyverse_task then stops
        if (state == IDLE) state = DISABLED;
        if (state == DISABLED) set_status("disabled", NULL);
        return;
    }
    if (!enabled) {
        printf("polyverse: turned on\n");
        enabled = true;
        set_status("connecting", NULL);
        if (state == DISABLED) state = IDLE;
        schedule(next_action, 0);
    } else if (new_period && state == IDLE && next_action == SYNC) {
        schedule(SYNC, sync_interval());
    }
    if (period) printf("polyverse: syncing every %u s\n", period);
}

void polyverse_task(void) {
    if (state == BUSY) {
        if (!finished && time_reached(deadline)) end_request("no answer in time");
        if (finished) handle_answer();
        return;
    }
    if (state == IDLE && !enabled) {
        state = DISABLED;
        set_status("disabled", NULL);
        return;
    }
    if (state == IDLE && time_reached(next_at)) begin(next_action);
}
