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

    /* Russian text: Telegram escapes it as \\uXXXX. */
    assert(telegram_decode_update(
        "{\"ok\":true,\"result\":[{\"update_id\":501,\"message\":{\"message_id\":2,"
        "\"chat\":{\"id\":825605299},\"text\":\"/message \\u041b\\u044e\\u0431\\u043b\\u044e \\u0451!\"}}]}",
        "825605299", &next, cmd, sizeof(cmd)) == TG_UPDATE_AUTHORIZED);
    assert(telegram_apply_command(cmd, reply, sizeof(reply)));
    {
        char msg[DF64_MESSAGE_BYTES + 1U];
        df64_get_message(msg, sizeof(msg));
        assert(strcmp(msg, "\320\233\320\256\320\221\320\233\320\256\040\320\201!") == 0);
    }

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

    /* Pictures: by name, by number, the next one, the /heart shortcut. */
    assert(telegram_apply_command("/picture rainbow", reply, sizeof(reply)));
    assert(df64_get_mode() == DF64_PICTURE && df64_get_picture() == DF64_PIC_RAINBOW);
    assert(strcmp(reply, "Picture: rainbow") == 0);
    assert(telegram_apply_command("/picture", reply, sizeof(reply)));
    assert(df64_get_picture() == DF64_PIC_STARS);
    assert(telegram_apply_command("/picture", reply, sizeof(reply)));
    assert(df64_get_picture() == DF64_PIC_HEART);           /* wraps round */
    assert(telegram_apply_command("/picture 1", reply, sizeof(reply)));
    assert(df64_get_picture() == DF64_PIC_OWLS);
    assert(!telegram_apply_command("/picture 9", reply, sizeof(reply)));
    assert(!telegram_apply_command("/picture cat", reply, sizeof(reply)));
    assert(df64_get_picture() == DF64_PIC_OWLS);
    assert(telegram_apply_command("/weather", reply, sizeof(reply)));
    assert(telegram_apply_command("/heart", reply, sizeof(reply)));
    assert(df64_get_mode() == DF64_PICTURE && df64_get_picture() == DF64_PIC_HEART);
    assert(telegram_apply_command("/mode picture", reply, sizeof(reply)));
    assert(!telegram_apply_command("/sports", reply, sizeof(reply)));
    /* The help text fits the reply buffer whole. */
    assert(telegram_apply_command("/help", reply, sizeof(reply)));
    assert(strstr(reply, "/brightness 0..100"));
    printf("PASS: Telegram update parser and commands\n");
    return 0;
}
