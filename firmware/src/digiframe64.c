/*
 * SoVa DigiFrame: 64x64 canvas on ONE Matrix RGB Click.
 * Four 32x32 HUB75 panels form a 2x2 daisy chain controlled by one FT900.
 * Keep the proven RDY handshake and one contiguous 5-byte SPI pixel command.
 *
 * Rendering is unchanged from the NECTO Studio build. New on Zephyr:
 * faster configurable SPI pacing with an automatic fall-back to the safe
 * Clicker 4 values, and a lock so other threads can change the screen.
 */
#include "df_platform.h"
#include "digiframe64.h"
#include "app_config.h"
#include "matrixrgb.h"
#include "utf8_text.h"
#include <string.h>
#include <stdio.h>

#define CANVAS_PIXELS (DF64_W * DF64_H)

#ifdef CONFIG_DIGIFRAME_FRAME_MS
#define DF64_FRAME_MS      CONFIG_DIGIFRAME_FRAME_MS
#define DF64_FAST_FRAME_MS CONFIG_DIGIFRAME_FAST_FRAME_MS
K_MUTEX_DEFINE(df64_state_lock);
#else
#define DF64_FRAME_MS      40U
#define DF64_FAST_FRAME_MS 120U
#endif
/* The FT900 firmware's 4-square arrangement for four 6mm 32x32 panels. */
#define PATTERN MATRIXRGB_PATTERN_4S_MAP_6MM

/* RGB565 palette: very dark violet/blue/forest surfaces contrasted with
 * bright magenta, cyan and fresh green highlights. A subdued palette is
 * important on closely spaced, high-brightness LED matrix pixels. */
#define BLACK       0x0000U
#define DEEP        0x1027U /* midnight violet */
#define SKY         0x110CU /* dark blue sky */
#define NAVY        0x196EU /* subdued ocean blue */
#define GRAY        0x8410U
#define DIM         0x318CU /* muted blue-gray */
#define WHITE       0xFFFFU
#define PINK        0xFC5DU /* bright pink */
#define PURPLE      0xA2FDU /* bright violet */
#define DARK_PURPLE 0x40ABU /* shadow violet */
#define CYAN        0x7E7FU
#define BLUE        0x349FU /* bright blue */
#define DARK_BLUE   0x096EU /* deep blue accent */
#define GREEN       0x77ECU /* bright green */
#define LEAF        0x2B69U /* forest green */
#define DARK_GREEN  0x0965U /* shadow green */
#define YELLOW      0xFFE0U
#define ORANGE      0xFC80U
#define RED         0xF980U
#define BARK        0x8B63U /* clearly visible brown branches */
#define BARK_DARK   0x5142U
#define SUNSET_GOLD 0xFD20U
#define RAIN_BLUE   0x2C5FU
#define STAR_DIM    0x630EU
/* Owl, moon and foliage tones (RGB565). */
#define OWL_BROWN   0x8AC5U
#define OWL_DARK    0x59A3U
#define OWL_TAN     0xC4ACU
#define OWL_FACE    0xEE73U
#define MOON_LIGHT  0xFFB9U
#define MOON_MID    0xC5D2U
#define MOON_SHADOW 0x2126U
#define LEAF_LIGHT  0x6DEAU
/* Scarves: cool and hot colours no owl feather comes near, so they stand
 * out even at night brightness. Each has a slightly deeper shadow tone. */
#define SCARF_AQUA      0x07FFU
#define SCARF_AQUA_DK   0x0519U
#define SCARF_ROSE      0xF810U
#define SCARF_ROSE_DK   0xB00CU
#define SCARF_YELLOW_DK 0xC5E0U
#define HEART_RED   0xF8C3U
#define HEART_DARK  0x9861U
/* Subtle sky bands; only switch palette at solar phases, not every minute. */
#define SKY_DARK    0x0806U
#define SKY_NIGHT   0x080BU
#define SKY_DAWN    0x186CU
#define SKY_MORNING 0x216FU
#define SKY_DAY     0x21B3U
#define SKY_CLOUDY  0x194DU
#define SKY_SUNSET  0x388EU

static matrixrgb_t controller;
static bool opened = false;
static uint8_t brightness_applied = 0U;
static uint8_t brightness_percent = (uint8_t)DF64_BRIGHTNESS_PERCENT;
static bool night_active = false;
static int8_t schedule_state = -1;  /* -1 unknown, 0 day, 1 night */
static uint8_t brightness_target = (uint8_t)DF64_DAY_BRIGHTNESS;

/* Scale the FT900 hardware brightness, not the RGB565 framebuffer. */
static uint8_t calculate_brightness(void)
{
    uint32_t base = night_active ? DF64_NIGHT_BRIGHTNESS : DF64_DAY_BRIGHTNESS;
    uint32_t level = (base * (uint32_t)brightness_percent + 50U) / 100U;
    if (brightness_percent != 0U && base != 0U && level == 0U) level = 1U;
    return (uint8_t)level;
}
static bool online = false;
static uint16_t desired[CANVAS_PIXELS];
static uint16_t shown[CANVAS_PIXELS];
static bool initialized = false;
static bool pending = false;
static unsigned int scan_cursor = 0U;
static uint32_t frame_number = 0U;
static uint32_t anim_now = 0U;   /* ms since boot, set by df64_render() */
static df64_mode_t current_mode = DF64_CLOCK;
static char message_text[DF64_MESSAGE_BYTES + 1U] = "HELLO FROM SOVA!";
static bool safe_pacing = false;
static unsigned int failures_since_canvas = 0U;
static df64_picture_t current_picture = DF64_PIC_HEART;

volatile uint32_t df64_pixels_sent = 0U;
volatile uint32_t df64_ready_timeouts = 0U;
volatile uint32_t df64_recovery_attempts = 0U;
volatile uint16_t df64_failed_x = 0U;
volatile uint16_t df64_failed_y = 0U;
volatile uint32_t df64_completed_canvases = 0U;

static unsigned int canvas_index(unsigned int x, unsigned int y)
{
    return y * DF64_W + x;
}

/* Positions in the intended front-facing picture, in TL/TR/BL/BR order.
 * The FT900 4S pattern still owns a single 64x64 hardware image. Its
 * *original* (pre-rearrangement) panel positions define its memory slots:
 *   slot 4=TL, slot 3=TR, slot 2=BL, slot 1=BR.
 * Panel-to-slot assignments can also be changed when HUB75 order changes.
 *
 * Mounting and rotation are completely separate from the rendering code.
 * Map logical XY -> the FT900 memory XY for the correct physical LED.
 * The inverse rotation compensates for a panel physically turned clockwise.
 */
static const uint8_t panel_at_position[4] = {
    DF64_TOP_LEFT_PANEL, DF64_TOP_RIGHT_PANEL,
    DF64_BOTTOM_LEFT_PANEL, DF64_BOTTOM_RIGHT_PANEL
};
static const uint8_t panel_ft900_slot[4] = {
    DF64_P1_FT900_SLOT, DF64_P2_FT900_SLOT,
    DF64_P3_FT900_SLOT, DF64_P4_FT900_SLOT
};
static const uint16_t panel_rotation[4] = {
    DF64_P1_ROTATION, DF64_P2_ROTATION, DF64_P3_ROTATION, DF64_P4_ROTATION
};

static void controller_xy(uint16_t logical_x, uint16_t logical_y,
                          uint16_t *ft900_x, uint16_t *ft900_y)
{
    uint8_t position = (uint8_t)((logical_x >= 32U ? 1U : 0U) +
                                 (logical_y >= 32U ? 2U : 0U));
    uint8_t panel = panel_at_position[position];
    uint8_t slot = panel_ft900_slot[panel - 1U];
    uint16_t local_x = logical_x % 32U;
    uint16_t local_y = logical_y % 32U;
    uint16_t native_x, native_y;

    switch (panel_rotation[panel - 1U]) {
        case 90U:  /* Physically 90 deg clockwise: compensate anticlockwise. */
            native_x = local_y;
            native_y = 31U - local_x;
            break;
        case 180U:
            native_x = 31U - local_x;
            native_y = 31U - local_y;
            break;
        case 270U:
            native_x = 31U - local_y;
            native_y = local_x;
            break;
        default:
            native_x = local_x;
            native_y = local_y;
            break;
    }

    /* Slot mapping follows the original 4S firmware memory arrangement. */
    *ft900_x = (uint16_t)(native_x + ((slot == 1U || slot == 3U) ? 32U : 0U));
    *ft900_y = (uint16_t)(native_y + ((slot == 1U || slot == 2U) ? 32U : 0U));
}

static void put_pixel(int x, int y, uint16_t color)
{
    if (x >= 0 && y >= 0 && x < (int)DF64_W && y < (int)DF64_H)
        desired[canvas_index((unsigned int)x, (unsigned int)y)] = color;
}
static void box_fill(int x, int y, int w, int h, uint16_t color)
{
    int yy, xx;
    for (yy = 0; yy < h; ++yy)
        for (xx = 0; xx < w; ++xx) put_pixel(x+xx, y+yy, color);
}
static void hline(int x, int y, int w, uint16_t color)
{
    box_fill(x,y,w,1,color);
}
static void outline(int x, int y, int w, int h, uint16_t color)
{
    hline(x,y,w,color); hline(x,y+h-1,w,color);
    box_fill(x,y,1,h,color); box_fill(x+w-1,y,1,h,color);
}

/* 5x7 bitmap font, shared by every UI screen; rows are 5 MSB-aligned bits.
 * Character keys avoid nonportable font pointers and dynamic allocation. */
