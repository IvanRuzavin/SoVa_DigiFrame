/*
 * Copy this file to secrets.h (git-ignored) and fill it in.
 * Everything here ends up in the firmware image: keep built images private.
 */
#ifndef SOVA_DIGIFRAME_SECRETS_H
#define SOVA_DIGIFRAME_SECRETS_H

/* 2.4 GHz network the WiFi ESP Click joins. */
#define WIFI_SSID                "your-ssid"
#define WIFI_PASSWORD            "your-password"

/* Telegram bot (CONFIG_DIGIFRAME_TELEGRAM). Token from @BotFather; one or
 * more chat ids that may send commands, e.g. "123456789,987654321". */
#define TELEGRAM_BOT_TOKEN       "123456789:replace-me"
#define TELEGRAM_ALLOWED_CHAT_ID "111111111"

/* SoVa app control (CONFIG_DIGIFRAME_APP_CONTROL).
 * Project id and Web API key: Firebase console -> Project settings
 * (they are also in the app's google-services.json: project_id, current_key).
 * The frame account: Firebase console -> Authentication -> Add user, then put
 * the same e-mail in firestore.rules as isFrame(). */
#define FIREBASE_PROJECT_ID      "your-project-id"
#define FIREBASE_API_KEY         "AIza-replace-me"
#define FIREBASE_FRAME_EMAIL     "digiframe@example.com"
#define FIREBASE_FRAME_PASSWORD  "a-long-random-password"

#endif
