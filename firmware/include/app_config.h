#ifndef NECTO_DIGIFRAME_APP_CONFIG_H
#define NECTO_DIGIFRAME_APP_CONFIG_H

/* Physical 2x2 panel placement, as seen from the FRONT of the display.
 * Panel numbers refer to the original 4-panel FT900 mapping:
 *
 *       P2 (180 degrees)    P1 (180 degrees)
 *       P4 (upright)        P3 (upright)
 *
 * Leave the single FT900 in its 4S 64x64 pattern. These options change
 * ONLY where the logical 64x64 picture is written in the FT900 RAM.
 *
 * The original FT900 slots were P4=top-left, P3=top-right,
 * P2=bottom-left, P1=bottom-right. If your actual HUB75 cable order
 * gives different panel IDs, use the geometry test to identify the slots
 * before changing the position options below.
 *
 * ROTATION is the clockwise PHYSICAL rotation of the panel, as seen
 * from the front. The software applies the inverse transform so that
 * all text and graphics remain upright. Supported: 0, 90, 180, 270.
 */
#ifndef DF64_TOP_LEFT_PANEL
#define DF64_TOP_LEFT_PANEL 2U
#endif
#ifndef DF64_TOP_RIGHT_PANEL
#define DF64_TOP_RIGHT_PANEL 1U
#endif
#ifndef DF64_BOTTOM_LEFT_PANEL
#define DF64_BOTTOM_LEFT_PANEL 4U
#endif
#ifndef DF64_BOTTOM_RIGHT_PANEL
#define DF64_BOTTOM_RIGHT_PANEL 3U
#endif

/* FT900 native memory slot occupied by each named panel (1..4).
 * Keep the identity assignments if wiring still maps P1->slot 1, etc.
 * Change only if electrical daisy-chain order changes. Slot numbers are
 * the FT900 original 4S mapping: slot 4 TL, slot 3 TR, slot 2 BL, slot 1 BR.
 * Example: if the chain is rewired in order P3, P4, P2, P1 from FT900,
 * set P3 slot=1, P4 slot=2, P2 slot=3, P1 slot=4.
 */
#ifndef DF64_P1_FT900_SLOT
#define DF64_P1_FT900_SLOT 2U
#endif
#ifndef DF64_P2_FT900_SLOT
#define DF64_P2_FT900_SLOT 1U
#endif
#ifndef DF64_P3_FT900_SLOT
#define DF64_P3_FT900_SLOT 3U
#endif
#ifndef DF64_P4_FT900_SLOT
#define DF64_P4_FT900_SLOT 4U
#endif

#ifndef DF64_P1_ROTATION
#define DF64_P1_ROTATION 180U
#endif
#ifndef DF64_P2_ROTATION
#define DF64_P2_ROTATION 180U
#endif
#ifndef DF64_P3_ROTATION
#define DF64_P3_ROTATION 0U
#endif
#ifndef DF64_P4_ROTATION
#define DF64_P4_ROTATION 0U
#endif

#if (DF64_TOP_LEFT_PANEL < 1U || DF64_TOP_LEFT_PANEL > 4U) || \
    (DF64_TOP_RIGHT_PANEL < 1U || DF64_TOP_RIGHT_PANEL > 4U) || \
    (DF64_BOTTOM_LEFT_PANEL < 1U || DF64_BOTTOM_LEFT_PANEL > 4U) || \
    (DF64_BOTTOM_RIGHT_PANEL < 1U || DF64_BOTTOM_RIGHT_PANEL > 4U)
#error "DF64 panel positions must each be a panel number 1..4"
#endif
#if (DF64_TOP_LEFT_PANEL == DF64_TOP_RIGHT_PANEL) || \
    (DF64_TOP_LEFT_PANEL == DF64_BOTTOM_LEFT_PANEL) || \
    (DF64_TOP_LEFT_PANEL == DF64_BOTTOM_RIGHT_PANEL) || \
    (DF64_TOP_RIGHT_PANEL == DF64_BOTTOM_LEFT_PANEL) || \
    (DF64_TOP_RIGHT_PANEL == DF64_BOTTOM_RIGHT_PANEL) || \
    (DF64_BOTTOM_LEFT_PANEL == DF64_BOTTOM_RIGHT_PANEL)
