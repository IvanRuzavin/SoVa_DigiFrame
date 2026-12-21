/* Host tests for the clock, the JSON helpers and the SoVa app protocol.
 * Links the real clock.c, json_lite.c, remote_control.c (parsers only,
 * SOVA_HOST_TEST) and digiframe64.c against the mocked FT900 in mock_ft900.c. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "digiframe64.h"
#include "json_lite.h"
#include "remote_control.h"

static void test_clock(void)
{
    int64_t t;
    df64_time_t lt;
    int y, m, d;

    assert(clock_days_from_civil(1970, 1, 1) == 0);
    assert(clock_days_from_civil(2000, 3, 1) == 11017);
    clock_civil_from_days(20801, &y, &m, &d);            /* 2026-12-14 */
    assert(y == 2026 && m == 12 && d == 14);

    assert(clock_parse_sntp("\r\n+CIPSNTPTIME:Mon Dec 14 17:05:09 2026\r\nOK\r\n", &t));
    assert(t == 20801LL * 86400 + 17 * 3600 + 5 * 60 + 9);
    /* An ESP that has not synced yet reports 1970. */
    assert(!clock_parse_sntp("+CIPSNTPTIME:Thu Jan 01 00:00:08 1970", &t));
    assert(!clock_parse_sntp("ERROR", &t));

    /* Winter: CET (+1). 17:05 UTC on a Monday -> 18:05. */
    assert(!clock_valid());
    clock_local(0, &lt);
    assert(!lt.valid);
    clock_set_utc(t, 1000);
    clock_local(1000, &lt);
    assert(lt.valid && lt.hour == 18 && lt.minute == 5 && lt.second == 9);
    assert(lt.weekday == 1 && lt.day == 14 && lt.month == 12 && lt.year == 2026);
    /* The clock runs from uptime: 3 h later, across nothing special. */
    clock_local(1000 + 3LL * 3600 * 1000, &lt);
    assert(lt.hour == 21);
    /* ... and rolls over midnight into Tuesday. */
    clock_local(1000 + 6LL * 3600 * 1000, &lt);
    assert(lt.hour == 0 && lt.day == 15 && lt.weekday == 2);

    /* EU summer time 2026: 29 March 01:00 UTC to 25 October 01:00 UTC. */
    int64_t mar29 = clock_days_from_civil(2026, 3, 29) * 86400;
    int64_t oct25 = clock_days_from_civil(2026, 10, 25) * 86400;
    assert(clock_belgrade_offset(mar29 + 3600 - 1) == 3600);
    assert(clock_belgrade_offset(mar29 + 3600) == 7200);
    assert(clock_belgrade_offset(oct25 + 3600 - 1) == 7200);
    assert(clock_belgrade_offset(oct25 + 3600) == 3600);
    assert(clock_belgrade_offset(clock_days_from_civil(2026, 7, 1) * 86400) == 7200);
}

static void test_json(void)
{
    const char *doc = "{ \"a\": {\"x\": 1}, \"b\" : \"hi \\\"there\\\" \\u00e9\\u0041\", \"n\": \"-42\" }";
    char buf[64];
    int64_t n;

    assert(json_member(doc, "missing") == NULL);
    assert(json_member(json_member(doc, "a"), "x") != NULL);
    /* Keys inside nested objects are not members of the outer one. */
    assert(json_member(doc, "x") == NULL);
    assert(json_string(json_member(doc, "b"), buf, sizeof(buf)));
    assert(strcmp(buf, "hi \"there\" ?A") == 0);
    assert(json_int64(json_member(doc, "n"), &n) && n == -42);
    assert(!json_string(json_member(doc, "b"), buf, 4));   /* too small */

    assert(json_escape("say \"hi\"\n", buf, sizeof(buf)));
    assert(strcmp(buf, "\"say \\\"hi\\\"\\u000a\"") == 0);
}

static void test_remote(void)
{
    remote_control_t c;
    char token[32];
    char body[1024];
    const char *doc =
        "{\n  \"name\": \"projects/p/databases/(default)/documents/digiframe/control\",\n"
        "  \"fields\": {\n"
        "    \"message\": {\"stringValue\": \"\\u041f\\u0440\\u0438\\u0432\\u0435\\u0442 Sova!\"},\n"
        "    \"mode\": {\"integerValue\": \"3\"},\n"
        "    \"picture\": {\"integerValue\": \"2\"},\n"
        "    \"brightness\": {\"integerValue\": \"-1\"},\n"
        "    \"seq\": {\"integerValue\": \"17\"}\n"
        "  },\n  \"createTime\": \"2026-12-14T10:00:00Z\",\n"
        "  \"updateTime\": \"2026-12-14T10:05:00Z\"\n}\n";

    assert(remote_parse_control(doc, &c));
    assert(c.has_seq && c.seq == 17);
    assert(c.mode == DF64_MESSAGE);
    assert(c.picture == DF64_PIC_FLOWERS);
    assert(c.brightness == REMOTE_BRIGHTNESS_AUTO);
    assert(c.has_message && strcmp(c.message, "?????? Sova!") == 0);

    /* Out-of-range mode is ignored, brightness is clamped, no seq = no-op. */
    assert(remote_parse_control(
        "{\"fields\":{\"seq\":{\"integerValue\":\"2\"},\"mode\":{\"integerValue\":\"9\"},"
        "\"picture\":{\"integerValue\":\"5\"},"
        "\"brightness\":{\"integerValue\":\"250\"}}}", &c));
    assert(c.mode == REMOTE_FIELD_ABSENT && c.brightness == 100 && !c.has_message);
    assert(c.picture == REMOTE_FIELD_ABSENT);
    assert(!remote_parse_control("{\"fields\":{\"mode\":{\"integerValue\":\"1\"}}}", &c));
    assert(!remote_parse_control("{\"error\":{\"code\":403}}", &c));

    /* Applying a command changes the display state. */
    assert(remote_parse_control(doc, &c));
    remote_apply(&c);
    assert(df64_get_mode() == DF64_MESSAGE);
    assert(df64_get_picture() == DF64_PIC_FLOWERS);
    {
        char msg[DF64_MESSAGE_MAX + 1U];
        df64_get_message(msg, sizeof(msg));
        assert(strcmp(msg, "?????? SOVA!") == 0);
    }

    assert(remote_parse_signin("{\"kind\":\"x\",\"idToken\":\"eyJabc.def\",\"expiresIn\":\"3600\"}",
                               token, sizeof(token)));
    assert(strcmp(token, "eyJabc.def") == 0);
    assert(!remote_parse_signin("{\"error\":{\"message\":\"INVALID_PASSWORD\"}}", token, sizeof(token)));

    df64_set_message("a \"quoted\" note");
    assert(remote_build_status(body, sizeof(body), "sova-test", 17, 3600, false));
    assert(strstr(body, "documents/digiframe/status\""));
    assert(strstr(body, "\"mode\":{\"integerValue\":\"3\"}"));
    assert(strstr(body, "\"picture\":{\"integerValue\":\"2\"}"));
    assert(strstr(body, "\"ackSeq\":{\"integerValue\":\"17\"}"));
    assert(strstr(body, "\"stringValue\":\"A \\\"QUOTED\\\" NOTE\""));
    assert(strstr(body, "\"setToServerValue\":\"REQUEST_TIME\""));
    assert(!remote_build_status(body, 64, "sova-test", 17, 3600, false));
}

int main(void)
{
    assert(df64_init());
    test_clock();
    test_json();
    test_remote();
    printf("PASS: clock + EU summer time, JSON helpers, Firestore control/status protocol\n");
    return 0;
}
