/*
 * ESP-AT client for the WiFi ESP Click: AT commands and HTTPS requests over
 * the module's own TLS (one socket, AT+CIPMUX=0).
 *
 * Ported from the NECTO Studio build, where it was proven against the
 * Click's upgraded ESP-AT firmware. On Zephyr the receive side comes from an
 * interrupt-fed ring (esp_uart.c) and requests may be POSTs with headers.
 */
#include "esp_at_net.h"
#include "esp_uart.h"
#include <zephyr/kernel.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AT_POLL_MS          5U
#define AT_BUF_LEN         640U
#define HTTP_RAW_MAX      6144U   /* Firebase sign-in replies carry ~2 KB of tokens */
#define HTTP_REQUEST_MAX  4096U   /* sent in several CIPSENDs if needed */
#define CIPSEND_MAX       2048U   /* ESP-AT limit for one AT+CIPSEND */
#define HTTP_RX_TIMEOUT  30000U

static char g_at_reply[AT_BUF_LEN];
static char g_raw_http[HTTP_RAW_MAX];
static char g_stage[40];
static char g_error[120];
static char g_modem_reply[160];
static size_t g_http_bytes;

const char *esp_at_last_response(void) { return g_at_reply; }
const char *esp_at_last_stage(void) { return g_stage; }
const char *esp_at_last_error(void) { return g_error; }
const char *esp_at_last_modem_reply(void) { return g_modem_reply; }
size_t esp_at_last_http_bytes(void) { return g_http_bytes; }

static void stage_set(const char *name)
{
    snprintf(g_stage, sizeof(g_stage), "%s", name);
}

static void error_set(const char *description)
{
    snprintf(g_error, sizeof(g_error), "%s", description);
}

static void record_at_error(const char *description)
{
    size_t i, n = strlen(g_at_reply);
    error_set(description);
    if (n >= sizeof(g_modem_reply)) n = sizeof(g_modem_reply) - 1U;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)g_at_reply[i];
        g_modem_reply[i] = (c >= 32U && c < 127U) ? (char)c : ' ';
    }
    g_modem_reply[n] = '\0';
}

static bool at_send_line(const char *line)
{
    size_t n;
    if (!line) return false;
    n = strlen(line);
    if (n + 2U >= 200U) return false;
    esp_uart_write(line, n);
    esp_uart_write("\r\n", 2);
    return true;
}

static bool wait_for(const char *wanted, uint32_t timeout_ms)
{
    uint32_t elapsed = 0;
    size_t used = 0;
    char buf[80];
    memset(g_at_reply, 0, sizeof(g_at_reply));
    while (elapsed < timeout_ms) {
        int32_t got = esp_uart_read(buf, sizeof(buf));
        int32_t i;
        for (i = 0; i < got; ++i) {
            char c = buf[i];
            if (used + 2U >= sizeof(g_at_reply)) {
                size_t keep = sizeof(g_at_reply) / 2U;
                memmove(g_at_reply, g_at_reply + used - keep, keep);
                used = keep;
            }
            g_at_reply[used++] = c;
            g_at_reply[used] = 0;
            if (strstr(g_at_reply, wanted)) return true;
            if (strstr(g_at_reply, "\r\nERROR\r\n") ||
                strstr(g_at_reply, "\r\nFAIL\r\n") ||
                strstr(g_at_reply, "busy p")) return false;
        }
        if (got <= 0) {
            k_msleep(AT_POLL_MS);
            elapsed += AT_POLL_MS;
        }
    }
    return false;
}

bool esp_at_command(const char *line, uint32_t timeout_ms)
{
    if (!line) return false;
    esp_uart_clear();
    if (!at_send_line(line)) return false;
    return wait_for("\r\nOK\r\n", timeout_ms);
}

