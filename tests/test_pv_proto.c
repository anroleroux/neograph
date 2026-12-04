#include <string.h>

#include "unity.h"
#include "polyverse/pv_proto.h"
#include "protocol.h"

void setUp(void) {}
void tearDown(void) {}

/* A stored config's payload as the UI saves it: the device's networking, then a
   momentary button n1 labelled "Go", wired to the onboard LED n2. */
static const uint8_t CONFIG[] = {
    0xB0, 0, 0, 0, 9, 0, 0xBD, 0xFC, 0xEA, 0xC1, 0x4E, 0x1E, 0x79, 0x4D,
    0xB1, 0, 0, 0, 5, 1, 'L', '8', 'S', 'G',
    0xB2, 0, 0, 0, 2, 0, 1,
    0x10, 0x00, 0x00, 0x01, 0x01, 0x01,                 /* button n1, momentary */
    0xA0, 0x00, 0x00, 0x01, 0x02, 'G', 'o',             /* its label */
    0x20, 0x00, 0x00, 0x02, 0x03, 0x00, 0x01, 0x00,     /* LED n2 <- n1 */
};
#define GRAPH_AT 31     /* where the graph's messages start */

static const char GRAPH_JSON[] =
    "{\"format\":\"neograph-graph\",\"version\":1,"
    "\"nodes\":[{\"id\":1,\"type\":\"button\",\"label\":\"Go\"},{\"id\":2,\"type\":\"led\"}],"
    "\"messages\":[\"10 00 00 01 01 01\",\"a0 00 00 01 02 47 6f\",\"20 00 00 02 03 00 01 00\"]}";

void test_graph_file_from_a_config(void)
{
    static char buf[1024];
    pv_out o;
    pv_out_init(&o, buf, sizeof buf);
    TEST_ASSERT_TRUE(pv_graph_json(&o, CONFIG, sizeof CONFIG, NULL));
    TEST_ASSERT_EQUAL_STRING(GRAPH_JSON, buf);
}

void test_graph_file_overflow_is_reported(void)
{
    char buf[40];
    pv_out o;
    pv_out_init(&o, buf, sizeof buf);
    TEST_ASSERT_FALSE(pv_graph_json(&o, CONFIG, sizeof CONFIG, NULL));
    TEST_ASSERT_TRUE(o.overflow);

    /* a message cut short */
    char big[1024];
    pv_out_init(&o, big, sizeof big);
    TEST_ASSERT_FALSE(pv_graph_json(&o, CONFIG, sizeof CONFIG - 1, ""));
}

void test_graph_file_back_to_a_config(void)
{
    uint8_t graph[256];
    const char *why = NULL;
    int n = pv_graph_messages(GRAPH_JSON, GRAPH_JSON + strlen(GRAPH_JSON), graph, sizeof graph, &why);
    TEST_ASSERT_EQUAL_INT(sizeof CONFIG - GRAPH_AT, n);
    TEST_ASSERT_EQUAL_MEMORY(CONFIG + GRAPH_AT, graph, n);

    /* with the device's own networking, it is the config again */
    uint8_t packet[256];
    size_t len = pv_config_with_graph(CONFIG, sizeof CONFIG, graph, (size_t)n, NULL, 0, packet, sizeof packet);
    TEST_ASSERT_EQUAL_UINT(PKT_HEADER_LEN + sizeof CONFIG, len);
    TEST_ASSERT_EQUAL_UINT8(PKT_CONFIG, packet[0]);
    TEST_ASSERT_EQUAL_UINT(sizeof CONFIG, packet[1] << 8 | packet[2]);
    TEST_ASSERT_EQUAL_MEMORY(CONFIG, packet + PKT_HEADER_LEN, sizeof CONFIG);

    /* too small for it */
    TEST_ASSERT_EQUAL_UINT(0, pv_config_with_graph(CONFIG, sizeof CONFIG, graph, (size_t)n, NULL, 0, packet, sizeof CONFIG));
}

void test_graph_file_with_a_name(void)
{
    static char buf[1024];
    pv_out o;
    pv_out_init(&o, buf, sizeof buf);
    TEST_ASSERT_TRUE(pv_graph_json(&o, CONFIG, sizeof CONFIG, "Lights \"A\""));
    TEST_ASSERT_EQUAL_STRING_LEN("{\"format\":\"neograph-graph\",\"version\":1,\"name\":\"Lights \\\"A\\\"\",\"nodes\":", buf, 64);
}

