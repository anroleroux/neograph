#include <ctype.h>
#include <strings.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "pv_proto.h"
#include "protocol.h"
#include "config/config_iterator.h"

/* ── Writing text ─────────────────────────────────────────────────────────── */

void pv_out_init(pv_out *o, char *buf, size_t size) {
    o->buf = buf;
    o->size = size;
    o->len = 0;
    o->overflow = size == 0;
    if (size) buf[0] = '\0';
}

void pv_putn(pv_out *o, const char *s, size_t n) {
    if (o->overflow) return;
    if (o->len + n + 1 > o->size) {
        o->overflow = true;
        return;
    }
    memcpy(o->buf + o->len, s, n);
    o->len += n;
    o->buf[o->len] = '\0';
}

void pv_puts(pv_out *o, const char *s) {
    pv_putn(o, s, strlen(s));
}

void pv_printf(pv_out *o, const char *fmt, ...) {
    if (o->overflow) return;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(o->buf + o->len, o->size - o->len, fmt, args);
    va_end(args);
    if (n < 0 || o->len + (size_t)n + 1 > o->size) {
        o->overflow = true;
        o->buf[o->len] = '\0';
        return;
    }
    o->len += (size_t)n;
}

void pv_put_json_string(pv_out *o, const char *s, size_t n) {
    pv_putn(o, "\"", 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            char esc[2] = { '\\', (char)c };
            pv_putn(o, esc, 2);
        } else if (c < 0x20) {
            pv_printf(o, "\\u%04x", c);
        } else {
            pv_putn(o, (const char *)&s[i], 1);
        }
    }
    pv_putn(o, "\"", 1);
}

/* ── Requests ─────────────────────────────────────────────────────────────── */

static void put_member(pv_out *o, const char *key, const char *value) {
    pv_printf(o, ",\"%s\":", key);
    pv_put_json_string(o, value, strlen(value));
}

void pv_request_begin(pv_out *o, const char *action, const pv_identity *id) {
    pv_puts(o, "{\"action\":");
    pv_put_json_string(o, action, strlen(action));
    pv_printf(o, ",\"env\":%d", id->env);
    put_member(o, "board_id", id->board_id);
    if (id->token && id->token[0]) put_member(o, "token", id->token);
    if (id->firmware && id->firmware[0]) put_member(o, "firmware", id->firmware);
    if (id->lan_ip && id->lan_ip[0]) put_member(o, "lan_ip", id->lan_ip);
    if (id->hostname && id->hostname[0]) put_member(o, "hostname", id->hostname);
    if (id->device_name && id->device_name[0]) put_member(o, "device_name", id->device_name);
}

/* ── Graph files ──────────────────────────────────────────────────────────── */

const char *pv_node_type(uint8_t type) {
    switch (type) {
    case MSG_UI_INDICATOR:  return "light";
    case MSG_UI_GRAPH:      return "plot";
    case MSG_UI_BUTTON:     return "button";
    case MSG_UI_SLIDER:     return "slider";
    case MSG_UI_SLIDER_2D:  return "slider2d";
    case MSG_HW_LED:        return "led";
    case MSG_HW_GPO:        return "gpo";
    case MSG_HW_PWM:        return "pwm";
    case MSG_HW_KEYBOARD:   return "keyboard";
    case MSG_HW_STEPPER:    return "stepper";
    case MSG_HW_SERVO:      return "servo";
    case MSG_HW_NEOPIXEL:   return "neopixel";
    case MSG_HW_MOUSE:      return "mouse";
    case MSG_HW_CORE:       return "core";
    case MSG_HW_GPI:        return "gpi";
    case MSG_HW_ADC:        return "adc";
    case MSG_HW_DS18B20:    return "ds18b20";
    case MSG_HW_ENCODER:    return "encoder";
    case MSG_HW_CLOCK:      return "clock";
    case MSG_HW_ULTRASONIC: return "ultrasonic";
    case MSG_HW_LIGHT:      return "lightsensor";
    case MSG_LOGIC_COMPARE: return "compare";
    case MSG_LOGIC_AND:     return "and";
    case MSG_LOGIC_OR:      return "or";
    case MSG_LOGIC_NOT:     return "not";
    case MSG_LOGIC_DELAY:   return "delay";
    case MSG_LOGIC_SCALE:   return "scale";
    case MSG_LOGIC_MIN:     return "min";
    case MSG_LOGIC_MAX:     return "max";
    case MSG_LOGIC_PULSE:   return "pulse";
    case MSG_LOGIC_BLINK:   return "blink";
    case MSG_LOGIC_TOGGLE:  return "toggle";
    case MSG_LOGIC_LATCH:   return "latch";
    case MSG_LOGIC_COUNTER: return "counter";
    case MSG_LOGIC_SINE:    return "sine";
    case MSG_SUB:           return "block";
    case MSG_SUB_INPUT:     return "input";
    case MSG_SUB_OUTPUT:    return "output";
    default:                return NULL;
    }
}