typedef struct { char ch; uint8_t bit_rows[7]; } font_glyph_t;
static const font_glyph_t glyphs[] = {
    {' ',{0,0,0,0,0,0,0}}, {'0',{14,17,19,21,25,17,14}},
    {'1',{4,12,4,4,4,4,14}}, {'2',{14,17,1,2,4,8,31}},
    {'3',{30,1,1,14,1,1,30}}, {'4',{2,6,10,18,31,2,2}},
    {'5',{31,16,16,30,1,1,30}}, {'6',{14,16,16,30,17,17,14}},
    {'7',{31,1,2,4,8,8,8}}, {'8',{14,17,17,14,17,17,14}},
    {'9',{14,17,17,15,1,1,14}}, {'A',{14,17,17,31,17,17,17}},
    {'B',{30,17,17,30,17,17,30}}, {'C',{15,16,16,16,16,16,15}},
    {'D',{30,17,17,17,17,17,30}}, {'E',{31,16,16,30,16,16,31}},
    {'F',{31,16,16,30,16,16,16}}, {'G',{15,16,16,19,17,17,15}},
    {'H',{17,17,17,31,17,17,17}}, {'I',{14,4,4,4,4,4,14}},
    {'J',{7,2,2,2,18,18,12}}, {'K',{17,18,20,24,20,18,17}},
    {'L',{16,16,16,16,16,16,31}}, {'M',{17,27,21,21,17,17,17}},
    {'N',{17,25,21,19,17,17,17}}, {'O',{14,17,17,17,17,17,14}},
    {'P',{30,17,17,30,16,16,16}}, {'Q',{14,17,17,17,21,18,13}},
    {'R',{30,17,17,30,20,18,17}}, {'S',{15,16,16,14,1,1,30}},
    {'T',{31,4,4,4,4,4,4}}, {'U',{17,17,17,17,17,17,14}},
    {'V',{17,17,17,17,17,10,4}}, {'W',{17,17,17,21,21,21,10}},
    {'X',{17,17,10,4,10,17,17}}, {'Y',{17,17,10,4,4,4,4}},
    {'Z',{31,1,2,4,8,16,31}}, {'!',{4,4,4,4,4,0,4}},
    {'?',{14,17,1,2,4,0,4}}, {':',{0,4,4,0,4,4,0}},
    {'.',{0,0,0,0,0,12,12}}, {'-',{0,0,0,31,0,0,0}},
    {'/',{1,1,2,4,8,16,16}}, {'%',{17,18,4,8,19,17,0}},
    {'+', {0,4,4,31,4,4,0}}, {'*',{0,21,14,31,14,21,0}},
    {'=',{0,0,31,0,31,0,0}}, {'\'',{4,4,8,0,0,0,0}},
    {',',{0,0,0,0,12,4,8}}, {'(',{2,4,8,8,8,4,2}},
    {')',{8,4,2,2,2,4,8}}, {'"',{10,10,10,0,0,0,0}}
};
/* Russian capitals U+0410..U+042F in Unicode order, then U+0401 (IO). The
 * drawing code sees them as one-byte codes from FONT_RU up. */
#define FONT_RU 0x80U
static const uint8_t glyphs_ru[33][7] = {
    {14,17,17,31,17,17,17},   /* A */
    {31,16,16,30,17,17,30},   /* B */
    {30,17,17,30,17,17,30},   /* V */
    {31,16,16,16,16,16,16},   /* G */
    {6,10,10,10,10,31,17},    /* D */
    {31,16,16,30,16,16,31},   /* E */
    {21,21,21,14,21,21,21},   /* ZH */
    {14,17,1,6,1,17,14},      /* Z */
    {17,17,19,21,25,17,17},   /* I */
    {10,4,17,19,21,25,17},    /* SHORT I */
    {17,18,20,24,20,18,17},   /* K */
    {7,9,9,9,9,9,17},         /* L */
    {17,27,21,21,17,17,17},   /* M */
    {17,17,17,31,17,17,17},   /* N */
    {14,17,17,17,17,17,14},   /* O */
    {31,17,17,17,17,17,17},   /* P */
    {30,17,17,30,16,16,16},   /* R */
    {15,16,16,16,16,16,15},   /* S */
    {31,4,4,4,4,4,4},         /* T */
    {17,17,17,15,1,17,14},    /* U */
    {4,14,21,21,21,14,4},     /* F */
    {17,17,10,4,10,17,17},    /* KH */
    {18,18,18,18,18,31,1},    /* TS */
    {17,17,17,15,1,1,1},      /* CH */
    {21,21,21,21,21,21,31},   /* SH */
    {21,21,21,21,21,31,1},    /* SHCH */
    {24,8,8,14,9,9,14},       /* HARD SIGN */
    {17,17,17,25,21,21,25},   /* YERU */
    {16,16,16,30,17,17,30},   /* SOFT SIGN */
    {30,1,1,15,1,1,30},       /* E (reversed) */
    {18,21,21,29,21,21,18},   /* YU */
    {15,17,17,15,5,9,17},     /* YA */
    {10,0,31,16,30,16,31},    /* IO */
};
/* One font code per character of an upper-case UTF-8 message, so that the
 * layout can count characters. Returns the number of characters. */
static size_t font_codes(const char *utf8, char *out, size_t capacity)
{
    size_t n = 0U;
    while (*utf8 && n + 1U < capacity) {
        uint32_t cp = utf8_next(&utf8);
        if (cp >= 0x410U && cp <= 0x42FU) cp = FONT_RU + (cp - 0x410U);
        else if (cp == 0x401U) cp = FONT_RU + 32U;
        else if (cp >= 0x80U) cp = '?';
        out[n++] = (char)cp;
    }
    out[n] = '\0';
    return n;
}
static const uint8_t *font_rows(char ch)
{
    unsigned int k, code = (unsigned char)ch;
    if (code >= FONT_RU && code < FONT_RU + 33U) return glyphs_ru[code - FONT_RU];
    for (k=0; k<sizeof(glyphs)/sizeof(glyphs[0]); ++k)
        if (glyphs[k].ch == ch) return glyphs[k].bit_rows;
    return glyphs[0].bit_rows;
}
static void draw_char(char ch, int x, int y, int scale, uint16_t c)
{
    const uint8_t *bits = font_rows(ch);
    int xx, yy;
    for (yy=0; yy<7; ++yy)
        for (xx=0; xx<5; ++xx)
            if ((bits[yy] & (1U<<(4-xx))) != 0U)
                box_fill(x+xx*scale,y+yy*scale,scale,scale,c);
}
static void text_at(const char *s, int x, int y, int scale, uint16_t c)
{
    while (*s) { draw_char(*s++,x,y,scale,c); x+=scale*6; }
}
static void center_text(const char *s, int y, int scale, uint16_t c)
{
    int n = (int)strlen(s);
    text_at(s,(64 - (n*6-1)*scale)/2,y,scale,c);
}
static void clock_text(const df64_time_t *t)
{
    char tmp[16];
    if (!t || !t->valid) {
        center_text("SYNC",1,2,PINK);
        center_text("TIME",17,1,GRAY);
        return;
    }
    /* Always show Belgrade local time in 24-hour HH:MM, including 00:xx. */
    (void)snprintf(tmp,sizeof(tmp),"%02d:%02d",t->hour,t->minute);
    center_text(tmp,2,2,DARK_PURPLE); /* one-pixel depth shadow */
    center_text(tmp,1,2,PINK);
    hline(2,18,60,DARK_PURPLE);
    if (t->second >= 0 && t->second < 60) {
        int secs = t->second;
        if (secs > 0) hline(2,18,secs,PURPLE);
        put_pixel(2+secs,18,PINK);
    }
}
static void sparkle(int x, int y, uint16_t c)
{
    put_pixel(x,y,c); put_pixel(x+1,y,c); put_pixel(x-1,y,c);
    put_pixel(x,y+1,c); put_pixel(x,y-1,c);
}
/* ---- Sprite helper ---------------------------------------------------
 * Pictures are small text bitmaps: one char per pixel, '.' = transparent.
 * A palette maps each char to RGB565, so artwork is easy to read and edit. */
typedef struct { char key; uint16_t color; } pal_t;
static void sprite(const char *const *rows, int nrows, int x, int y,
                   const pal_t *pal, int npal)
{
    int r, k;
    for (r = 0; r < nrows; ++r) {
        const char *row = rows[r];
        int c;
        for (c = 0; row[c]; ++c) {
            if (row[c] == '.') continue;
            for (k = 0; k < npal; ++k)
                if (pal[k].key == row[c]) { put_pixel(x+c, y+r, pal[k].color); break; }
        }
    }
}
static uint16_t shade565(uint16_t c) { return (uint16_t)((c >> 1) & 0x7BEFU); }

/* Puffy two-tone cloud, 17x6. Base colour c, bottom rows in its half shade. */
static void sky_cloud(int x, int y, uint16_t c)
{
    static const char *const rows[] = {
        "......HHHH.......",
        "...HHHHHHHH.HHH..",
        ".HHHHHHHHHHHHHHH.",
        "HHHHHHHHHHHHHHHHH",
        "SSSSSSSSSSSSSSSSS",
        ".SSSSSSSSSSSSSSS.",
    };
    pal_t pal[2];
    pal[0].key = 'H'; pal[0].color = c;
    pal[1].key = 'S'; pal[1].color = shade565(c);
    sprite(rows, 6, x, y, pal, 2);
}
/* Round sun in a 12x12 box at (x,y): disc r=4 with orange rim; the
 * short rays alternate between straight and diagonal. */
