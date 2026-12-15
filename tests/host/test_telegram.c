/* Telegram update parser and command handler, without the network. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "digiframe64.h"
#include "esp_at_net.h"
#include "telegram_control.h"

/* Never called by the functions under test; present for linking. */
bool esp_at_get_https(const char *host, const char *path, char *body,
                      size_t capacity, int *http_code)
{
    (void)host; (void)path; (void)body; (void)capacity;
    if (http_code) *http_code = 0;
    return false;
}

int main(void)
{
    char cmd[100], reply[130];
    int64_t next = 0;
    const char *update =
        "{\"ok\":true,\"result\":[{\"update_id\":500,\"message\":{\"message_id\":1,"
        "\"chat\":{\"id\":825605299,\"type\":\"private\"},\"text\":\"/message hi there\"}}]}";

    assert(df64_init());
    assert(telegram_decode_update("{\"ok\":true,\"result\":[]}", "1", &next, cmd, sizeof(cmd))
           == TG_UPDATE_NONE);
    assert(telegram_decode_update(update, "111,825605299", &next, cmd, sizeof(cmd))
           == TG_UPDATE_AUTHORIZED);
    assert(next == 501 && strcmp(cmd, "/message hi there") == 0);
    assert(telegram_apply_command(cmd, reply, sizeof(reply)));
    assert(df64_get_mode() == DF64_MESSAGE);

    /* Someone else's chat: skipped, but the offset still moves on, and no
     * command is left behind in the buffer. */
    next = 0;
    assert(telegram_decode_update(update, "111", &next, cmd, sizeof(cmd)) == TG_UPDATE_IGNORED);
    assert(next == 501 && cmd[0] == '\0');

    assert(telegram_apply_command("/weather@SovaBot", reply, sizeof(reply)));
    assert(df64_get_mode() == DF64_WEATHER);
    assert(telegram_apply_command("/brightness 40", reply, sizeof(reply)));
    assert(df64_get_brightness_percent() == 40U);
    assert(!telegram_apply_command("/brightness 400", reply, sizeof(reply)));
    assert(!telegram_apply_command("/nope", reply, sizeof(reply)));
    printf("PASS: Telegram update parser and commands\n");
    return 0;
}
