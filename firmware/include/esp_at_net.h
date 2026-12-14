#ifndef SOVA_ESP_AT_NET_H
#define SOVA_ESP_AT_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Single ESP8266 UART modem, single TLS socket. Call from one thread only. */
bool esp_at_command(const char *line, uint32_t timeout_ms);
const char *esp_at_last_response(void);
bool esp_at_wait_for_prompt(uint32_t timeout_ms);

/* HTTPS through the ESP's own TLS. extra_headers is either NULL or complete
 * header lines, each ending in "\r\n". payload (NULL for none) is sent with
 * Content-Type/Content-Length. body receives the decoded 200 response. */
bool esp_at_https_request(const char *method, const char *host,
                          const char *path, const char *extra_headers,
                          const char *content_type, const char *payload,
                          char *body, size_t capacity, int *http_code);
bool esp_at_get_https(const char *host, const char *path,
                      char *body, size_t capacity, int *http_code);

const char *esp_at_last_stage(void);
const char *esp_at_last_error(void);
const char *esp_at_last_modem_reply(void);
size_t esp_at_last_http_bytes(void);

/* Pure HTTP utility: exposed for host-side tests. */
bool http_decode(const char *response, size_t response_length,
                 char *body, size_t capacity, int *_code);

#endif