/* A config named, renamed and unnamed: the name is device 0's B1 field 05, after
   the networking, and the graph stays as it was. */
void test_config_name(void)
{
    uint8_t packet[256], again[256];
    size_t len = pv_config_with_graph(CONFIG, sizeof CONFIG, NULL, 0, "Go", 0, packet, sizeof packet);
    static const uint8_t NAME[] = { 0xB1, 0, 0, 0, 3, 0x05, 'G', 'o' };
    TEST_ASSERT_EQUAL_UINT(PKT_HEADER_LEN + sizeof CONFIG + sizeof NAME, len);
    TEST_ASSERT_EQUAL_MEMORY(CONFIG, packet + PKT_HEADER_LEN, GRAPH_AT);
    TEST_ASSERT_EQUAL_MEMORY(NAME, packet + PKT_HEADER_LEN + GRAPH_AT, sizeof NAME);
    TEST_ASSERT_EQUAL_MEMORY(CONFIG + GRAPH_AT, packet + PKT_HEADER_LEN + GRAPH_AT + sizeof NAME, sizeof CONFIG - GRAPH_AT);

    /* renamed: one name, the new one */
    size_t len2 = pv_config_with_graph(packet + PKT_HEADER_LEN, len - PKT_HEADER_LEN, NULL, 0, "Stop", 0, again, sizeof again);
    TEST_ASSERT_EQUAL_UINT(len + 2, len2);
    TEST_ASSERT_EQUAL_UINT8('S', again[PKT_HEADER_LEN + GRAPH_AT + 6]);

    /* kept (NULL), and dropped ("") */
    TEST_ASSERT_EQUAL_UINT(len2, pv_config_with_graph(again + PKT_HEADER_LEN, len2 - PKT_HEADER_LEN, NULL, 0, NULL, 0, packet, sizeof packet));
    TEST_ASSERT_EQUAL_UINT(PKT_HEADER_LEN + sizeof CONFIG,
        pv_config_with_graph(again + PKT_HEADER_LEN, len2 - PKT_HEADER_LEN, NULL, 0, "", 0, packet, sizeof packet));
    TEST_ASSERT_EQUAL_MEMORY(CONFIG, packet + PKT_HEADER_LEN, sizeof CONFIG);
}

void test_reply_config_name(void)
{
    const char body[] = "{\"claimed\":true,\"config_name\":\"Caf\\u00e9 \u20ac\"}";
    pv_reply r;
    TEST_ASSERT_TRUE(pv_parse_reply(body, strlen(body), &r));
    TEST_ASSERT_TRUE(r.has_config_name);
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9 \xe2\x82\xac", r.config_name);
}

void test_graph_file_networking_is_dropped(void)
{
    const char file[] = "{\"version\":1,\"format\":\"neograph-graph\",\"messages\":["
        "\"B1 00 00 00 05 01 41 42 43 44\", \" 10 00 00 01 01 01 \"]}";
    uint8_t out[64];
    const char *why = NULL;
    int n = pv_graph_messages(file, file + strlen(file), out, sizeof out, &why);
    TEST_ASSERT_EQUAL_INT(6, n);
    TEST_ASSERT_EQUAL_UINT8(0x10, out[0]);
}

static const char *refused(const char *file, size_t size)
{
    uint8_t out[64];
    const char *why = NULL;
    TEST_ASSERT_EQUAL_INT(-1, pv_graph_messages(file, file + strlen(file), out, size, &why));
    TEST_ASSERT_NOT_NULL(why);
    return why;
}

void test_graph_file_refusals(void)
{
    TEST_ASSERT_EQUAL_STRING("it is not a neoGraph graph file", refused("{\"format\":\"x\",\"version\":1,\"messages\":[]}", 64));
    TEST_ASSERT_EQUAL_STRING("it is not a neoGraph graph file", refused("[]", 64));
    TEST_ASSERT_EQUAL_STRING("it has no version", refused("{\"format\":\"neograph-graph\",\"messages\":[]}", 64));
    TEST_ASSERT_EQUAL_STRING("it is a newer version than this firmware reads",
                             refused("{\"format\":\"neograph-graph\",\"version\":2,\"messages\":[]}", 64));
    TEST_ASSERT_EQUAL_STRING("it has no messages", refused("{\"format\":\"neograph-graph\",\"version\":1}", 64));
    TEST_ASSERT_EQUAL_STRING("it has no nodes", refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[]}", 64));
    TEST_ASSERT_EQUAL_STRING("it has no nodes",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[\"a0 00 00 01 01 41\"]}", 64));
    TEST_ASSERT_EQUAL_STRING("a message is not hex bytes",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[\"10 0 00 01 01 01\"]}", 64));
    TEST_ASSERT_EQUAL_STRING("a message is not hex bytes",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[\"10  00 00 01 01 01\"]}", 64));
    TEST_ASSERT_EQUAL_STRING("a message is not hex bytes",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[16]}", 64));
    TEST_ASSERT_EQUAL_STRING("a message is not one whole message",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[\"10 00 00 01 01 01 01\"]}", 64));
    TEST_ASSERT_EQUAL_STRING("it is more than the device holds",
                             refused("{\"format\":\"neograph-graph\",\"version\":1,\"messages\":[\"10 00 00 01 01 01\"]}", 5));
}