static unsigned int anim_step(uint32_t period_ms);
static void sun_icon(int x, int y)
{
    int cx = x + 6, cy = y + 5, dx, dy;
    bool diag = (anim_step(DF64_SUN_STEP_MS) & 1U) != 0U;
    for (dy = -4; dy <= 4; ++dy)
        for (dx = -4; dx <= 4; ++dx) {
            int d = dx*dx + dy*dy;
            if (d <= 17) put_pixel(cx+dx, cy+dy, d >= 13 ? ORANGE : YELLOW);
        }
    if (!diag) {
        put_pixel(cx, cy-6, YELLOW); put_pixel(cx, cy+6, YELLOW);
        put_pixel(cx-6, cy, YELLOW); put_pixel(cx+6, cy, YELLOW);
    } else {
        put_pixel(cx-5, cy-5, ORANGE); put_pixel(cx+5, cy-5, ORANGE);
        put_pixel(cx-5, cy+5, ORANGE); put_pixel(cx+5, cy+5, ORANGE);
    }
}
/* Animation clock: which step of a `period_ms` loop it is now. Time
 * based, so the loops keep their speed however fast frames go out. */
static uint32_t anim_ms(void)
{
#if DF64_ENABLE_AMBIENT_MOTION
    return anim_now;
#else
    return 0U;
#endif
}
static unsigned int anim_step(uint32_t period_ms)
{
    return (unsigned int)(anim_ms() / period_ms);
}

/* ---- Two brown owls in love on a branch (x=0..36, awake) --------------
 * The big one on the left, a slightly smaller one (14x16) at its right
 * wing. They do everything together: one gaze and one blink drive both.
 * Head and body are separate sprites (big owl: 14x10 and 16x10) so only
 * the head moves.
 * Night: wide eyes that look left / centre / right and blink.
 * Day:   sleepy half-closed eyes with an occasional slow blink.
 * Rain:  one pink umbrella shared by both; otherwise a small heart
 *        bobs between them.
 * Cold:  knitted scarves (below DF64_SCARF_BELOW_X10), aqua and yellow
 *        for the big owl, rose and white for the small one.
 * Bedtime (DF64_SLEEP_START_MIN..DF64_SLEEP_END_MIN): both lie down on
 *        the branch in nightcaps, eyes shut, and snore "Zzz". */
static const pal_t OWL_PAL[] = {
    {'D',OWL_DARK},{'B',OWL_BROWN},{'L',OWL_TAN},{'F',OWL_FACE},{'O',ORANGE}
};
static const char *const OWL_HEAD[] = {
    ".D..........D.",
    ".DD........DD.",
    ".BDBBBBBBBBDB.",
    "BBFFFFBBFFFFBB",
    "BF....FF....FB",
    "BF....FF....FB",
    "BF....OO....FB",
    "BFFFFFOOFFFFFB",
    ".BBFFFFFFFFBB.",
    "..BBBBBBBBBB..",
};
static const char *const OWL_BODY[] = {
    "..BBBBBBBBBBBB..",
    ".DBBLLLLLLLLBBD.",
    "DDBLLBLLBLLLLBDD",
    "DDBLLLLLLLLLLBDD",
    "DDBLBLLBLLBLLBDD",
    "DDBLLLLLLLLLLBDD",
    ".DBLLBLLBLLBLBD.",
    ".DDBLLLLLLLLBDD.",
    "..DDBBBBBBBBDD..",
    "...DD.O..O.DD...",
};
static const char *const SMALL_OWL_HEAD[] = {
    ".D........D.",
    ".DDBBBBBBDD.",
    "BBFFFBBFFFBB",
    "BF...FF...FB",
    "BF...FF...FB",
    "BF...OO...FB",
    "BFFFFOOFFFFB",
    ".BBFFFFFFBB.",
    "..BBBBBBBB..",
};
static const char *const SMALL_OWL_BODY[] = {
    ".DBBLLLLLLBBD.",
    "DDBLLBLLBLLBDD",
    "DDBLLLLLLLLBDD",
    "DDBLBLLBLLLBDD",
    "DDBLLLLLLLLBDD",
    ".DBLLBLLBLLBD.",
    "..DDBBBBBBDD..",
    "...D.O..O.D...",
};
static void owl_eye(int x, int y, int look, bool night, bool closed)
{
    if (closed) { hline(x, y+1, 4, OWL_DARK); hline(x, y+2, 4, OWL_FACE); return; }
    if (night) {
        box_fill(x, y, 4, 3, YELLOW);
        box_fill(x+1+look, y, 2, 2, BLACK);       /* pupil: look = -1/0/+1 */
        put_pixel(x+1+look, y, WHITE);           /* catch-light */
    } else {
        hline(x, y, 4, OWL_BROWN);               /* heavy lid */
        hline(x, y+1, 4, YELLOW);
        box_fill(x+1, y+1, 2, 1, BLACK);
        hline(x, y+2, 4, OWL_FACE);
    }
}
/* A sitting owl, 16x20 with its top-left at (x,y+1): no branch. The head
 * turns by `look` pixels (-1/0/+1). */
static void owl_figure(int x, int y, int look, bool night, bool blink)
{
    int hx = x + 1 + look;
    sprite(OWL_BODY, 10, x, y+10, OWL_PAL, 5);
    sprite(OWL_HEAD, 10, hx, y+1, OWL_PAL, 5);
    owl_eye(hx+2, y+5, look, night, blink);
    owl_eye(hx+8, y+5, look, night, blink);
}
/* The small owl's eye is 3x3 with a pupil one pixel wide. */
static void small_owl_eye(int x, int y, int look, bool night, bool closed)
{
    if (closed) { hline(x, y+1, 3, OWL_DARK); hline(x, y+2, 3, OWL_FACE); return; }
    if (night) {
        box_fill(x, y, 3, 3, YELLOW);
        box_fill(x+1+look, y, 1, 2, BLACK);
    } else {
        hline(x, y, 3, OWL_BROWN);               /* heavy lid */
        hline(x, y+1, 3, YELLOW);
        put_pixel(x+1, y+1, BLACK);
        hline(x, y+2, 3, OWL_FACE);
    }
}
/* The small owl, 14x16. Same (x,y) convention as owl_figure: its feet are
 * on row y+19, so both owls sit on one branch with the same y. */
static void small_owl_figure(int x, int y, int look, bool night, bool blink)
{
    int hx = x + 1 + look;
    sprite(SMALL_OWL_BODY, 8, x, y+12, OWL_PAL, 5);
    sprite(SMALL_OWL_HEAD, 9, hx, y+4, OWL_PAL, 5);
    small_owl_eye(hx+2, y+7, look, night, blink);
    small_owl_eye(hx+7, y+7, look, night, blink);
}
/* The scene's branch with a twig and leaves; its top is at row y+20. Long
 * enough for both owls, awake or lying down. */
static void owl_branch(int y)
{
    box_fill(0, y+20, 60, 2, BARK);
    hline(0, y+22, 57, BARK_DARK);
    hline(56, y+19, 3, BARK); put_pixel(59, y+18, BARK);
    box_fill(59, y+16, 3, 2, LEAF); put_pixel(62, y+16, LEAF_LIGHT);
    box_fill(1, y+18, 3, 2, LEAF); put_pixel(2, y+17, LEAF_LIGHT);
}
/* Knitted scarf: a base colour with a stripe every 4 stitches. */
typedef struct { uint16_t base, base_dk, stripe, stripe_dk; } scarf_t;
static const scarf_t BIG_SCARF   = { SCARF_AQUA, SCARF_AQUA_DK, YELLOW, SCARF_YELLOW_DK };
static const scarf_t SMALL_SCARF = { SCARF_ROSE, SCARF_ROSE_DK, WHITE, MOON_MID };
static uint16_t scarf_color(const scarf_t *s, int i, bool shadow)
{
    if ((i & 3) == 2) return shadow ? s->stripe_dk : s->stripe;
    return shadow ? s->base_dk : s->base;
}
/* Wrapped round the neck of a sitting owl, `w` pixels from (x,y). */
static void scarf_wrap(const scarf_t *s, int x, int y, int w)
{
    int i;
    for (i = 0; i < w; ++i) {
        put_pixel(x+i, y, scarf_color(s, i, false));
        put_pixel(x+i, y+1, scarf_color(s, i, true));
    }
}
/* Round the neck of a lying owl: upright, `h` pixels from (x,y). */
static void scarf_collar(const scarf_t *s, int x, int y, int h)
{
    int i;
    for (i = 0; i < h; ++i) {
        put_pixel(x, y+i, scarf_color(s, i, false));
        put_pixel(x+1, y+i, scarf_color(s, i, true));
    }
}
/* The loose end, 3 px wide, hanging down `len` rows from (x,y), fringed. */
static void scarf_tail(const scarf_t *s, int x, int y, int len)
{
    int r;
    for (r = 0; r < len; ++r) {
        uint16_t c = scarf_color(s, r + 1, false);
        put_pixel(x, y+r, c); put_pixel(x+1, y+r, c);
        put_pixel(x+2, y+r, scarf_color(s, r + 1, true));
    }
    put_pixel(x, y+len, s->base); put_pixel(x+2, y+len, s->base_dk);
}
/* Both owls awake, side by side; (x,y) is the big owl's. */
static void draw_owls(int x, int y, bool night, bool umbrella, bool scarf)
{
    static const signed char gaze[6] = { 0, -1, -1, 0, 1, 1 };
    static const char *const heart[] = { "RR.RR", "RRRRR", ".RRR.", "..R.." };
    static const pal_t heart_pal[] = { {'R',HEART_RED} };
    int sx = x + 16;                              /* the small owl */
    int look = 0;
    bool blink;
    if (night) {
        /* Looks centre, left, centre, right; blinks every few seconds. */
        look = gaze[anim_step(DF64_OWL_LOOK_MS) % 6U];
        blink = (anim_ms() % DF64_OWL_BLINK_EVERY_MS) < DF64_OWL_BLINK_MS;
    } else {
        /* Sleepy by day: a slower, longer blink. */
        blink = (anim_ms() % (2U * DF64_OWL_BLINK_EVERY_MS)) <
                2U * DF64_OWL_BLINK_MS;
    }

    owl_branch(y);                                /* talons grip it */
    owl_figure(x, y, look, night, blink);
    small_owl_figure(sx, y, look, night, blink);

    if (scarf) {
        /* Wrapped round the neck, the end hanging over the belly. */
        scarf_wrap(&BIG_SCARF, x+2, y+10, 12);
        scarf_tail(&BIG_SCARF, x+9, y+12, 4);
        scarf_wrap(&SMALL_SCARF, sx+2, y+12, 10);
        scarf_tail(&SMALL_SCARF, sx+8, y+14, 3);
    }
    if (umbrella) {
        int i;
        box_fill(x+16, y-1, 1, 13, GRAY);         /* handle between them */
        /* Two-row canopy at y-3..y-2 stays below the seconds bar. */
        hline(x+3, y-3, 25, PINK);
        hline(x, y-2, 31, PINK);
        for (i = 5; i < 30; i += 5) put_pixel(x+i, y-2, PURPLE);
        put_pixel(x, y-1, PURPLE); put_pixel(x+30, y-1, PURPLE);
    } else {
        int bob = (int)(anim_step(DF64_HEART_BEAT_MS / 2U) & 1U);
        sprite(heart, 4, x+16, y-2+bob, heart_pal, 1);
    }
}
/* A "z" n x n pixels, top-left at (x,y). */
static void zee(int x, int y, int n, uint16_t c)
{
    int i;
    hline(x, y, n, c);
    hline(x, y+n-1, n, c);
    for (i = 1; i < n-1; ++i) put_pixel(x+n-1-i, y+i, c);
}
/* The big owl asleep: lying on its belly along the branch, head on the
 * left, a striped nightcap whose tip flops over to a pompom. The branch
 * top is at row y+20, like draw_owls. */