static bool is_networking(uint8_t type) {
    return type >= MSG_DEVICE && type <= MSG_NETWORK_FIELD;
}

// A node of the main graph, as the UI restores one: a node type, an ID, not a part.
static bool is_main_node(uint8_t type, uint8_t flags, uint16_t id) {
    return pv_node_type(type) && id != 0 && !(flags & MSG_FLAG_PART);
}

// The messages are whole: each header's length fits what is left.
static bool messages_whole(const uint8_t *msgs, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        if (pos + MSG_HEADER_LEN > len || pos + MSG_HEADER_LEN + msgs[pos + 4] > len) return false;
        pos += MSG_HEADER_LEN + msgs[pos + 4];
    }
    return true;
}

bool pv_graph_json(pv_out *o, const uint8_t *msgs, size_t len, const char *name) {
    if (!messages_whole(msgs, len)) return false;

    pv_printf(o, "{\"format\":\"%s\",\"version\":%d,", PV_GRAPH_FORMAT, PV_GRAPH_VERSION);
    if (name && name[0]) {
        pv_puts(o, "\"name\":");
        pv_put_json_string(o, name, strlen(name));
        pv_puts(o, ",");
    }
    pv_puts(o, "\"nodes\":[");
    bool first = true;
    config_element_iterator itr;
    config_element_iterator_init(&itr, msgs, len);
    while (itr.next(&itr)) {
        if (!is_main_node(itr.type, itr.flags, itr.id)) continue;
        // The last message for an ID wins, as in the UI: skip this one if one follows.
        bool later = false;
        config_element_iterator rest = itr;
        while (!later && rest.next(&rest))
            later = is_main_node(rest.type, rest.flags, rest.id) && rest.id == itr.id;
        if (later) continue;

        pv_printf(o, "%s{\"id\":%u,\"type\":\"%s\"", first ? "" : ",", itr.id, pv_node_type(itr.type));
        first = false;
        // Its label: the last A0 for its ID.
        const uint8_t *label = NULL;
        uint8_t label_len = 0;
        config_element_iterator s;
        config_element_iterator_init(&s, msgs, len);
        while (s.next(&s)) {
            if (s.type == MSG_STRING && s.id == itr.id && s.len > 0 && !(s.flags & MSG_FLAG_PART)) {
                label = s.pay;
                label_len = s.len;
            }
        }
        if (label) {
            pv_puts(o, ",\"label\":");
            pv_put_json_string(o, (const char *)label, label_len);
        }
        pv_puts(o, "}");
    }

    pv_puts(o, "],\"messages\":[");
    first = true;
    size_t pos = 0;
    while (pos < len) {
        size_t n = MSG_HEADER_LEN + msgs[pos + 4];
        if (!is_networking(msgs[pos])) {
            pv_puts(o, first ? "\"" : ",\"");
            first = false;
            for (size_t i = 0; i < n; i++) pv_printf(o, i ? " %02x" : "%02x", msgs[pos + i]);
            pv_puts(o, "\"");
        }
        pos += n;
    }
    pv_puts(o, "]}");
    return !o->overflow;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char *skip_ws(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

int pv_graph_messages(const char *file, const char *end, uint8_t *out, size_t size, const char **why) {
    static char format[24];
    if (!pv_json_string(pv_json_get(file, end, "format"), end, format, sizeof format)
        || strcmp(format, PV_GRAPH_FORMAT) != 0) {
        *why = "it is not a neoGraph graph file";
        return -1;
    }
    long long version;
    if (!pv_json_int(pv_json_get(file, end, "version"), end, &version) || version < 1) {
        *why = "it has no version";
        return -1;
    }
    if (version > PV_GRAPH_VERSION) {
        *why = "it is a newer version than this firmware reads";
        return -1;
    }
    const char *p = pv_json_get(file, end, "messages");
    if (!p || *p != '[') {
        *why = "it has no messages";
        return -1;
    }

    size_t used = 0;
    bool nodes = false;
    p = skip_ws(p + 1, end);
    if (p < end && *p == ']') p++;
    else for (;;) {
        // One message: a string of hex bytes, two digits each, separated by single spaces.
        p = skip_ws(p, end);
        if (p >= end || *p != '"') {
            *why = "a message is not hex bytes";
            return -1;
        }
        p = skip_ws(p + 1, end);        // the UI trims a message
        size_t start = used;
        for (;;) {
            if (p + 1 >= end || hex_digit(p[0]) < 0 || hex_digit(p[1]) < 0) {
                *why = "a message is not hex bytes";
                return -1;
            }
            if (used >= size) {
                *why = "it is more than the device holds";
                return -1;
            }
            out[used++] = (uint8_t)(hex_digit(p[0]) << 4 | hex_digit(p[1]));
            p += 2;
            if (p < end && *p == ' ' && p + 1 < end && hex_digit(p[1]) >= 0) {
                p++;
                continue;
            }
            p = skip_ws(p, end);
            if (p < end && *p == '"') break;
            *why = "a message is not hex bytes";
            return -1;
        }
        p++;
        size_t n = used - start;
        if (n < MSG_HEADER_LEN || n != MSG_HEADER_LEN + (size_t)out[start + 4]) {
            *why = "a message is not one whole message";
            return -1;
        }
        const uint8_t *m = out + start;
        if (is_networking(m[0])) used = start;      // the device keeps its own networking
        else if (is_main_node(m[0], m[1], (uint16_t)(m[2] << 8 | m[3]))) nodes = true;

        p = skip_ws(p, end);
        if (p < end && *p == ',') {
            p++;
            continue;
        }
        if (p < end && *p == ']') break;
        *why = "its messages are not a list";
        return -1;
    }
    if (!nodes) {
        *why = "it has no nodes";
        return -1;
    }
    return (int)used;
}

static bool is_config_name(const config_element_iterator *itr) {
    return itr->type == MSG_DEVICE_FIELD && itr->len > 0 && itr->pay[0] == FIELD_DEVICE_CONFIG_NAME;
}

size_t pv_config_with_graph(const uint8_t *stored, size_t stored_len,
                            const uint8_t *graph, size_t graph_len,
                            const char *name, int device_id,
                            uint8_t *out, size_t size) {
    if (size < PKT_HEADER_LEN) return 0;
    size_t len = PKT_HEADER_LEN;
    config_element_iterator itr;
    config_element_iterator_init(&itr, stored, stored_len);
    while (itr.next(&itr)) {
        if (!is_networking(itr.type) || (name && is_config_name(&itr))) continue;
        size_t n = MSG_HEADER_LEN + itr.len;
        if (len + n > size) return 0;
        memcpy(out + len, itr.pay - MSG_HEADER_LEN, n);
        len += n;
    }
    size_t name_len = name ? strlen(name) : 0;
    if (name_len > CONFIG_NAME_MAX) return 0;
    if (name_len && device_id >= 0) {
        size_t n = MSG_HEADER_LEN + 1 + name_len;
        if (len + n > size) return 0;
        uint8_t *m = out + len;
        m[0] = MSG_DEVICE_FIELD;
        m[1] = 0;
        m[2] = (uint8_t)(device_id >> 8);
        m[3] = (uint8_t)device_id;
        m[4] = (uint8_t)(1 + name_len);
        m[5] = FIELD_DEVICE_CONFIG_NAME;
        memcpy(m + 6, name, name_len);
        len += n;
    }
    if (graph) {
        if (len + graph_len > size) return 0;
        memcpy(out + len, graph, graph_len);
        len += graph_len;
    } else {
        config_element_iterator_init(&itr, stored, stored_len);
        while (itr.next(&itr)) {
            if (is_networking(itr.type)) continue;
            size_t n = MSG_HEADER_LEN + itr.len;
            if (len + n > size) return 0;
            memcpy(out + len, itr.pay - MSG_HEADER_LEN, n);
            len += n;
        }
    }
    size_t payload = len - PKT_HEADER_LEN;
    out[0] = PKT_CONFIG;
    out[1] = (uint8_t)(payload >> 8);
    out[2] = (uint8_t)payload;
    return len;
}

/* ── Reading JSON ─────────────────────────────────────────────────────────── */

static const char *skip_string(const char *p, const char *end) {
    if (p >= end || *p != '"') return NULL;
    for (p++; p < end; p++) {
        if (*p == '\\') p++;
        else if (*p == '"') return p + 1;
    }
    return NULL;
}

static const char *skip_value(const char *p, const char *end, int depth) {
    p = skip_ws(p, end);
    if (p >= end || depth > 32) return NULL;
    if (*p == '"') return skip_string(p, end);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        p = skip_ws(p + 1, end);
        if (p < end && *p == close) return p + 1;
        for (;;) {
            if (close == '}') {
                p = skip_string(skip_ws(p, end), end);
                if (!p) return NULL;
                p = skip_ws(p, end);
                if (p >= end || *p != ':') return NULL;
                p++;
            }
            p = skip_value(p, end, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p, end);
            if (p < end && *p == ',') {
                p++;
                continue;
            }
            if (p < end && *p == close) return p + 1;
            return NULL;
        }
    }
    static const char *const words[] = { "true", "false", "null" };
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(words[i]);
        if ((size_t)(end - p) >= n && memcmp(p, words[i], n) == 0) return p + n;
    }
    const char *start = p;
    while (p < end && (isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) p++;
    return p > start ? p : NULL;
}

const char *pv_json_skip(const char *p, const char *end) {
    return p ? skip_value(p, end, 0) : NULL;
}

const char *pv_json_get(const char *obj, const char *end, const char *key) {
    if (!obj) return NULL;
    const char *p = skip_ws(obj, end);
    if (p >= end || *p != '{') return NULL;
    p = skip_ws(p + 1, end);
    if (p < end && *p == '}') return NULL;
    size_t key_len = strlen(key);
    for (;;) {
        const char *k = skip_ws(p, end);
        const char *after = skip_string(k, end);
        if (!after) return NULL;
        bool match = (size_t)(after - k - 2) == key_len && memcmp(k + 1, key, key_len) == 0;
        p = skip_ws(after, end);
        if (p >= end || *p != ':') return NULL;
        const char *v = skip_ws(p + 1, end);
        if (match) return v < end ? v : NULL;
        p = skip_value(v, end, 1);
        if (!p) return NULL;
        p = skip_ws(p, end);
        if (p < end && *p == ',') {
            p++;
            continue;
        }
        return NULL;
    }
}

bool pv_json_string(const char *v, const char *end, char *out, size_t size) {
    if (!v || size == 0) return false;
    const char *p = skip_ws(v, end);
    if (p >= end || *p != '"') return false;
    size_t n = 0;
    for (p++; p < end; p++) {
        char c = *p;
        if (c == '"') {
            out[n] = '\0';
            return true;
        }
        if (c == '\\') {
            if (++p >= end) return false;
            switch (*p) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                if (end - p < 5) return false;
                int code = 0;
                for (int i = 1; i <= 4; i++) {
                    int d = hex_digit(p[i]);
                    if (d < 0) return false;
                    code = code << 4 | d;
                }
                p += 4;
                if (code >= 0x80) {
                    // As UTF-8: 2 bytes below U+0800, else 3 (a surrogate pair's halves
                    // each become 3 bytes, as CESU-8 would have them).
                    char u[3];
                    size_t k = 0;
                    if (code < 0x800) {
                        u[k++] = (char)(0xC0 | code >> 6);
                    } else {
                        u[k++] = (char)(0xE0 | code >> 12);
                        u[k++] = (char)(0x80 | (code >> 6 & 0x3F));
                    }
                    u[k++] = (char)(0x80 | (code & 0x3F));
                    if (n + k >= size) return false;
                    memcpy(out + n, u, k);
                    n += k;
                    continue;
                }
                c = (char)code;
                break;
            }
            default: c = *p; break;         // \" \\ \/
            }
        }
        if (n + 1 >= size) return false;
        out[n++] = c;
    }
    return false;
}