#error "DF64 panel positions must contain each panel exactly once"
#endif
#if (DF64_P1_FT900_SLOT < 1U || DF64_P1_FT900_SLOT > 4U) || \
    (DF64_P2_FT900_SLOT < 1U || DF64_P2_FT900_SLOT > 4U) || \
    (DF64_P3_FT900_SLOT < 1U || DF64_P3_FT900_SLOT > 4U) || \
    (DF64_P4_FT900_SLOT < 1U || DF64_P4_FT900_SLOT > 4U)
#error "DF64 FT900 slots must be 1..4"
#endif
#if (DF64_P1_FT900_SLOT == DF64_P2_FT900_SLOT) || \
    (DF64_P1_FT900_SLOT == DF64_P3_FT900_SLOT) || \
    (DF64_P1_FT900_SLOT == DF64_P4_FT900_SLOT) || \
    (DF64_P2_FT900_SLOT == DF64_P3_FT900_SLOT) || \
    (DF64_P2_FT900_SLOT == DF64_P4_FT900_SLOT) || \
    (DF64_P3_FT900_SLOT == DF64_P4_FT900_SLOT)
#error "DF64 FT900 slots must be a unique permutation of 1..4"
#endif
#if ((DF64_P1_ROTATION != 0U) && (DF64_P1_ROTATION != 90U) && (DF64_P1_ROTATION != 180U) && (DF64_P1_ROTATION != 270U)) || \
    ((DF64_P2_ROTATION != 0U) && (DF64_P2_ROTATION != 90U) && (DF64_P2_ROTATION != 180U) && (DF64_P2_ROTATION != 270U)) || \
    ((DF64_P3_ROTATION != 0U) && (DF64_P3_ROTATION != 90U) && (DF64_P3_ROTATION != 180U) && (DF64_P3_ROTATION != 270U)) || \
    ((DF64_P4_ROTATION != 0U) && (DF64_P4_ROTATION != 90U) && (DF64_P4_ROTATION != 180U) && (DF64_P4_ROTATION != 270U))
#error "DF64 panel rotation must be 0, 90, 180, or 270 degrees"
#endif

/* FT900 software brightness (not an RGB565 palette adjustment).
 * One FT900 applies the same 0..255 brightness command to all four panels.
 * The default levels are intentionally low because the LEDs are very bright.
 * Fixed daily schedule, Belgrade time: the night level from
 * DF64_NIGHT_START_MIN (21:00) and the day level from DF64_DAY_START_MIN
 * (07:00). At each of these two switches a manual brightness set from the
 * app or Telegram is cleared, so the frame is back on exactly these levels
 * every day. No valid time yet = day level.
 *
 * DF64_BRIGHTNESS_PERCENT is a global multiplier of both day/night levels.
 * 100 = unchanged, 50 = half the commanded level, 0 = off (firmware-dependent).
 * Values >100 are rejected at compile time. Use df64_set_brightness_percent()
 * to change this at runtime without editing or repainting the framebuffer.
 */
#ifndef DF64_DAY_BRIGHTNESS
#define DF64_DAY_BRIGHTNESS 4U
#endif
#ifndef DF64_NIGHT_BRIGHTNESS
#define DF64_NIGHT_BRIGHTNESS 1U
#endif
#ifndef DF64_DAY_START_MIN
#define DF64_DAY_START_MIN (7U * 60U)     /* 07:00 */
#endif
#ifndef DF64_NIGHT_START_MIN
#define DF64_NIGHT_START_MIN (21U * 60U)  /* 21:00 */
#endif
#if DF64_DAY_START_MIN >= DF64_NIGHT_START_MIN || DF64_NIGHT_START_MIN >= 1440U
#error "Need 00:00 <= DF64_DAY_START_MIN < DF64_NIGHT_START_MIN < 24:00"
#endif
#ifndef DF64_BRIGHTNESS_PERCENT
#define DF64_BRIGHTNESS_PERCENT 100U
#endif
#if DF64_BRIGHTNESS_PERCENT > 100U
#error "DF64_BRIGHTNESS_PERCENT must be 0..100"
#endif
#if DF64_DAY_BRIGHTNESS > 255U || DF64_NIGHT_BRIGHTNESS > 255U
#error "FT900 brightness must be 0..255"
#endif