static const pal_t BIG_CAP_PAL[] = { {'C',BLUE},{'S',CYAN},{'W',MOON_LIGHT} };
static const pal_t SMALL_CAP_PAL[] = { {'C',PURPLE},{'S',PINK},{'W',MOON_LIGHT} };
static void big_owl_asleep(int x, int y, bool scarf)
{
    static const char *const body[] = {
        "....BBBBBBBBBB......",
        "..BBBBBDBBBBDBBBB...",
        ".BBBDBBBBBBBBBBBBDD.",
        "BBBBBBBBDBBBBDBBBBDD",
        "BBBBDBBBBBBBBBBBBBDD",
        "BBBLLLLLLLLLLLBBBBD.",
        "BLLLBLLBLLBLLLLBBD..",
        ".LLLLLLLLLLLLLLLD...",
        "..DDDDDDDDDDDDDD....",
    };
    static const char *const head[] = {
        ".BBBBBBBBBBBB.",
        "BBFFFFBBFFFFBB",
        "BFFFFFFFFFFFFB",
        "BFFFFFFFFFFFFB",
        "BFFFFFOOFFFFFB",
        "BBFFFFOOFFFFBB",
        ".BBFFFFFFFFBB.",
        "..BBBBBBBBBB..",
    };
    /* Placed at (x-4, y+5); the brim lies on the head's top row. */
    static const char *const cap[] = {
        "...CCCC..........",
        "..CCSCCCC........",
        ".CC..CCSCCC......",
        "WWW...CCCSCCC....",
        "WWW....CCCCSCC...",
        ".W.....CCCCCSCCC.",
        ".....CCCCCCCCSCCC",
        ".....WWWWWWWWWWWW",
    };
    int i;

    sprite(body, 9, x+8, y+11, OWL_PAL, 5);
    sprite(head, 8, x, y+12, OWL_PAL, 5);
    for (i = 0; i < 2; ++i) {                     /* eyes shut: two arcs */
        int ex = x + 2 + i*6;
        put_pixel(ex, y+14, OWL_DARK); put_pixel(ex+3, y+14, OWL_DARK);
        hline(ex+1, y+15, 2, OWL_DARK);
    }
    put_pixel(x+2, y+16, PINK); put_pixel(x+11, y+16, PINK);   /* cheeks */
    sprite(cap, 8, x-4, y+5, BIG_CAP_PAL, 3);
    if (scarf) {
        /* Round the neck between head and body, the end over the branch. */
        scarf_collar(&BIG_SCARF, x+13, y+13, 7);
        scarf_tail(&BIG_SCARF, x+15, y+18, 5);
    }
}
/* The small owl asleep in the same pose, 22 px long. */
static void small_owl_asleep(int x, int y, bool scarf)
{
    static const char *const body[] = {
        "...BBBBBBBB....",
        ".BBBBDBBBDBBB..",
        "BBDBBBBBBBBBBDD",
        "BBBBBBDBBBDBBDD",
        "BBLLLLLLLLBBBD.",
        "BLLBLLBLLLLBD..",
        ".LLLLLLLLLLD...",
        "..DDDDDDDDD....",
    };
    static const char *const head[] = {
        ".BBBBBBBBBB.",
        "BFFFFBBFFFFB",
        "BFFFFFFFFFFB",
        "BFFFFFFFFFFB",
        "BFFFFOOFFFFB",
        ".BFFFOOFFFB.",
        "..BBBBBBBB..",
    };
    /* Placed at (x-3, y+7); the brim lies on the head's top row. */
    static const char *const cap[] = {
        "...CCC........",
        ".CCSCCCC......",
        "WW..CCSCCC....",
        "WW...CCCSCCC..",
        ".....CCCCSCCC.",
        "....CCCCCCSCCC",
        "....WWWWWWWWWW",
    };
    int i;

    sprite(body, 8, x+7, y+12, OWL_PAL, 5);
    sprite(head, 7, x, y+13, OWL_PAL, 5);
    for (i = 0; i < 2; ++i) {                     /* eyes shut: two arcs */
        int ex = x + 2 + i*5;
        put_pixel(ex, y+15, OWL_DARK); put_pixel(ex+2, y+15, OWL_DARK);
        put_pixel(ex+1, y+16, OWL_DARK);
    }
    put_pixel(x+2, y+17, PINK); put_pixel(x+9, y+17, PINK);    /* cheeks */
    sprite(cap, 7, x-3, y+7, SMALL_CAP_PAL, 3);
    if (scarf) {
        scarf_collar(&SMALL_SCARF, x+11, y+14, 6);
        scarf_tail(&SMALL_SCARF, x+13, y+18, 4);
    }
}
static void draw_sleeping_owls(int x, int y, bool scarf)
{
    unsigned int z = anim_step(DF64_ZZZ_STEP_MS) % 4U;
    int sx = x + 29;                              /* the small owl */

    owl_branch(y);
    big_owl_asleep(x, y, scarf);
    small_owl_asleep(sx, y, scarf);

    /* z, zZ, zZZ, ZZ: each a step, rising up and to the right. Both snore
     * in time; the small owl's z's are smaller and stay left of the moon. */
    if (z <= 2U) { zee(x+15, y+8, 3, CYAN); zee(sx+11, y+8, 3, PINK); }
    if (z >= 1U) { zee(x+18, y+3, 4, CYAN); zee(sx+13, y+4, 3, PINK); }
    if (z >= 2U) { zee(x+22, y-2, 5, CYAN); zee(sx+14, y-1, 4, PINK); }
}
static bool owl_bedtime(const df64_time_t *t)
{
    unsigned int now;
    if (!t || !t->valid) return false;
    now = (unsigned int)(t->hour*60 + t->minute);
    if (DF64_SLEEP_START_MIN <= DF64_SLEEP_END_MIN)
        return now >= DF64_SLEEP_START_MIN && now < DF64_SLEEP_END_MIN;
    return now >= DF64_SLEEP_START_MIN || now < DF64_SLEEP_END_MIN;
}
static bool cold_outside(const weather_data_t *w)
{
    return w && w->valid && w->temperature_x10 != DATA_MISSING &&
           w->temperature_x10 < DF64_SCARF_BELOW_X10;
}

typedef enum {
    SCENE_NIGHT=0, SCENE_DAWN, SCENE_MORNING,
    SCENE_DAY, SCENE_GOLDEN, SCENE_DUSK
} scene_phase_t;
typedef enum {
    WX_CLEAR=0, WX_PARTLY, WX_OVERCAST, WX_RAIN, WX_SNOW
} sky_weather_t;

/* Local HH:MM returned by Open-Meteo daily sunrise/sunset (same local
 * timezone as the SNTP-adjusted clock). Validate both syntax and date:
 * otherwise a previous day's weather must not set today's dawn/dusk. */
static int parse_hhmm(const char *s)
{
    int h,m;
    if(!s || s[0]<'0'||s[0]>'2'||s[1]<'0'||s[1]>'9'||
       s[2]!=':'||s[3]<'0'||s[3]>'5'||s[4]<'0'||s[4]>'9'||s[5]!=0)
        return -1;
    h=(s[0]-'0')*10+s[1]-'0';m=(s[3]-'0')*10+s[4]-'0';
    return (h<24)?h*60+m:-1;
}
static bool solar_times(const df64_time_t *t,const weather_data_t *w,
                        int *rise,int *set)
{
    char date[16];
    if(!t || !t->valid || !w || !w->valid) return false;
    (void)snprintf(date,sizeof(date),"%04d-%02d-%02d",t->year,t->month,t->day);
    if(strcmp(date,w->day_date)!=0) return false;
    *rise=parse_hhmm(w->sunrise);
    *set=parse_hhmm(w->sunset);
    return *rise>=0 && *set>=0 && *set>*rise;
}
static scene_phase_t scene_phase(const df64_time_t *t,const weather_data_t *w)
{
    int rise=6*60, set=19*60, now;
    /* Until SNTP is available, use real-time API day flag if present;
     * otherwise show a cheerful daytime scene instead of invented time. */
    if(!t || !t->valid)
        return (w && w->valid && w->is_day==0)?SCENE_NIGHT:SCENE_DAY;
    (void)solar_times(t,w,&rise,&set);
    now=t->hour*60+t->minute;
    if(now<rise-30 || now>=set+35) return SCENE_NIGHT;
    if(now<rise+10) return SCENE_DAWN;
    if(now<rise+55) return SCENE_MORNING;
    if(now<set-45) return SCENE_DAY;
    if(now<set+10) return SCENE_GOLDEN;
    return SCENE_DUSK;
}
/* Brightness follows the clock, not the sun: night level from 21:00,
 * day level from 07:00. Returns -1 while the time is unknown. */
