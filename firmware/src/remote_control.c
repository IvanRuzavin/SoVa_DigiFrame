#include "remote_control.h"
#include "json_lite.h"
#include "app_config.h"

#include <stdio.h>
#include <string.h>

#define FW_VERSION "1.1.0"

/* ------------------------------------------------------------- parsers */

static bool fs_int(const char *fields, const char *name, int64_t *out)
{
    const char *f = json_member(fields, name);
    const char *v;
    if (!f) {
        return false;
    }
    v = json_member(f, "integerValue");
    if (v) {
        return json_int64(v, out);
    }
    v = json_member(f, "doubleValue");   /* a number typed in the console */
    return v && json_int64(v, out);
}

bool remote_parse_control(const char *json, remote_control_t *out)
{
    const char *fields, *f, *v;
    int64_t n;

    if (!json || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->mode = REMOTE_FIELD_ABSENT;
    out->picture = REMOTE_FIELD_ABSENT;
    out->brightness = REMOTE_FIELD_ABSENT;

    fields = json_member(json, "fields");
    if (!fields) {
        return false;
    }
    if (fs_int(fields, "seq", &n)) {
        out->has_seq = true;
        out->seq = n;
    }
    if (fs_int(fields, "mode", &n) && n >= DF64_CLOCK && n <= DF64_GEOMETRY) {
        out->mode = (int)n;
    }
    if (fs_int(fields, "picture", &n) && n >= 0 && n < DF64_PICTURE_COUNT) {
        out->picture = (int)n;
    }
    if (fs_int(fields, "brightness", &n)) {
        if (n < 0) {
            out->brightness = REMOTE_BRIGHTNESS_AUTO;
        } else {
            out->brightness = n > 100 ? 100 : (int)n;
        }
    }
    f = json_member(fields, "message");
    if (f && (v = json_member(f, "stringValue")) != NULL) {
        char tmp[4 * (DF64_MESSAGE_MAX + 1U)];
        if (json_string(v, tmp, sizeof(tmp))) {
            /* The display shows at most DF64_MESSAGE_MAX characters. */
            size_t n = strlen(tmp);
            if (n > DF64_MESSAGE_MAX) {
                n = DF64_MESSAGE_MAX;
            }
            memcpy(out->message, tmp, n);
            out->message[n] = '\0';
            out->has_message = true;
        }
    }
    return out->has_seq;
}

bool remote_parse_signin(const char *json, char *id_token, size_t capacity)
{
    const char *v = json ? json_member(json, "idToken") : NULL;
    return v && json_string(v, id_token, capacity) && id_token[0] != '\0';
}

void remote_apply(const remote_control_t *c)
{
    if (c->has_message && c->message[0]) {
        df64_set_message(c->message);
    }
    if (c->picture != REMOTE_FIELD_ABSENT) {
        df64_set_picture((df64_picture_t)c->picture);
    }
    if (c->mode != REMOTE_FIELD_ABSENT) {
        df64_set_mode((df64_mode_t)c->mode);
    }
    if (c->brightness == REMOTE_BRIGHTNESS_AUTO) {
        df64_set_brightness_percent((uint8_t)DF64_BRIGHTNESS_PERCENT);
    } else if (c->brightness != REMOTE_FIELD_ABSENT) {
        df64_set_brightness_percent((uint8_t)c->brightness);
    }
}

bool remote_build_status(char *out, size_t capacity, const char *project_id,
                         int64_t ack_seq, int64_t uptime_s, bool safe_pacing)
{
    char message[DF64_MESSAGE_MAX + 1U];
    char escaped[8 * (DF64_MESSAGE_MAX + 1U)];
    int n;

    df64_get_message(message, sizeof(message));
    if (!json_escape(message, escaped, sizeof(escaped))) {
        return false;
    }
    n = snprintf(out, capacity,
        "{\"writes\":[{\"update\":{"
        "\"name\":\"projects/%s/databases/(default)/documents/digiframe/status\","
        "\"fields\":{"
        "\"mode\":{\"integerValue\":\"%d\"},"
        "\"message\":{\"stringValue\":%s},"
        "\"picture\":{\"integerValue\":\"%d\"},"
        "\"brightness\":{\"integerValue\":\"%u\"},"
        "\"ackSeq\":{\"integerValue\":\"%lld\"},"
        "\"uptimeS\":{\"integerValue\":\"%lld\"},"
        "\"safePacing\":{\"booleanValue\":%s},"
        "\"fw\":{\"stringValue\":\"" FW_VERSION "\"}}},"
        "\"updateTransforms\":[{\"fieldPath\":\"lastSeen\","
        "\"setToServerValue\":\"REQUEST_TIME\"}]}]}",
        project_id, (int)df64_get_mode(), escaped, (int)df64_get_picture(),
        (unsigned int)df64_get_brightness_percent(),
        (long long)ack_seq, (long long)uptime_s,
        safe_pacing ? "true" : "false");
    return n > 0 && (size_t)n < capacity;
}

/* ------------------------------------------------------------- network */
#ifndef SOVA_HOST_TEST

#include "esp_at_net.h"
#include "secrets.h"
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(remote, LOG_LEVEL_INF);

#define AUTH_HOST "identitytoolkit.googleapis.com"
#define FS_HOST   "firestore.googleapis.com"
#define FS_DOCS   "/v1/projects/" FIREBASE_PROJECT_ID "/databases/(default)/documents"
#define TOKEN_LIFETIME_MS (50LL * 60LL * 1000LL)   /* tokens last 60 min */

static char id_token[1600];
static char auth_header[1700];
static int64_t token_expires_ms;
static char reply[6144];
static char request_body[1024];
static int64_t last_seq = -1;      /* -1: apply whatever is there at boot */
static bool applied_flag;

static void forget_token(void)
{
    id_token[0] = '\0';
    token_expires_ms = 0;
}

static bool ensure_token(int64_t now_ms)
{
    char email[96], password[160];
    int code = 0;

    if (id_token[0] && now_ms < token_expires_ms) {
        return true;
    }
    if (!json_escape(FIREBASE_FRAME_EMAIL, email, sizeof(email)) ||
        !json_escape(FIREBASE_FRAME_PASSWORD, password, sizeof(password))) {
        return false;
    }
    (void)snprintf(request_body, sizeof(request_body),
                   "{\"email\":%s,\"password\":%s,\"returnSecureToken\":true}",
                   email, password);
    if (!esp_at_https_request("POST", AUTH_HOST,
            "/v1/accounts:signInWithPassword?key=" FIREBASE_API_KEY,
            NULL, "application/json", request_body,
            reply, sizeof(reply), &code)) {
        LOG_WRN("Firebase sign-in failed (HTTP %d, %s)", code, esp_at_last_error());
        memset(request_body, 0, sizeof(request_body));
        return false;
    }
    memset(request_body, 0, sizeof(request_body));   /* holds the password */
    if (!remote_parse_signin(reply, id_token, sizeof(id_token))) {
        LOG_WRN("Firebase sign-in reply had no idToken");
        forget_token();
        return false;
    }
    (void)snprintf(auth_header, sizeof(auth_header),
                   "Authorization: Bearer %s\r\n", id_token);
    token_expires_ms = now_ms + TOKEN_LIFETIME_MS;
    LOG_INF("Signed in to Firebase as the frame account");
    return true;
}

bool remote_poll(int64_t now_ms)
{
    remote_control_t c;
    int code = 0;

    if (!ensure_token(now_ms)) {
        return false;
    }
    if (!esp_at_https_request("GET", FS_HOST, FS_DOCS "/digiframe/control",
            auth_header, NULL, NULL, reply, sizeof(reply), &code)) {
        if (code == 401 || code == 403) {
            LOG_WRN("Firestore refused the token (HTTP %d); check firestore.rules", code);
            forget_token();
        } else if (code == 404) {
            return true;   /* the app has not written anything yet */
        } else {
            LOG_WRN("Firestore poll failed (HTTP %d, %s)", code, esp_at_last_error());
        }
        return false;
    }
    if (!remote_parse_control(reply, &c)) {
        LOG_WRN("digiframe/control has no seq field");
        return true;
    }
    if (c.seq != last_seq) {
        remote_apply(&c);
        last_seq = c.seq;
        applied_flag = true;
        LOG_INF("App command %lld: mode %d, picture %d, brightness %d",
                (long long)c.seq, c.mode, c.picture, c.brightness);
    }
    return true;
}

bool remote_take_applied(void)
{
    bool was = applied_flag;
    applied_flag = false;
    return was;
}

bool remote_report_status(int64_t now_ms)
{
    static char body[1024];
    int code = 0;

    if (!ensure_token(now_ms)) {
        return false;
    }
    if (!remote_build_status(body, sizeof(body), FIREBASE_PROJECT_ID,
                             last_seq, now_ms / 1000, df64_safe_pacing())) {
        return false;
    }
    if (!esp_at_https_request("POST", FS_HOST, FS_DOCS ":commit",
            auth_header, "application/json", body, reply, sizeof(reply), &code)) {
        if (code == 401 || code == 403) {
            forget_token();
        }
        LOG_WRN("Status report failed (HTTP %d)", code);
        return false;
    }
    return true;
}

#endif /* SOVA_HOST_TEST */