bool pv_json_int(const char *v, const char *end, long long *out) {
    if (!v) return false;
    const char *p = skip_ws(v, end);
    bool negative = p < end && *p == '-';
    if (negative) p++;
    if (p >= end || !isdigit((unsigned char)*p)) return false;
    long long n = 0;
    while (p < end && isdigit((unsigned char)*p)) n = n * 10 + (*p++ - '0');
    *out = negative ? -n : n;
    return true;
}

bool pv_json_bool(const char *v, const char *end, bool *out) {
    if (!v) return false;
    const char *p = skip_ws(v, end);
    if (end - p >= 4 && memcmp(p, "true", 4) == 0) *out = true;
    else if (end - p >= 5 && memcmp(p, "false", 5) == 0) *out = false;
    else return false;
    return true;
}

/* ── Responses ────────────────────────────────────────────────────────────── */

// The value of a header in the head (status line and headers, CRLF separated),
// matched without regard to case; NULL if absent. *n is its length.
static const char *header(const char *head, const char *head_end, const char *name, size_t *n) {
    size_t name_len = strlen(name);
    const char *line = head;
    while (line < head_end) {
        const char *eol = line;
        while (eol + 1 < head_end && !(eol[0] == '\r' && eol[1] == '\n')) eol++;
        if (eol + 1 >= head_end) eol = head_end;
        if ((size_t)(eol - line) > name_len && line[name_len] == ':') {
            size_t i = 0;
            while (i < name_len && tolower((unsigned char)line[i]) == tolower((unsigned char)name[i])) i++;
            if (i == name_len) {
                const char *v = skip_ws(line + name_len + 1, eol);
                *n = (size_t)(eol - v);
                while (*n && (v[*n - 1] == ' ' || v[*n - 1] == '\t')) (*n)--;
                return v;
            }
        }
        line = eol + 2;
    }
    return NULL;
}