static int brightness_schedule(const df64_time_t *t)
{
    unsigned int now;
    if(!t || !t->valid) return -1;
    now=(unsigned int)(t->hour*60+t->minute);
    return (now>=DF64_NIGHT_START_MIN || now<DF64_DAY_START_MIN) ? 1 : 0;
}
static sky_weather_t sky_weather(const weather_data_t *w)
{
    int __code;
    /* Unknown weather: pleasant clear sky, no invented temperature/rain. */
    if(!w || !w->valid) return WX_CLEAR;
    __code=w->weather_code;
    if((__code>=51 && __code<=67) || (__code>=80 && __code<=82) ||
       __code==95 || __code==96 || __code==99) return WX_RAIN;
    if((__code>=71 && __code<=77) || (__code>=85 && __code<=86)) return WX_SNOW;
    if(__code==3 || __code==45 || __code==48) return WX_OVERCAST;
    if(__code==2 || (w->cloud_cover != DATA_MISSING && w->cloud_cover>=65))
        return WX_PARTLY;
    return WX_CLEAR;
}
static void background_sky(scene_phase_t phase,sky_weather_t weather)
{
    int y;
    (void)phase;
    (void)weather;
    /* User-requested minimalist scene: no colored sky bands.
     * Keep the illustration area neutral so weather objects, stars, moon,
     * sun, clouds and the owls stand out cleanly on the matrix. */
    for(y=20;y<=44;++y) hline(0,y,64,BLACK);
}
/* ---- Moon with the real phase for today's date ----------------------
 * Age in days since a known new moon (2000-01-06), synodic month 29.53 d.
 * Disc r=5; lit side computed per pixel, dark side drawn as faint
 * earthshine so the full outline stays visible. Integer maths only. */
static long days_from_civil(int y, int m, int d)
{
    long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}
static int moon_age(const df64_time_t *t)
{
    long hundredths;
    if (!t || !t->valid) return 5;                   /* pleasant crescent */
    hundredths = (days_from_civil(t->year, t->month, t->day) -
                  days_from_civil(2000, 1, 6)) * 100L + t->hour * 100L / 24L;
    hundredths %= 2953L;
    if (hundredths < 0) hundredths += 2953L;
    return (int)(hundredths / 100L);                 /* 0..29 */
}
static void moon_icon(int cx, int cy, const df64_time_t *t)
{
    static const signed char COS100[30] = {
        100,98,91,80,66,49,29,8,-13,-34,-53,-70,-83,-93,-99,
        -100,-97,-89,-77,-62,-44,-24,-3,18,38,57,73,86,95,99 };
    int age = moon_age(t), k = COS100[age], dx, dy;
    bool waxing = age < 15;
    for (dy = -5; dy <= 5; ++dy) {
        int w10 = 0, rem = (25 - dy*dy) * 100;
        while ((w10+1)*(w10+1) <= rem) ++w10;        /* half-width x10 */
        for (dx = -5; dx <= 5; ++dx) {
            int d = dx*dx + dy*dy;
            bool lit;
            if (d > 27) continue;
            lit = waxing ? (dx*1000 >= k*w10) : (-dx*1000 >= k*w10);
            if (!lit) { put_pixel(cx+dx, cy+dy, MOON_SHADOW); continue; }
            put_pixel(cx+dx, cy+dy, d >= 21 ? MOON_MID : MOON_LIGHT);
        }
    }
    /* A few craters, only where the surface is lit. */
    {
        static const signed char cr[3][2] = {{-2,-1},{1,2},{2,-2}};
        int i;
        for (i = 0; i < 3; ++i) {
            int x = cr[i][0], yy = cr[i][1], w10 = 0, rem = (25 - yy*yy) * 100;
            while ((w10+1)*(w10+1) <= rem) ++w10;
            if (waxing ? (x*1000 >= k*w10) : (-x*1000 >= k*w10))
                put_pixel(cx+x, cy+yy, MOON_MID);
        }
    }
}
/* Sunrise/sunset times move the sun in small 1-pixel increments every few
 * minutes, not on each animation tick. No API: use 06:00 and 19:00. */
static int sun_height(const df64_time_t *t,const weather_data_t *w,
                      scene_phase_t phase)
{
    int rise=360,set=1140,now;
    if(!t || !t->valid) return 22;
    (void)solar_times(t,w,&rise,&set);
    now=t->hour*60+t->minute;
    if(phase==SCENE_DAWN) return 34-(now-(rise-30))*9/40;
    if(phase==SCENE_MORNING) return 25-(now-(rise+10))*4/45;
    if(phase==SCENE_GOLDEN) return 21+(now-(set-45))*12/55;
    return 21;
}
static void twinkling_stars(void)
{
    static const signed char st[7][2] = {
        {39,22},{42,30},{48,36},{59,36},{39,38},{62,21},{47,24} };
    unsigned int beat = anim_step(DF64_STAR_STEP_MS), i;
    /* Each star brightens once per 8 steps, the stars out of step with
     * each other, so some star is always twinkling. */
    for (i = 0; i < 7U; ++i) {
        unsigned int p = (beat + i * 5U) % 8U;
        uint16_t c = p == 0U ? WHITE : (p == 1U || p == 7U) ? STAR_DIM :
                     ((i & 1U) ? STAR_DIM : GRAY);
        put_pixel(st[i][0], st[i][1], c);
    }
    /* One star at a time flashes a small cross, two steps each. */
    {
        unsigned int j = (beat / 2U) % 7U;
        int x = st[j][0], y = st[j][1];
        put_pixel(x-1, y, STAR_DIM); put_pixel(x+1, y, STAR_DIM);
        put_pixel(x, y-1, STAR_DIM); put_pixel(x, y+1, STAR_DIM);
    }
}
static void rain_drops(bool snow)
{
    unsigned int i, beat = anim_step(snow ? DF64_SNOW_STEP_MS : DF64_RAIN_STEP_MS);
    /* Every drop falls one pixel per step through a 13-pixel band and
     * starts again at the top; snowflakes also sway left and right. */
    for (i = 0; i < 7U; ++i) {
        int x = 38 + (int)i * 4;
        int y = 30 + (int)((i*5U + beat) % 13U);
        if (snow) {
            put_pixel(x + (int)(((beat / 2U) + i) & 1U), y, WHITE);
        } else {
            put_pixel(x, y, RAIN_BLUE);           /* short slanted streak */
            put_pixel(x-1, y+1, DARK_BLUE);
        }
    }
}
static void scene(const df64_time_t *t,const weather_data_t *w)
{
    scene_phase_t phase=scene_phase(t,w);
    sky_weather_t weather=sky_weather(w);
    bool night=(phase==SCENE_NIGHT || phase==SCENE_DUSK);
    bool wet=(weather==WX_RAIN || weather==WX_SNOW);
    background_sky(phase,weather);
    /* The owls own x<=36; the sky is drawn first, to the right of them. */
    if(night) {
        twinkling_stars();
        moon_icon(56,27,t);
        if(weather==WX_OVERCAST || wet) sky_cloud(44,31,DARK_PURPLE);
    } else if(weather==WX_CLEAR) {
        sun_icon(51,sun_height(t,w,phase));
        sky_cloud(37,29,GRAY);
    } else if(weather==WX_PARTLY) {
        sun_icon(51,sun_height(t,w,phase));
        sky_cloud(40,32,GRAY);
    } else {
        sky_cloud(46,21,GRAY);
        sky_cloud(38,27,wet ? DIM : GRAY);
    }
    if(wet) rain_drops(weather==WX_SNOW);
    if(owl_bedtime(t)) draw_sleeping_owls(4,22,cold_outside(w));
    else draw_owls(6,22,night,!night && weather==WX_RAIN,cold_outside(w));
}
/* Bottom-right 17x16 corner (x=47..63, y=48..63): 3-letter month on top,
 * US AQI value below it, both right-aligned. 3 glyphs = 17 px wide. */