bool esp_at_wait_for_prompt(uint32_t timeout_ms)
{
    return wait_for(">", timeout_ms);
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool header_has(const char *data, size_t n, const char *word)
{
    size_t i, j, m = strlen(word);
    for (i = 0; i + m <= n; ++i) {
        for (j = 0; j < m; ++j)
            if (tolower((unsigned char)data[i+j]) !=
                tolower((unsigned char)word[j])) break;
        if (j == m) return true;
    }
    return false;
}

bool http_decode(const char *response, size_t n,
                 char *body, size_t cap, int *_code)
{
    const char *hdrend = NULL, *s;
    size_t header_len, body_len, i;
    int status = 0;
    bool chunked;
    if (_code) *_code = 0;
    if (!response || !body || !cap || n < 16U) return false;
    for (i = 0; i + 3U < n; ++i) {
        if (memcmp(response + i, "\r\n\r\n", 4) == 0) {
            hdrend = response + i;
            break;
        }
    }
    if (!hdrend || strncmp(response, "HTTP/1.", 7) != 0) return false;
    s = memchr(response, ' ', (size_t)(hdrend - response));
    if (!s) return false;
    status = atoi(s + 1);
    if (_code) *_code = status;
    if (status != 200) return false;
    header_len = (size_t)(hdrend - response) + 4U;
    chunked = header_has(response, header_len, "transfer-encoding: chunked");
    s = response + header_len;
    body_len = n - header_len;
    if (!chunked) {
        const char *p = NULL;
        for (i = 0; i + 15U <= header_len; ++i) {
            if (header_has(response + i, 15U, "content-length:")) {
                p = response + i + 15U;
                break;
            }
        }
        if (p) {
            unsigned long expected = strtoul(p, NULL, 10);
            if (expected > body_len) return false;
            body_len = (size_t)expected;
        }
        if (body_len >= cap) return false;
        memcpy(body, s, body_len);
        body[body_len] = 0;
        return true;
    }
    {
        size_t pos = 0, used = 0;
        while (pos < body_len) {
            size_t chunk_size = 0;
            int x;
            bool digits = false;
            while (pos < body_len && (x = hex_digit(s[pos])) >= 0) {
                digits = true;
                if (chunk_size > HTTP_RAW_MAX / 16) return false;
                chunk_size = chunk_size * 16U + (size_t)x;
                ++pos;
            }
            if (!digits) return false;
            while (pos + 1 < body_len && !(s[pos] == '\r' && s[pos+1] == '\n')) ++pos;
            if (pos + 1 >= body_len) return false;
            pos += 2;
            if (chunk_size == 0) { body[used] = 0; return true; }
            if (used >= cap || chunk_size >= cap - used ||
                chunk_size > body_len - pos) return false;
            memcpy(body + used, s + pos, chunk_size);
            used += chunk_size;
            pos += chunk_size;
            if (pos + 1 >= body_len || s[pos] != '\r' || s[pos+1] != '\n') return false;
            pos += 2;
        }
    }
    return false;
}

/* ESP8266 emits unsolicited +IPD frames (potentially BEFORE SEND OK).
 * A fast API response can overflow the UART RX ring if we only start
 * consuming it after finishing the HTTP request. The same receiver is
 * therefore used WHILE transmitting and while waiting for a response. */
typedef struct {
    unsigned int state;       /* 0 text, 1 IPD length, 2 IPD data, 3 IPD address */
    unsigned int prefix;
    unsigned int digits;
    size_t pending;
    size_t used;
    size_t text_used;
    bool closed;
    bool send_failed;
    bool invalid;
} http_rx_t;

static http_rx_t g_rx;

static void rx_init(void)
{
    memset(&g_rx, 0, sizeof(g_rx));
    memset(g_modem_reply, 0, sizeof(g_modem_reply));
    g_http_bytes = 0;
}

static void rx_text_byte(char c)
{
    static const char prefix[] = "+IPD,";
    if (g_rx.text_used + 1U < sizeof(g_modem_reply)) {
        unsigned char u = (unsigned char)c;
        g_modem_reply[g_rx.text_used++] =
            (u >= 32U && u < 127U) ? c : ' ';
        g_modem_reply[g_rx.text_used] = 0;
    }
    if (c == prefix[g_rx.prefix]) {
        if (++g_rx.prefix == sizeof(prefix) - 1U) {
            g_rx.state = 1U;
            g_rx.prefix = 0;
            g_rx.pending = 0;
            g_rx.digits = 0;
        }
    } else {
        g_rx.prefix = (c == prefix[0]) ? 1U : 0U;
    }
    /* Only examine modem text, never binary +IPD payloads. */
    if (strstr(g_modem_reply, "CLOSED")) g_rx.closed = true;
    if (strstr(g_modem_reply, "SEND FAIL") ||
        strstr(g_modem_reply, "ERROR") ||
        strstr(g_modem_reply, "busy p")) g_rx.send_failed = true;
}

static void rx_byte(char c)
{
    if (g_rx.state == 2U) {
        if (g_rx.used + 1U >= sizeof(g_raw_http)) {
            g_rx.invalid = true;
            return;
        }
        g_raw_http[g_rx.used++] = c;
        if (--g_rx.pending == 0U) g_rx.state = 0U;
        return;
    }
    if (g_rx.state == 1U) {
        if (c >= '0' && c <= '9') {
            if (g_rx.pending > 65535U) { g_rx.invalid = true; return; }
            g_rx.pending = g_rx.pending * 10U + (size_t)(c - '0');
            ++g_rx.digits;
        } else if (c == ':' && g_rx.digits) {
            g_rx.state = g_rx.pending ? 2U : 0U;
        } else if (c == ',' && g_rx.digits) {
            /* AT+CIPDINFO=1 adds remote IP and port after length. */
            g_rx.state = 3U;
        } else g_rx.invalid = true;
        return;
    }
    if (g_rx.state == 3U) {
        if (c == ':') g_rx.state = g_rx.pending ? 2U : 0U;
        return;
    }
    rx_text_byte(c);
}

static int32_t rx_pump(void)
{
    char buf[96];
    int32_t total = 0, got, i;
    if (g_rx.invalid) return 0;
    /* Drain until empty. */
    do {
        got = esp_uart_read(buf, sizeof(buf));
        if (got < 0) { g_rx.invalid = true; break; }
        for (i = 0; i < got; ++i) {
            rx_byte(buf[i]);
            if (g_rx.invalid) break;
        }
        total += got;
        if (g_rx.invalid) break;
    } while (got > 0);
    g_http_bytes = g_rx.used;
    return total;
}

static bool write_request_and_receive(const char *buf, size_t len)
{
    while (len && !g_rx.invalid) {
        size_t n = len > 64U ? 64U : len;
        esp_uart_write(buf, n);
        buf += n;
        len -= n;
        /* Parse any early response bytes as we go. */
        (void)rx_pump();
    }
    return !g_rx.invalid;
}

static bool read_http(char *body, size_t cap, int *_code)
{
    unsigned int elapsed = 0, idle = 0;
    while (elapsed < HTTP_RX_TIMEOUT && !g_rx.invalid) {
        int32_t got = rx_pump();
        if (got > 0) idle = 0;
        else {
            k_msleep(AT_POLL_MS);
            idle += AT_POLL_MS;
            elapsed += AT_POLL_MS;
        }
        if (g_rx.state == 0U && g_rx.used > 0U && idle >= 150U) {
            g_raw_http[g_rx.used] = 0;
            if (http_decode(g_raw_http, g_rx.used, body, cap, _code))
                return true;
            /* Non-200 response: report its HTTP status without a 30s wait. */
            if (_code && *_code != 0) break;
        }
        if (g_rx.closed && g_rx.state == 0U && idle >= 250U) break;
        if (g_rx.send_failed && g_rx.used == 0U && idle >= 250U) break;
    }
    if (g_rx.invalid) {
        error_set("Invalid +IPD frame or HTTP receive buffer exceeded 6 KB");
        return false;
    }
    if (g_rx.state != 0U) {
        error_set("Incomplete +IPD payload (UART data may have been lost)");
        return false;
    }
    if (!g_rx.used) {
        error_set(g_rx.send_failed ? "ESP reported SEND FAIL / ERROR" :
                  "No +IPD response data received from ESP");
        return false;
    }
    g_raw_http[g_rx.used] = 0;
    if (http_decode(g_raw_http, g_rx.used, body, cap, _code)) return true;
    if (_code && *_code != 0)
        error_set("HTTP status not 200 or response body incomplete");
    else
        error_set("Received +IPD bytes but no complete HTTP response");
    return false;
}

bool esp_at_https_request(const char *method, const char *host,
                          const char *path, const char *extra_headers,
                          const char *content_type, const char *payload,
                          char *body, size_t capacity, int *http_code)
{
    static char request[HTTP_REQUEST_MAX];
    char at[160];
    bool ok;
    int len;
    size_t payload_len = payload ? strlen(payload) : 0U;
    if (http_code) *http_code = 0;
    stage_set("input validation");
    error_set("");
    g_modem_reply[0] = 0;
    g_http_bytes = 0;
    if (!method || !host || !path || !body || !capacity) {
        error_set("Invalid network request arguments");
        return false;
    }
    /* Ensure single channel and ESP active (+IPD) receive mode. */
    (void)esp_at_command("AT+CIPCLOSE", 1300U);
    stage_set("AT+CIPMUX=0");
    if (!esp_at_command("AT+CIPMUX=0", 2500U)) {
        record_at_error("Could not configure single socket");
        return false;
    }
    (void)esp_at_command("AT+CIPRECVMODE=0", 2500U); /* optional on old firmware */
    (void)esp_at_command("AT+CIPDINFO=0", 1500U); /* no peer metadata */

    /* Legacy ESP8266 AT firmware may need a larger SSL record buffer.
     * Non-fatal: the command may not exist, or the ESP may lack the RAM. */
    (void)esp_at_command("AT+CIPSSLSIZE=4096", 1500U);

    /* Legacy firmware may not support SNI. Remember this fact so a
     * subsequent TLS close is reported as a compatibility possibility. */
    len = snprintf(at, sizeof(at), "AT+CIPSSLCSNI=\"%s\"", host);
    if (len <= 0 || (size_t)len >= sizeof(at)) {
        error_set("HTTPS hostname too long for SNI command");
        return false;
    }
    bool sni_available = esp_at_command(at, 1500U);

    stage_set("AT+CIPSTART SSL");
    len = snprintf(at, sizeof(at), "AT+CIPSTART=\"SSL\",\"%s\",443", host);
    if (len <= 0 || (size_t)len >= sizeof(at)) {
        error_set("HTTPS hostname is too long");
        return false;
    }
    if (!esp_at_command(at, 25000U)) {
        record_at_error("ESP could not establish SSL/TLS connection");
        return false;
    }
    /* On old ESP-AT releases the transcript can be 'CLOSED\r\nOK'.
     * A generic wait_for(OK) previously called this a successful open. */
    if (strstr(g_at_reply, "CLOSED") != NULL) {
        record_at_error(sni_available ?
            "ESP closed TLS socket during handshake (firmware/TLS compatibility?)" :
            "ESP closed TLS socket during handshake (SNI unsupported; old TLS firmware?)");
        return false;
    }

    /* Verify live socket AFTER the CIPSTART OK. For AT 1.6.x, STATUS:3
     * means a TCP/SSL link is established. 2/4 mean no usable link.
     * This also catches a delayed CLOSED that followed CIPSTART OK. */
    stage_set("AT+CIPSTATUS after SSL");
    if (!esp_at_command("AT+CIPSTATUS", 2500U)) {
        record_at_error("Cannot verify SSL link with AT+CIPSTATUS");
        goto cleanup;
    }
    if (strstr(g_at_reply, "STATUS:3") == NULL ||
        strstr(g_at_reply, "CLOSED") != NULL) {
        record_at_error(sni_available ?
            "SSL link closed before sending (try newer ESP-AT/TLS firmware)" :
            "SSL link closed before sending; firmware lacks SNI (upgrade ESP-AT)");
        goto cleanup;
    }

    stage_set("HTTP request construction");
    len = snprintf(request, sizeof(request),
        "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: SoVa-DigiFrame/1.0\r\n"
        "Accept: application/json\r\nAccept-Encoding: identity\r\n"
        "Connection: close\r\n%s",
        method, path, host, extra_headers ? extra_headers : "");
    if (len > 0 && (size_t)len < sizeof(request) && payload) {
        len += snprintf(request + len, sizeof(request) - (size_t)len,
            "Content-Type: %s\r\nContent-Length: %u\r\n\r\n%s",
            content_type ? content_type : "application/json",
            (unsigned int)payload_len, payload);
    } else if (len > 0 && (size_t)len < sizeof(request)) {
        len += snprintf(request + len, sizeof(request) - (size_t)len, "\r\n");
    }
    if (len <= 0 || (size_t)len >= sizeof(request)) {
        error_set("HTTP request exceeds 4 KB");
        goto cleanup;
    }
    /* A Firebase ID token alone is ~1 KB, so a request can be larger than
     * one CIPSEND: send it in pieces, each confirmed by SEND OK. The server
     * cannot answer before the last piece, so only that one is followed by
     * the +IPD receiver. */
    {
        size_t off = 0U, total = (size_t)len;
        esp_uart_clear();
        while (off < total) {
            size_t n = total - off > CIPSEND_MAX ? CIPSEND_MAX : total - off;
            bool last = (off + n == total);
            stage_set("AT+CIPSEND prompt");
            snprintf(at, sizeof(at), "AT+CIPSEND=%u", (unsigned int)n);
            if (!at_send_line(at) || !esp_at_wait_for_prompt(7000U)) {
                record_at_error("ESP did not accept AT+CIPSEND");
                goto cleanup;
            }
            if (!last) {
                esp_uart_write(request + off, n);
                if (!wait_for("SEND OK", 10000U)) {
                    record_at_error("ESP did not confirm a request piece");
                    goto cleanup;
                }
            } else {
                stage_set("HTTP response (+IPD)");
                rx_init();
                if (!write_request_and_receive(request + off, n)) {
                    error_set("UART receive overflow during HTTP request");
                    goto cleanup;
                }
            }
            off += n;
        }
    }
    ok = read_http(body, capacity, http_code);
    /* Keep diagnostic text from the original failure: CIPCLOSE overwrites
     * the generic AT response buffer but not these saved fields. */
    (void)esp_at_command("AT+CIPCLOSE", 1800U);
    if (ok) {
        stage_set("complete");
        error_set("");
    }
    return ok;

cleanup:
    (void)esp_at_command("AT+CIPCLOSE", 1800U);
    return false;
}

bool esp_at_get_https(const char *host, const char *path,
                      char *body, size_t capacity, int *http_code)
{
    return esp_at_https_request("GET", host, path, NULL, NULL, NULL,
                                body, capacity, http_code);
}