void test_request_body(void)
{
    char buf[256];
    pv_out o;
    pv_out_init(&o, buf, sizeof buf);
    pv_identity id = { 0, "E66118604B3C5A2F", "", "1.0-abc", "192.168.1.20", "neograph-5a2f.local", "5A2F" };
    pv_request_begin(&o, "register", &id);
    pv_puts(&o, "}");
    TEST_ASSERT_FALSE(o.overflow);
    TEST_ASSERT_EQUAL_STRING("{\"action\":\"register\",\"env\":0,\"board_id\":\"E66118604B3C5A2F\","
        "\"firmware\":\"1.0-abc\",\"lan_ip\":\"192.168.1.20\",\"hostname\":\"neograph-5a2f.local\",\"device_name\":\"5A2F\"}", buf);

    pv_out_init(&o, buf, sizeof buf);
    pv_identity tok = { 1, "AB12CD34", "t\"k", "", "", "", "" };
    pv_request_begin(&o, "sync", &tok);
    pv_puts(&o, ",\"applied_config_id\":7}");
    TEST_ASSERT_EQUAL_STRING("{\"action\":\"sync\",\"env\":1,\"board_id\":\"AB12CD34\",\"token\":\"t\\\"k\",\"applied_config_id\":7}", buf);
}

void test_json_strings(void)
{
    char buf[64];
    pv_out o;
    pv_out_init(&o, buf, sizeof buf);
    pv_put_json_string(&o, "a\"b\\c\n", 6);
    TEST_ASSERT_EQUAL_STRING("\"a\\\"b\\\\c\\u000a\"", buf);

    char out[16];
    const char in[] = " \"x\\\"y\\\\z\\u0041\\u00e9\\/\"";
    TEST_ASSERT_TRUE(pv_json_string(in, in + strlen(in), out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("x\"y\\zA\xc3\xa9/", out);       /* \u00e9 as UTF-8 */
    TEST_ASSERT_FALSE(pv_json_string(in, in + strlen(in), out, 4));       /* doesn't fit */
    TEST_ASSERT_FALSE(pv_json_string("12", "12" + 2, out, sizeof out));
}

void test_json_get_and_skip(void)
{
    const char j[] = "{ \"a\" : [1, {\"b\":\"}\"}, true, null], \"n\": -42, \"ok\":false, \"s\":\"v\" }";
    const char *end = j + strlen(j);
    TEST_ASSERT_EQUAL_PTR(end, pv_json_skip(j, end));
    long long n;
    TEST_ASSERT_TRUE(pv_json_int(pv_json_get(j, end, "n"), end, &n));
    TEST_ASSERT_EQUAL_INT64(-42, n);
    bool b = true;
    TEST_ASSERT_TRUE(pv_json_bool(pv_json_get(j, end, "ok"), end, &b));
    TEST_ASSERT_FALSE(b);
    TEST_ASSERT_NULL(pv_json_get(j, end, "b"));          /* not at the top */
    TEST_ASSERT_NULL(pv_json_get(j, end, "missing"));
    TEST_ASSERT_NULL(pv_json_skip("{\"a\":", "{\"a\":" + 5));
    TEST_ASSERT_NULL(pv_json_skip("[1,]", "[1,]" + 4));
}

void test_http_content_length(void)
{
    char r[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\ncontent-length: 7\r\n\r\n{\"a\":1}extra";
    char *body;
    size_t len;
    TEST_ASSERT_EQUAL_INT(200, pv_http_parse(r, strlen(r), &body, &len));
    TEST_ASSERT_EQUAL_UINT(7, len);
    TEST_ASSERT_EQUAL_MEMORY("{\"a\":1}", body, 7);

    char short_body[] = "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n{\"a\":1}";
    TEST_ASSERT_EQUAL_INT(-1, pv_http_parse(short_body, strlen(short_body), &body, &len));
    char no_head[] = "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n";
    TEST_ASSERT_EQUAL_INT(-1, pv_http_parse(no_head, strlen(no_head), &body, &len));
}

void test_http_chunked(void)
{
    char r[] = "HTTP/1.1 401 Unauthorized\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
               "5\r\n{\"err\r\nA;ext=1\r\nor\":\"bad\"}\r\n0\r\n\r\n";
    char *body;
    size_t len;
    TEST_ASSERT_EQUAL_INT(401, pv_http_parse(r, strlen(r), &body, &len));
    TEST_ASSERT_EQUAL_UINT(15, len);
    TEST_ASSERT_EQUAL_MEMORY("{\"error\":\"bad\"}", body, 15);

    char cut[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{\"a\":1}";
    TEST_ASSERT_EQUAL_INT(-1, pv_http_parse(cut, strlen(cut), &body, &len));
}

void test_register_reply(void)
{
    const char b[] = "{\"device_token\":\"abc123\",\"claimed\":false,\"claim_code\":\"K7Q-4MX\","
                     "\"claim_expires_at\":\"2026-12-02T10:00:00.000Z\",\"poll_seconds\":30}";
    pv_reply r;
    TEST_ASSERT_TRUE(pv_parse_reply(b, strlen(b), &r));
    TEST_ASSERT_EQUAL_STRING("abc123", r.token);
    TEST_ASSERT_FALSE(r.claimed);
    TEST_ASSERT_EQUAL_STRING("K7Q-4MX", r.claim_code);
    TEST_ASSERT_EQUAL_INT(30, r.poll_seconds);
    TEST_ASSERT_EQUAL_INT64(0, r.config_id);
    TEST_ASSERT_EQUAL_STRING("", r.error);

    const char e[] = "{\"error\":\"device is claimed; remove it in polyverse to re-register\"}";
    TEST_ASSERT_TRUE(pv_parse_reply(e, strlen(e), &r));
    TEST_ASSERT_EQUAL_STRING("device is claimed; remove it in polyverse to re-register", r.error);
    TEST_ASSERT_FALSE(pv_parse_reply("nope", 4, &r));
}

void test_sync_reply_with_a_config(void)
{
    static char b[1024];
    snprintf(b, sizeof b, "{\"claimed\":true,\"name\":\"Bench \\u0031\",\"config\":{\"id\":42,\"data\":%s},"
             "\"backed_up\":true,\"poll_seconds\":30}", GRAPH_JSON);
    pv_reply r;
    TEST_ASSERT_TRUE(pv_parse_reply(b, strlen(b), &r));
    TEST_ASSERT_TRUE(r.claimed);
    TEST_ASSERT_TRUE(r.backed_up);
    TEST_ASSERT_EQUAL_STRING("Bench 1", r.name);
    TEST_ASSERT_EQUAL_INT64(42, r.config_id);
    TEST_ASSERT_EQUAL_UINT(strlen(GRAPH_JSON), r.config_end - r.config);
    TEST_ASSERT_EQUAL_MEMORY(GRAPH_JSON, r.config, strlen(GRAPH_JSON));

    uint8_t graph[64];
    const char *why = NULL;
    TEST_ASSERT_EQUAL_INT(sizeof CONFIG - GRAPH_AT, pv_graph_messages(r.config, r.config_end, graph, sizeof graph, &why));
}

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_graph_file_from_a_config);
    RUN_TEST(test_graph_file_overflow_is_reported);
    RUN_TEST(test_graph_file_back_to_a_config);
    RUN_TEST(test_graph_file_networking_is_dropped);
    RUN_TEST(test_graph_file_with_a_name);
    RUN_TEST(test_config_name);
    RUN_TEST(test_reply_config_name);
    RUN_TEST(test_graph_file_refusals);
    RUN_TEST(test_request_body);
    RUN_TEST(test_json_strings);
    RUN_TEST(test_json_get_and_skip);
    RUN_TEST(test_http_content_length);
    RUN_TEST(test_http_chunked);
    RUN_TEST(test_register_reply);
    RUN_TEST(test_sync_reply_with_a_config);

    return UNITY_END();
}