int pv_http_parse(char *buf, size_t len, char **body, size_t *body_len) {
    char *end = buf + len;
    char *head_end = NULL;
    for (char *p = buf; p + 3 < end; p++) {
        if (p[0] == '\r' && p[1] == '\n' && p[2] == '\r' && p[3] == '\n') {
            head_end = p;
            break;
        }
    }
    if (!head_end || len < 12 || memcmp(buf, "HTTP/1.", 7) != 0 || buf[8] != ' ') return -1;
    int status = 0;
    for (int i = 9; i < 12; i++) {
        if (!isdigit((unsigned char)buf[i])) return -1;
        status = status * 10 + (buf[i] - '0');
    }

    char *start = head_end + 4;
    size_t n;
    const char *te = header(buf, head_end, "Transfer-Encoding", &n);
    if (te && n >= 7 && strncasecmp(te + n - 7, "chunked", 7) == 0) {
        // Join the chunks in place: each is its size in hex (and maybe extensions),
        // CRLF, the data, CRLF; a size of 0 ends them.
        char *in = start, *out = start;
        for (;;) {
            size_t chunk = 0;
            int digits = 0;
            while (in < end && hex_digit(*in) >= 0) {
                chunk = chunk * 16 + (size_t)hex_digit(*in++);
                if (++digits > 8) return -1;
            }
            if (!digits) return -1;
            while (in + 1 < end && !(in[0] == '\r' && in[1] == '\n')) in++;
            if (in + 1 >= end) return -1;
            in += 2;
            if (chunk == 0) break;
            if ((size_t)(end - in) < chunk + 2) return -1;
            memmove(out, in, chunk);
            out += chunk;
            in += chunk + 2;
        }
        *body = start;
        *body_len = (size_t)(out - start);
        return status;
    }

    size_t available = (size_t)(end - start);
    const char *cl = header(buf, head_end, "Content-Length", &n);
    if (cl) {
        size_t length = 0;
        for (size_t i = 0; i < n; i++) {
            if (!isdigit((unsigned char)cl[i])) return -1;
            length = length * 10 + (size_t)(cl[i] - '0');
        }
        if (length > available) return -1;
        available = length;
    }
    *body = start;
    *body_len = available;
    return status;
}