/* Ambient animation of the clock scene, in milliseconds. It loops all the
 * time and follows the clock (time since boot), not the number of frames
 * sent, so it keeps its speed; if the FT900 falls behind, a step is
 * skipped rather than slowed down. Each step changes only a few LEDs:
 * the FT900 takes a few hundred pixels a second. 0 = no ambient animation.
 */
#ifndef DF64_ENABLE_AMBIENT_MOTION
#define DF64_ENABLE_AMBIENT_MOTION 1
#endif
#ifndef DF64_OWL_LOOK_MS
#define DF64_OWL_LOOK_MS 1400U        /* owl turns its head (night) */
#endif
#ifndef DF64_OWL_BLINK_EVERY_MS
#define DF64_OWL_BLINK_EVERY_MS 4200U /* one blink this often */
#endif
#ifndef DF64_OWL_BLINK_MS
#define DF64_OWL_BLINK_MS 200U        /* eyes closed this long */
#endif
#ifndef DF64_STAR_STEP_MS
#define DF64_STAR_STEP_MS 300U        /* stars twinkle one after another */
#endif
#ifndef DF64_RAIN_STEP_MS
#define DF64_RAIN_STEP_MS 140U        /* rain falls one pixel per step */
#endif
#ifndef DF64_SNOW_STEP_MS
#define DF64_SNOW_STEP_MS 300U        /* snow drifts down more slowly */
#endif
#ifndef DF64_SUN_STEP_MS
#define DF64_SUN_STEP_MS 800U         /* sun rays: straight / diagonal */
#endif
#if DF64_OWL_LOOK_MS == 0 || DF64_OWL_BLINK_EVERY_MS == 0 || \
    DF64_STAR_STEP_MS == 0 || DF64_RAIN_STEP_MS == 0 || \
    DF64_SNOW_STEP_MS == 0 || DF64_SUN_STEP_MS == 0
#error "Ambient animation periods must be nonzero"
#endif
#if DF64_OWL_BLINK_MS >= DF64_OWL_BLINK_EVERY_MS
#error "DF64_OWL_BLINK_MS must be shorter than DF64_OWL_BLINK_EVERY_MS"
#endif
#ifndef DF64_ZZZ_STEP_MS
#define DF64_ZZZ_STEP_MS 900U         /* sleeping owl: one more "z" a step */
#endif
#ifndef DF64_HEART_BEAT_MS
#define DF64_HEART_BEAT_MS 1500U      /* picture mode: one heartbeat */
#endif
#ifndef DF64_BUTTERFLY_STEP_MS
#define DF64_BUTTERFLY_STEP_MS 500U   /* picture mode: wings flap, moves on */
#endif
#ifndef DF64_METEOR_STEP_MS
#define DF64_METEOR_STEP_MS 120U      /* picture mode: shooting star */
#endif
#if DF64_ZZZ_STEP_MS == 0 || DF64_HEART_BEAT_MS < 4U || \
    DF64_BUTTERFLY_STEP_MS == 0 || DF64_METEOR_STEP_MS == 0
#error "Picture and sleep animation periods must be nonzero"
#endif

/* The owl's evening, Belgrade time: from DF64_SLEEP_START_MIN (22:00) to
 * DF64_SLEEP_END_MIN (07:00) it lies down on the branch in a nightcap and
 * snores (Zzz). The window may cross midnight. */
#ifndef DF64_SLEEP_START_MIN
#define DF64_SLEEP_START_MIN (22U * 60U)  /* 22:00 */
#endif
#ifndef DF64_SLEEP_END_MIN
#define DF64_SLEEP_END_MIN (7U * 60U)     /* 07:00 */
#endif
#if DF64_SLEEP_START_MIN >= 1440U || DF64_SLEEP_END_MIN >= 1440U
#error "DF64_SLEEP_START_MIN and DF64_SLEEP_END_MIN must be before 24:00"
#endif

/* The owl wears a scarf while it is colder than this outside, in tenths
 * of a degree Celsius (50 = 5.0 C). */
#ifndef DF64_SCARF_BELOW_X10
#define DF64_SCARF_BELOW_X10 50
#endif

/* Wi-Fi, Telegram and Firebase credentials live in secrets.h (git-ignored).
 * Network features are switched on and off in Kconfig (prj.conf). */

#endif