static uint16_t aqi_color(int aqi)
{
    return aqi <= 50 ? GREEN : aqi <= 100 ? YELLOW : aqi <= 150 ? ORANGE : RED;
}
static void right_text(const char *s, int y, uint16_t c)
{
    int n = (int)strlen(s);
    text_at(s, 64 - (n*6-1), y, 1, c);
}
static void footer(const df64_time_t *t, const weather_data_t *w,
                   const air_data_t *a, bool wifi)
{
    static const char *DOW[7] = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
    static const char *MON[12] = {"JAN","FEB","MAR","APR","MAY","JUN",
                                  "JUL","AUG","SEP","OCT","NOV","DEC"};
    char tmp[20];
    int temp;
    hline(0,46,64,DARK_BLUE);
    if (t && t->valid && t->weekday>=0 && t->weekday<7) {
        (void)snprintf(tmp,sizeof(tmp),"%s %02d",DOW[t->weekday],t->day);
        text_at(tmp,1,48,1,CYAN);
    } else text_at("BELGRADE",1,48,1,CYAN);
    if (w && w->valid && w->temperature_x10 != DATA_MISSING) {
        temp = w->temperature_x10;
        temp = temp < 0 ? -((-temp+5)/10) : (temp+5)/10;
        (void)snprintf(tmp,sizeof(tmp),"%dC",temp);
        text_at(tmp,1,57,1,ORANGE);
    } else {
        text_at("--C",1,57,1,GRAY);
    }
    if (t && t->valid && t->month>=1 && t->month<=12)
        right_text(MON[t->month-1],48,CYAN);
    else right_text("---",48,GRAY);
    /* "AQI" label + value, right-aligned on the temperature row. A 2 px gap
     * (not a full space) keeps "AQI 153" clear of temperatures like "-12C". */
    {
        bool aqi_ok = a && a->valid && a->us_aqi>=0 && a->us_aqi<1000;
        int vx;
        if (aqi_ok) (void)snprintf(tmp,sizeof(tmp),"%d",a->us_aqi);
        else (void)snprintf(tmp,sizeof(tmp),"--");
        vx = 64 - ((int)strlen(tmp)*6-1);
        text_at("AQI", vx - 2 - 17, 57, 1, GRAY);
        text_at(tmp, vx, 57, 1, aqi_ok ? aqi_color(a->us_aqi) : GRAY);
    }
    put_pixel(63,0,wifi ? GREEN : RED);
}
static void weather_symbol(int x, int y, int __code, bool valid)
{
    if (!valid) { sun_icon(x,y); sky_cloud(x+7,y+5,GRAY); return; }
    if (__code == 0) sun_icon(x+4,y);
    else if (__code >= 95) {sky_cloud(x,y,GRAY); sparkle(x+6,y+14,YELLOW);}
    else if (__code >= 51) {sky_cloud(x,y,GRAY); put_pixel(x+3,y+11,BLUE); put_pixel(x+8,y+14,BLUE); put_pixel(x+14,y+11,BLUE);}
    else {sun_icon(x,y); sky_cloud(x+6,y+5,GRAY);}
}
static void weather_screen(const weather_data_t *w, bool wifi)
{
    char tmp[20];
    bool valid = w && w->valid && w->temperature_x10 != DATA_MISSING;
    center_text("WEATHER",3,1,CYAN);
    hline(5,13,54,NAVY);
    weather_symbol(21,20,valid ? w->weather_code : -1,valid);
    if (valid) {
        int v=w->temperature_x10;
        v= v < 0 ? -((-v+5)/10) : (v+5)/10;
        (void)snprintf(tmp,sizeof(tmp),"%dC",v);
        center_text(tmp,40,2,WHITE);
    } else {
        center_text("NO DATA",40,1,ORANGE);
        center_text("UPDATE ESP",51,1,GRAY);
    }
    put_pixel(63,0,wifi ? GREEN : RED);
}
static void air_screen(const air_data_t *air, bool wifi)
{
    bool valid = air && air->valid && air->us_aqi >= 0;
    uint16_t c = !valid ? DIM : air->us_aqi <= 50 ? GREEN : air->us_aqi <= 100 ? YELLOW : RED;
    int i;
    char tmp[20];
    center_text("AIR QUALITY",3,1,CYAN);
    hline(5,13,54,NAVY);
    for (i=0;i<5;++i) box_fill(9+i*10,38-(i+1)*4,7,(i+1)*4,valid ? c : DIM);
    if (valid) {
        (void)snprintf(tmp,sizeof(tmp),"AQI %d",air->us_aqi);
        center_text(tmp,46,1,c);
    } else {
        center_text("AQI N/A",46,1,ORANGE);
        center_text("NO SENSOR",56,1,GRAY);
    }
    put_pixel(63,0,wifi ? GREEN : RED);
}
/* ---- Message: the whole frame, word-wrapped, as big as it fits -------
 * Letters are the 5x7 font scaled by sx across and sy down. The widest
 * sx whose word wrap fits wins; sy then stretches the lines to fill the
 * height (at most 2 x sx, so the letters stay readable). Words are only
 * split at the smallest size. The lines are spread evenly from top to
 * bottom, each in its own colour. Static: no pixel traffic once drawn. */
typedef struct { uint8_t start, len; } msg_line_t;
#define MSG_MAX_LINES 8
static int wrap_message(const char *s, int cols, int max_lines, bool split,
                        msg_line_t *out)
{
    int n = 0, i = 0, len = (int)strlen(s);
    while (i < len) {
        int start, end, brk = -1, l;
        while (i < len && s[i] == ' ') ++i;
        if (i >= len) break;
        if (n == max_lines) return -1;
        start = end = i;
        while (end < len && end - start < cols) {
            if (s[end] == ' ') brk = end;
            ++end;
        }
        if (end < len && s[end] != ' ') {           /* stopped inside a word */
            if (brk > start) end = brk;
            else if (!split) return -1;
        }
        l = end - start;
        while (l > 0 && s[start + l - 1] == ' ') --l;
        out[n].start = (uint8_t)start;
        out[n].len = (uint8_t)l;
        ++n;
        i = end;
    }
    return n;
}
static void draw_char_xy(char ch, int x, int y, int sx, int sy, uint16_t c)
{
    const uint8_t *bits = font_rows(ch);
    int xx, yy;
    for (yy=0; yy<7; ++yy)
        for (xx=0; xx<5; ++xx)
            if ((bits[yy] & (1U<<(4-xx))) != 0U)
                box_fill(x+xx*sx, y+yy*sy, sx, sy, c);
}
static void message_screen(void)
{
    static const uint16_t colors[] = {
        PINK, CYAN, YELLOW, GREEN, ORANGE, PURPLE, BLUE, WHITE
    };
    msg_line_t lines[MSG_MAX_LINES];
    char text[DF64_MESSAGE_MAX + 1U];
    int sx, sy = 1, n = -1, i, free_rows;

    (void)font_codes(message_text, text, sizeof(text));

    for (sx = 4; sx >= 1 && n < 0; --sx) {
        int cols = (64 + sx) / (6 * sx);
        int rows = (64 + sx) / (8 * sx);           /* at sy == sx */
        if (rows > MSG_MAX_LINES) rows = MSG_MAX_LINES;
        n = wrap_message(text, cols, rows, sx == 1, lines);
        if (n >= 0) {
            int sy_max = 2 * sx;
            sy = n > 0 ? 64 / (8 * n - 1) : 1;      /* n lines, gaps of sy */
            if (sy > sy_max) sy = sy_max;
            if (sy < sx) sy = sx;
            break;
        }
    }
    if (n <= 0) return;                           /* nothing to show */
    free_rows = 64 - n * 7 * sy;
    for (i = 0; i < n; ++i) {
        int w = lines[i].len * 6 * sx - sx;
        int x = (64 - w) / 2;
        int y = free_rows * (i + 1) / (n + 1) + i * 7 * sy;
        uint16_t c = colors[i % (int)(sizeof(colors) / sizeof(colors[0]))];
        int k;
        for (k = 0; k < lines[i].len; ++k) {
            char ch = text[lines[i].start + k];
            if (sx >= 2)                          /* one-pixel depth shadow */
                draw_char_xy(ch, x + k*6*sx + 1, y + 1, sx, sy, shade565(c));
            draw_char_xy(ch, x + k*6*sx, y, sx, sy, c);
        }
    }
}
static void celebration_screen(void)
{
    unsigned int i;
    center_text("HAPPY",5,1,PINK);
    center_text("BIRTHDAY!",17,1,YELLOW);
    for (i=0U; i<11U;++i) {
        int x=(int)((i*17U + frame_number*3U)%64U);
        int y=31 + (int)((i*11U+frame_number)%32U);
        sparkle(x,y,(i%3U)==0U ? YELLOW : (i%3U)==1U ? PINK : CYAN);
    }
    center_text("CELEBRATE",54,1,GREEN);
}
/* ---- Picture mode ----------------------------------------------------
 * Full-frame pictures. Each animates only a few LEDs per step (the FT900
 * takes a few hundred pixels a second); the heartbeat moves the heart's
 * outline by one pixel. */

/* Heart curve (x^2+y^2-1)^3 - x^2*y^3 <= 0, in half-pixel units so it is
 * symmetric about the frame's centre column. (X,Y): doubled offsets from
 * the centre, Y up; s2 = doubled size. */
static bool in_heart(int X, int Y, int s2)
{
    int64_t x2 = (int64_t)X*X, y = Y, a = x2 + y*y - (int64_t)s2*s2;
    return a*a*a - x2*y*y*y*s2 <= 0;
}
/* Heart of size s centred on column 31.5, the top of its lobes near
 * row cy - 1.25 s, its point at row cy + s. With grow > 0 a ring that
 * many pixels wide is added round it, shaded the same way, so a beat
 * changes only the ring's LEDs. */