bool pv_parse_reply(const char *body, size_t len, pv_reply *r) {
    memset(r, 0, sizeof *r);
    const char *end = body + len;
    const char *p = skip_ws(body, end);
    if (p >= end || *p != '{' || !pv_json_skip(p, end)) return false;

    pv_json_string(pv_json_get(p, end, "error"), end, r->error, sizeof r->error);
    pv_json_string(pv_json_get(p, end, "device_token"), end, r->token, sizeof r->token);
    pv_json_bool(pv_json_get(p, end, "claimed"), end, &r->claimed);
    pv_json_string(pv_json_get(p, end, "name"), end, r->name, sizeof r->name);
    pv_json_string(pv_json_get(p, end, "claim_code"), end, r->claim_code, sizeof r->claim_code);
    pv_json_bool(pv_json_get(p, end, "backed_up"), end, &r->backed_up);
    long long n;
    if (pv_json_int(pv_json_get(p, end, "poll_seconds"), end, &n) && n > 0 && n < 86400) r->poll_seconds = (int)n;

    r->has_config_name = pv_json_string(pv_json_get(p, end, "config_name"), end, r->config_name, sizeof r->config_name);

    const char *config = pv_json_get(p, end, "config");
    if (config && *config == '{' && pv_json_int(pv_json_get(config, end, "id"), end, &n) && n > 0) {
        const char *data = pv_json_get(config, end, "data");
        const char *data_end = pv_json_skip(data, end);
        if (data && *data == '{' && data_end) {
            r->config_id = n;
            r->config = data;
            r->config_end = data_end;
        }
    }
    return true;
}
