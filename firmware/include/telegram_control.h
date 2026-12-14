#ifndef NECTO_TELEGRAM_CONTROL_H
#define NECTO_TELEGRAM_CONTROL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Telegram uses the existing 64x64 mode/message setters. No ESP32 libs.
 * Network support is optional and requires modern TLS-capable ESP-AT.
 * Only commands from the chat ID(s) in TELEGRAM_ALLOWED_CHAT_ID are accepted;
 * several IDs may be given comma separated, e.g. "123456789,987654321".
 * Each accepted command is answered in the chat it came from.
 */
typedef enum {
    TG_UPDATE_INVALID = -1,
    TG_UPDATE_NONE = 0,
    TG_UPDATE_IGNORED = 1,
    TG_UPDATE_AUTHORIZED = 2
} tg_update_result_t;

/* Pure parser used by tests and optional HTTPS polling. When an update is
 * returned, next_offset is set to its update_id+1, even if unauthorized.
 */
tg_update_result_t telegram_decode_update(const char *json,
    const char *allowed_chat_id, int64_t *next_offset,
    char *command, size_t command_capacity);

/* Apply an authenticated command. Returns false for unknown commands.
 * reply is optional and contains a short confirmation or usage help. */
bool telegram_apply_command(const char *command, char *reply,
                            size_t reply_capacity);

/* Poll Telegram Bot API once over the existing HTTPS ESP-AT transport.
 * Caller must enable this only when actual TLS certificate authentication is
 * configured and verified. No callback/webhook or incoming server is needed.
 */
bool telegram_poll_once(const char *bot_token, const char *allowed_chat_id);

extern volatile uint32_t telegram_updates_accepted;
extern volatile uint32_t telegram_updates_ignored;
extern volatile uint32_t telegram_poll_failures;

#endif