static void heart_shape(int cy, int s, int grow, uint16_t fill, uint16_t rim)
{
    int x, y, big = s + grow;
    for (y = cy - (5*big)/4 - 1; y <= cy + big + 1; ++y)
        for (x = 31 - (6*big)/5; x <= 32 + (6*big)/5; ++x) {
            int X = 2*x - 63, Y = 2*(cy - y), size;
            if (in_heart(X, Y, 2*s)) size = s;
            else if (grow > 0 && in_heart(X, Y, 2*big)) size = big;
            else continue;
            /* The lower-right edge in the darker shade gives it depth. */
            put_pixel(x, y, in_heart(X + 4, Y + 4, 2*size) ? fill : rim);
        }
}
static void twinkle_set(const signed char (*pts)[2], unsigned int n,
                        unsigned int beat)
{
    unsigned int i;
    for (i = 0; i < n; ++i) {
        unsigned int p = (beat + i * 3U) % 6U;
        int x = pts[i][0], y = pts[i][1];
        if (p == 0U) sparkle(x, y, (i % 3U) == 0U ? YELLOW : (i % 3U) == 1U ? PINK : CYAN);
        else if (p == 1U || p == 5U) put_pixel(x, y, STAR_DIM);
        else put_pixel(x, y, (i & 1U) ? GRAY : STAR_DIM);
    }
}
static void heart_picture(void)
{
    static const signed char sp[6][2] = {
        {5,6},{58,5},{3,30},{60,34},{8,57},{55,58} };
    /* One beat: swells for the first quarter, then rests. */
    bool big = anim_ms() % DF64_HEART_BEAT_MS < DF64_HEART_BEAT_MS / 4U;
    heart_shape(34, 22, big ? 1 : 0, HEART_RED, HEART_DARK);
    /* Shine on the left lobe. */
    put_pixel(15, 26, PINK); put_pixel(15, 25, PINK); put_pixel(16, 24, PINK);
    put_pixel(17, 23, WHITE); put_pixel(18, 22, WHITE); put_pixel(19, 22, PINK);
    twinkle_set(sp, 6U, anim_step(DF64_STAR_STEP_MS));
}
static void small_heart(int x, int y)
{
    static const char *const rows[] = {
        ".RR.RR.",
        "RWRRRRR",
        "RRRRRRR",
        ".RRRRR.",
        "..RRR..",
        "...R...",
    };
    static const pal_t pal[] = { {'R',HEART_RED},{'W',WHITE} };
    sprite(rows, 6, x, y, pal, 2);
}
static void owls_picture(const df64_time_t *t)
{
    static const signed char sp[5][2] = { {24,4},{40,8},{58,4},{50,22},{4,24} };
    static const char *const bow[] = { "PP.PP", ".PKP.", "PP.PP" };
    static const pal_t bow_pal[] = { {'P',PINK},{'K',PURPLE} };
    uint32_t ms = anim_ms();
    bool blink_l = ms % DF64_OWL_BLINK_EVERY_MS < DF64_OWL_BLINK_MS;
    bool blink_r = (ms + DF64_OWL_BLINK_EVERY_MS / 2U) % DF64_OWL_BLINK_EVERY_MS <
                   DF64_OWL_BLINK_MS;
    int bob = (int)(anim_step(DF64_HEART_BEAT_MS / 2U) & 1U);
    int x;

    moon_icon(9, 9, t);
    twinkle_set(sp, 5U, anim_step(DF64_STAR_STEP_MS));
    /* The branch across the frame, leaves at both ends. */
    box_fill(0, 46, 64, 2, BARK);
    hline(0, 48, 64, BARK_DARK);
    for (x = 3; x < 64; x += 19) { put_pixel(x, 49, BARK_DARK); put_pixel(x+1, 50, BARK_DARK); }
    box_fill(1, 44, 3, 2, LEAF); put_pixel(2, 43, LEAF_LIGHT);
    box_fill(59, 44, 3, 2, LEAF); put_pixel(61, 43, LEAF_LIGHT);
    hline(56, 49, 3, BARK); box_fill(57, 50, 3, 2, LEAF); put_pixel(60, 51, LEAF_LIGHT);
    /* She (with a bow) looks right, he looks left: at each other. */
    owl_figure(12, 26, 1, true, blink_l);
    sprite(bow, 3, 23, 25, bow_pal, 2);
    owl_figure(36, 26, -1, true, blink_r);
    small_heart(29, 14 + bob);
}
/* Two-tone flower: petals within radius ~4.5 alternate colours by octant
 * (a pinwheel look), a round centre of radius ~2. */
static void flower(int cx, int cy, uint16_t p1, uint16_t p2, uint16_t mid)
{
    int dx, dy;
    for (dy = -4; dy <= 4; ++dy)
        for (dx = -4; dx <= 4; ++dx) {
            int d = dx*dx + dy*dy, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            unsigned int oct;
            if (d > 20) continue;
            if (d <= 3) { put_pixel(cx+dx, cy+dy, d == 0 ? YELLOW : mid); continue; }
            oct = (unsigned int)((dx < 0) * 4 + (dy < 0) * 2 + (ax > ay));
            put_pixel(cx+dx, cy+dy, ((oct ^ (oct >> 1)) & 1U) ? p1 : p2);
        }
}
static void stem(int x, int top, int leaf_y, int leaf_dir)
{
    box_fill(x, top, 1, 58 - top, LEAF);
    put_pixel(x + leaf_dir, leaf_y, GREEN);
    put_pixel(x + 2*leaf_dir, leaf_y, LEAF_LIGHT);
    put_pixel(x + 2*leaf_dir, leaf_y - 1, LEAF_LIGHT);
    put_pixel(x + 3*leaf_dir, leaf_y - 1, GREEN);
}
static void flowers_picture(void)
{
    /* The butterfly's loop over the flowers: x, y per step. */
    static const signed char path[12][2] = {
        {6,18},{11,14},{17,12},{23,14},{26,9},{32,7},
        {38,10},{42,15},{37,19},{30,17},{22,20},{14,22} };
    static const char *const wings_open[] = { "YY.YY", "YYDYY", ".O.O." };
    static const char *const wings_up[]   = { ".Y.Y.", ".YDY.", "..D.." };
    static const pal_t bpal[] = { {'Y',YELLOW},{'O',ORANGE},{'D',OWL_DARK} };
    unsigned int step = anim_step(DF64_BUTTERFLY_STEP_MS);
    int x;

    sun_icon(49, 2);
    /* Grass with blades. */
    box_fill(0, 58, 64, 6, DARK_GREEN);
    for (x = 0; x < 64; x += 3) {
        put_pixel(x, 57, LEAF); put_pixel(x + 1, 58, LEAF);
        if ((x % 9) == 0) put_pixel(x, 56, LEAF);
    }
    stem(13, 37, 47, 1);   flower(13, 33, PINK, PURPLE, ORANGE);
    stem(32, 28, 42, -1);  flower(32, 24, MOON_LIGHT, MOON_MID, ORANGE);
    stem(51, 40, 50, -1);  flower(51, 36, CYAN, BLUE, YELLOW);
    put_pixel(22, 52, PINK); put_pixel(42, 54, YELLOW); put_pixel(5, 53, CYAN);
    {
        unsigned int i = step % 12U;
        sprite((step & 1U) ? wings_up : wings_open, 3,
               path[i][0], path[i][1], bpal, 3);
    }
}
static void rainbow_picture(void)
{
    static const uint16_t bands[6] = { RED, ORANGE, YELLOW, GREEN, BLUE, PURPLE };
    static const signed char sp[5][2] = { {6,6},{57,8},{32,3},{14,26},{50,27} };
    int x, y;
    /* Arcs 3 px thick round (31.5, 52), outer radius 30. */
    for (y = 20; y <= 52; ++y)
        for (x = 0; x < 64; ++x) {
            int X = 2*x - 63, Y = 2*(52 - y), d = X*X + Y*Y, k;
            for (k = 0; k < 6; ++k) {
                int ro = 2*(30 - 3*k), ri = ro - 6;
                if (d <= ro*ro && d > ri*ri) { put_pixel(x, y, bands[k]); break; }
            }
        }
    sky_cloud(0, 46, WHITE);  sky_cloud(7, 50, WHITE);
    sky_cloud(47, 46, WHITE); sky_cloud(40, 50, WHITE);
    twinkle_set(sp, 5U, anim_step(DF64_STAR_STEP_MS));
}
static void stars_picture(const df64_time_t *t)
{
    static const signed char st[16][2] = {
        {4,5},{15,10},{27,4},{36,13},{59,30},{9,22},{22,25},{46,4},
        {33,30},{55,40},{3,38},{17,36},{42,24},{28,42},{61,6},{12,46} };
    unsigned int beat = anim_step(DF64_STAR_STEP_MS), i;
    int x, y;
    for (i = 0; i < 16U; ++i) {
        unsigned int p = (beat + i * 5U) % 8U;
        put_pixel(st[i][0], st[i][1], p == 0U ? WHITE :
                  (p == 1U || p == 7U) ? STAR_DIM : ((i & 1U) ? STAR_DIM : GRAY));
    }
    {   /* One star at a time flashes a cross. */
        unsigned int j = (beat / 2U) % 16U;
        sparkle(st[j][0], st[j][1], STAR_DIM);
        put_pixel(st[j][0], st[j][1], WHITE);
    }
    moon_icon(50, 14, t);
    /* A shooting star: 12 steps across the sky in every 40. */
    {
        unsigned int k = anim_step(DF64_METEOR_STEP_MS) % 40U;
        if (k < 12U) {
            int hx = 6 + (int)k * 3, hy = 6 + (int)k;
            put_pixel(hx, hy, WHITE);
            put_pixel(hx - 1, hy, MOON_LIGHT);
            put_pixel(hx - 3, hy - 1, GRAY);
            put_pixel(hx - 5, hy - 2, STAR_DIM);
            put_pixel(hx - 7, hy - 2, STAR_DIM);
        }
    }
    /* Two hills, the far one in blue, and a small house with a lit window. */
    for (y = 44; y < 64; ++y)
        for (x = 0; x < 64; ++x) {
            int a = (x - 46)*(x - 46) + (y - 78)*(y - 78);
            int b = (x - 12)*(x - 12) + (y - 74)*(y - 74);
            if (b <= 26*26) put_pixel(x, y, y < 50 ? LEAF : DARK_GREEN);
            else if (a <= 30*30) put_pixel(x, y, y < 52 ? DARK_BLUE : NAVY);
        }
    box_fill(16, 44, 9, 6, BARK_DARK);
    for (i = 0; i < 4U; ++i) hline(15 + (int)i, 43 - (int)i, 11 - 2*(int)i, RED);
    box_fill(18, 46, 2, 2, YELLOW);
    box_fill(22, 46, 2, 4, BARK);
}
static void picture_screen(const df64_time_t *t)
{
    switch (current_picture) {
        case DF64_PIC_OWLS: owls_picture(t); break;
        case DF64_PIC_FLOWERS: flowers_picture(); break;
        case DF64_PIC_RAINBOW: rainbow_picture(); break;
        case DF64_PIC_STARS: stars_picture(t); break;
        default: heart_picture(); break;
    }
}
static void geometry_screen(void)
{
    unsigned int i;
    static const char *const labels[4] = {"P1", "P2", "P3", "P4"};
    for (i=0;i<4U;++i) {
        int x=(i&1U) ? 32 : 0;
        int y=(i&2U) ? 32 : 0;
        unsigned int panel = panel_at_position[i];
        outline(x,y,32,32,(i==0U)?CYAN:(i==1U)?GREEN:(i==2U)?PINK:YELLOW);
        text_at(labels[panel-1U],x+7,y+11,1,WHITE);
        /* The corner marker should physically appear at the TOP LEFT of
         * every panel, including the upside-down ones. */
        box_fill(x+3,y+3,5,3,WHITE);
        box_fill(x+3,y+6,2,4,WHITE);
    }
    /* These cross at every 32x32 module boundary, testing both axes. */
    hline(0,32,64,DIM);box_fill(32,0,1,64,DIM);
}

