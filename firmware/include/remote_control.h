/*
 * SoVa app control over Firestore.
 *
 * The app writes   digiframe/control  { mode, message, picture, brightness,
 *                                       seq }
 * the frame writes digiframe/status   { mode, message, picture, brightness,
 *                                       ackSeq,
 *                                       lastSeen (server time), ... }
 *
 * The frame signs in with its own e-mail/password account through the
 * Firebase Auth REST API and sends the ID token with each Firestore call,
 * so firestore.rules can keep everything private to the couple + the frame.
 * Everything goes through the WiFi ESP Click's HTTPS (esp_at_net.c).
 */
#ifndef SOVA_REMOTE_CONTROL_H
#define SOVA_REMOTE_CONTROL_H

#include <stdbool.h>
#include <stdint.h>
#include "digiframe64.h"

#define REMOTE_BRIGHTNESS_AUTO   (-1)
#define REMOTE_FIELD_ABSENT      (-2)

typedef struct {
    bool has_seq;
    int64_t seq;
    int mode;              /* 0..6, or REMOTE_FIELD_ABSENT */
    bool has_message;
    char message[DF64_MESSAGE_BYTES + 1U];
    int picture;           /* 0..DF64_PICTURE_COUNT-1, or ABSENT */
    int brightness;        /* 0..100, REMOTE_BRIGHTNESS_AUTO or ABSENT */
} remote_control_t;

/* Pure parsers (host tested). */
bool remote_parse_control(const char *firestore_doc_json, remote_control_t *out);
bool remote_parse_signin(const char *json, char *id_token, size_t capacity);
/* Apply a parsed control document to the display. */
void remote_apply(const remote_control_t *c);
/* Build the Firestore commit body for digiframe/status. */
bool remote_build_status(char *out, size_t capacity, const char *project_id,
                         int64_t ack_seq, int64_t uptime_s, bool safe_pacing);

/* Network side (target only). Each returns false on a failed request. */
bool remote_poll(int64_t uptime_ms);           /* true = request succeeded */
bool remote_take_applied(void);                 /* a new seq was applied */
bool remote_report_status(int64_t uptime_ms);

#endif