/* One FT900 framebuffer covers the 64x64 hardware address space.
 * The software chooses panel slots and compensates for physical rotations. */
static bool start_controller(void)
{
    matrixrgb_t *ctx = &controller;
    if (!opened) return false;
    matrixrgb_device_reset(ctx);
    df_sleep_ms(200U);
    ctx->communication_error = 0U;
    matrixrgb_pattern_settings(ctx, PATTERN, 1000U);
    /* Catch wrong firmware/pattern support before writing out-of-range XY. */
    if (ctx->communication_error ||
        ctx->device_pixel.pixel_width != DF64_W ||
        ctx->device_pixel.pixel_height != DF64_H) goto failed;
    matrixrgb_set_power(ctx, 1U);
    if (ctx->communication_error) goto failed;
    df_sleep_ms(1000U);
    matrixrgb_set_brightness(ctx, brightness_target);
    if (ctx->communication_error) goto failed;
    brightness_applied = brightness_target;
    matrixrgb_fill_screen(ctx, BLACK);
    if (ctx->communication_error) goto failed;
    /* FT900 RAM has been cleared; invalidate all cached host pixels. */
    memset(shown, 0, sizeof(shown));
    online = true;
    df64_ready_timeouts = ctx->ready_timeout_count;
    return true;
failed:
    online = false;
    df64_ready_timeouts = ctx->ready_timeout_count;
    return false;
}

bool df64_init(void)
{
    matrixrgb_cfg_t cfg;
    memset(desired, 0, sizeof(desired));
    memset(shown, 0, sizeof(shown));
    opened = false;
    online = false;
    initialized = true;
    night_active = false;
    schedule_state = -1;
    brightness_percent = (uint8_t)DF64_BRIGHTNESS_PERCENT;
    brightness_target = calculate_brightness();
    pending = false;
    scan_cursor = 0U;
    df64_pixels_sent = 0U;
    df64_ready_timeouts = 0U;
    df64_recovery_attempts = 0U;
    df64_failed_x = 0U;
    df64_failed_y = 0U;

    safe_pacing = false;
    failures_since_canvas = 0U;
    matrixrgb_cfg_setup(&cfg);
    cfg.spi_speed = DF_FAST_SPI_HZ;
    cfg.pixel_gap_us = DF_FAST_GAP_US;
    if (matrixrgb_init(&controller, &cfg) != MATRIXRGB_OK) return false;
    opened = true;
    return start_controller();
}
void df64_set_brightness_percent(uint8_t percent)
{
    df_lock();
    brightness_percent = percent > 100U ? 100U : percent;
    brightness_target = calculate_brightness();
    df_unlock();
}
uint8_t df64_get_brightness_percent(void) { return brightness_percent; }
uint8_t df64_get_brightness_level(void) { return brightness_target; }

void df64_set_mode(df64_mode_t mode)
{
    df_lock();
    if ((unsigned int)mode <= (unsigned int)DF64_GEOMETRY) current_mode=mode;
    df_unlock();
}
df64_mode_t df64_get_mode(void)
{
    df64_mode_t mode;
    df_lock();
    mode = current_mode;
    df_unlock();
    return mode;
}
void df64_set_message(const char *s)
{
    if (!s) return;
    df_lock();
    message_clean(message_text, sizeof(message_text), DF64_MESSAGE_MAX, s);
    message_upper(message_text);
    df_unlock();
}
void df64_get_message(char *out, size_t capacity)
{
    if (!out || !capacity) return;
    df_lock();
    (void)snprintf(out, capacity, "%s", message_text);
    df_unlock();
}
void df64_set_picture(df64_picture_t picture)
{
    df_lock();
    if ((unsigned int)picture < (unsigned int)DF64_PICTURE_COUNT)
        current_picture = picture;
    df_unlock();
}
df64_picture_t df64_get_picture(void)
{
    df64_picture_t picture;
    df_lock();
    picture = current_picture;
    df_unlock();
    return picture;
}
uint32_t df64_frame_period_ms(void)
{
    return df64_get_mode() == DF64_CELEBRATION ? DF64_FAST_FRAME_MS : DF64_FRAME_MS;
}
bool df64_safe_pacing(void) { return safe_pacing; }
bool df64_render(const df64_time_t *t,const weather_data_t *w,
                 const air_data_t *a,bool wifi)
{
    if (!initialized || pending) return false;
    df_lock();
    anim_now = t ? t->anim_ms : 0U;
    memset(desired,0,sizeof(desired));
    {
        int sched = brightness_schedule(t);
        /* At 21:00 and 07:00 drop any manual brightness, so the schedule
         * levels apply exactly. The first valid time after boot only sets
         * the state. */
        if (sched >= 0 && schedule_state >= 0 && sched != schedule_state)
            brightness_percent = (uint8_t)DF64_BRIGHTNESS_PERCENT;
        if (sched >= 0) schedule_state = (int8_t)sched;
        night_active = (sched == 1);
    }
    brightness_target = calculate_brightness();
    switch(current_mode) {
        case DF64_WEATHER: weather_screen(w,wifi); break;
        case DF64_AIR: air_screen(a,wifi); break;
        case DF64_MESSAGE: message_screen(); break;
        case DF64_CELEBRATION: celebration_screen(); break;
        case DF64_PICTURE: picture_screen(t); break;
        case DF64_GEOMETRY: geometry_screen(); break;
        default: clock_text(t);scene(t,w);footer(t,w,a,wifi);break;
    }
    ++frame_number;
    pending=true;
    scan_cursor=0U;
    df_unlock();
    return true;
}
void df64_service(uint16_t max_pixels)
{
    uint16_t wrote = 0U;
    /* Brightness applies to the complete chain with a single command. */
    if (opened && online && brightness_applied != brightness_target) {
        controller.communication_error = 0U;
        matrixrgb_set_brightness(&controller, brightness_target);
        if (controller.communication_error) {
            online = false;
            df64_ready_timeouts = controller.ready_timeout_count;
            return;
        }
        brightness_applied = brightness_target;
    }
    if (!pending || !opened) return;
    while (scan_cursor < CANVAS_PIXELS && wrote < max_pixels) {
        unsigned int idx = scan_cursor;
        uint16_t x = (uint16_t)(idx % DF64_W);
        uint16_t y = (uint16_t)(idx / DF64_W);
        uint16_t hw_x, hw_y;
        uint16_t value = desired[idx];
        if (!online) {
            ++df64_recovery_attempts;
            /* Repeated timeouts at the fast pacing: drop to the values
             * that were proven on the Clicker 4 and stay there. */
            if (DF_AUTO_SAFE && !safe_pacing && ++failures_since_canvas >= 3U) {
                safe_pacing = true;
                matrixrgb_set_pacing(&controller, DF_SAFE_SPI_HZ, DF_SAFE_GAP_US);
            }
            /* Never hammer an unresponsive FT900 indefinitely in this pass. */
            if (!start_controller()) return;
            /* Reset erased the entire 64x64 hardware screen; resend it. */
            scan_cursor = 0U;
            continue;
        }
        if (shown[idx] != value) {
            /* Cache is indexed by logical XY; only the FT900 send XY
             * changes. Thus dirty tracking and recovery work as before. */
            controller_xy(x, y, &hw_x, &hw_y);
            if (matrixrgb_write_pixel(&controller, hw_x, hw_y, value) != MATRIXRGB_OK) {
                online = false;
                df64_failed_x = x;
                df64_failed_y = y;
                df64_ready_timeouts = controller.ready_timeout_count;
                return;
            }
            shown[idx] = value;
            ++df64_pixels_sent;
            ++wrote;
        }
        ++scan_cursor;
    }
    if (scan_cursor == CANVAS_PIXELS) {
        pending = false;
        failures_since_canvas = 0U;
        ++df64_completed_canvases;
    }
}
bool df64_busy(void) { return pending; }

#ifdef DF64_TEST
uint16_t df64_test_desired(uint16_t x,uint16_t y)
{
    return x<64U && y<64U ? desired[canvas_index(x,y)] : 0U;
}
uint16_t df64_test_shown(uint16_t x, uint16_t y)
{
    return x < DF64_W && y < DF64_H ? shown[canvas_index(x, y)] : 0U;
}
void df64_test_pixel(int x,int y,uint16_t v) {put_pixel(x,y,v);}
void df64_test_map(uint16_t x, uint16_t y, uint16_t *hw_x, uint16_t *hw_y)
{
    if (x < DF64_W && y < DF64_H && hw_x && hw_y)
        controller_xy(x, y, hw_x, hw_y);
}
#endif