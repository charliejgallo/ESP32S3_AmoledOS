/*
 * AmoledOS - Game Boy: gnuboy (as Retro-Go carries it, through P4OS's
 * Emulador) behind gbx.h.
 *
 * Taken from P4OS's adapter (apps/emulador/cores/gb/gb_core.c) without
 * its multi-console table: the ROM read whole into PSRAM and padded to its
 * banks, the battery save in the common .sav format (the RAM as it is, then
 * the MBC3 clock as VBA-M and mGBA write it, with the time it was written
 * so the clock catches up), state files checked before they are trusted,
 * the battery RAM and the clock kept across a reset and the clock across a
 * state load. New here: mono sound at the speaker's rate, the picture in
 * either byte order, every block of the core in PSRAM, and a palette that
 * also decides whether a game made for both consoles runs as a Game Boy.
 *
 * gnuboy is one console held in globals: one game at a time.
 */
#define GBX_ADAPTER                 /* gnuboy.h: no malloc redirection here */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gbx.h"
#include "gnuboy/gnuboy.h"
#include "gnuboy/hw.h"

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

/* cpu.h (through hw.h) defines the CPU's registers as one-letter macros,
 * and hw.h 'host' as GB: none of them is used below. */
#undef A
#undef B
#undef C
#undef D
#undef E
#undef F
#undef H
#undef L
#undef host

/* The messages for the app are Spanish keys of its catalog (gameboy.c
 * passes them through _()); marked for tools/gen_lang.py. */
#define N_(s) s

/* The biggest Game Boy Color games are 8 MB; the header ends at 0x150. */
#define GB_ROM_MAX   (8u * 1024 * 1024)
#define GB_ROM_MIN   0x150u
#define GB_BANK      0x4000u

/* gnuboy's sound buffer, in samples. A frame makes 268 at 16 kHz; the
 * rest is room for a frame with the screen off or a late register read. */
#define GB_AUDIO_LEN 2048

/* The MBC3 clock after the RAM in a .sav: ten 32-bit words (seconds,
 * minutes, hours, days, control; the same latched) and the time it was
 * written, 64 bits (48 bytes, VBA-M and mGBA) or 32 (44 bytes, older). */
#define GB_RTC_LEN     48
#define GB_RTC_LEN_OLD 44

/* gnuboy's state: a 4 KB header of tagged values, then RAM, VRAM and
 * the cartridge's RAM in 4 KB blocks (gnuboy.c, do_save_load). */
#define GB_STATE_BLOCK   4096
#define GB_STATE_VERSION 0x107

/* A broken game can log an invalid opcode on every instruction. */
#define GB_LOG_BUDGET 40

static const gbx_host_t *s_host;
static bool s_inited;               /* gnuboy_init() done                 */
static bool s_loaded;

static uint8_t *s_rom;              /* the whole game, padded to its banks */
static size_t s_rom_size;
static uint16_t *s_frame;           /* gnuboy's RGB565 picture             */
static int16_t *s_audio;

static char *s_save_path;
static int s_ram_code;              /* header byte 0x149                   */
static bool s_rtc_saved;            /* the clock went to the .sav once     */

static int s_cart_type;
static int s_kind;                 /* GBX_KIND_*, from the header as read */
static int s_log_count;
static char s_desc[64];

static const gb_palette_t s_palette_map[GBX_PAL_N] = {
    GB_PALETTE_CGB, GB_PALETTE_DMG, GB_PALETTE_MGB0, GB_PALETTE_POCKET,
};

/* ---- memory and log -------------------------------------------------- */

/* Every block of the core, small or big, in PSRAM: internal RAM is what
 * the watch runs short of, and the core's own blocks are not hot enough
 * to be worth it (the bank table, the cartridge RAM, 32 KB of work RAM). */
void *gbx_mem_alloc(size_t n)
{
#ifdef AOS_SIM
    return malloc(n);
#else
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
}

void *gbx_mem_calloc(size_t n, size_t size)
{
    size_t t = n * size;
    if (size && t / size != n) return NULL;
    void *p = gbx_mem_alloc(t);
    if (p) memset(p, 0, t);
    return p;
}

void gbx_mem_free(void *p)
{
#ifdef AOS_SIM
    free(p);
#else
    if (p) heap_caps_free(p);
#endif
}

static void gbx_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void gbx_log(const char *fmt, ...)
{
    if (!s_host || !s_host->log) return;
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    s_host->log(line);
}

/* gnuboy's levels: 1 error, 2 warning, 3 info. */
void gnuboy_host_log(int level, const char *fmt, ...)
{
    if (!s_host || level > 2 || s_log_count > GB_LOG_BUDGET) return;
    if (++s_log_count > GB_LOG_BUDGET) {
        gbx_log("too many messages from the core, the rest are dropped");
        return;
    }
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
    gbx_log("%s", line);
}

/* ---- little helpers -------------------------------------------------- */

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static char *dup_str(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = gbx_mem_alloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

/* The watch has no clock with a battery: until SNTP answers time() is
 * somewhere in 1970. Anything before 2020 is "not known". */
static int64_t now_known(void)
{
    int64_t t = (int64_t)time(NULL);
    return t >= 1577836800 ? t : 0;
}

/* ---- the cartridge's clock ------------------------------------------- */

/* Moves the MBC3 clock on by 'secs' seconds, as the cartridge's own
 * crystal would have while the game was not running. */
static void rtc_advance(uint32_t secs)
{
    gb_rtc_t *r = &cart.rtc;
    if (r->flags & 0x40) return;            /* the game stopped the clock */

    uint32_t days = secs / 86400;
    uint32_t rest = secs % 86400 + (uint32_t)r->s + (uint32_t)r->m * 60 + (uint32_t)r->h * 3600;
    days += rest / 86400;
    rest %= 86400;
    r->h = (int)(rest / 3600);
    r->m = (int)(rest / 60 % 60);
    r->s = (int)(rest % 60);

    days += (uint32_t)r->d;
    if (days >= 512) {
        r->flags |= 0x80;                   /* the day counter's carry */
        days %= 512;
    }
    r->d = (int)days;
}

/* The bytes of the .sav before the clock: the RAM the header declares, as
 * other emulators write it. An MBC2 has 512 half-bytes inside the chip
 * (written as 512 bytes); a battery cartridge whose header says no RAM
 * gets gnuboy's 8 KB, so nothing the game writes is lost. */
static size_t sram_bytes(void)
{
    if (!cart.has_battery || !cart.rambanks) return 0;
    if (cart.mbc == MBC_MBC2) return 512;
    size_t n;
    switch (s_ram_code) {
    case 1: n = 2048; break;
    case 2: n = 8192; break;
    case 3: n = 32768; break;
    case 4: n = 131072; break;
    case 5: n = 65536; break;
    default: n = cart.has_rtc ? 0 : 8192; break;
    }
    size_t have = (size_t)cart.ramsize * 8192;
    return n < have ? n : have;
}

static bool has_save(void)
{
    return cart.has_battery && (sram_bytes() > 0 || cart.has_rtc);
}

static void rtc_from_sav(const uint8_t *t, size_t len)
{
    uint32_t v[10];
    for (int i = 0; i < 10; i++) v[i] = le32(t + 4 * i);
    uint32_t days = v[3], ctrl = v[4];

    gb_rtc_t *r = &cart.rtc;
    r->s = (int)(v[0] % 60);
    r->m = (int)(v[1] % 60);
    r->h = (int)(v[2] % 24);
    /* VBA-M and mGBA keep the low 8 bits of the day here and the ninth in
     * the control word; gnuboy kept the whole count. */
    r->d = (int)(days > 255 ? days % 512 : ((days & 0xFF) | ((ctrl & 1) << 8)));
    r->flags = (int)(ctrl & 0xC0);
    for (int i = 0; i < 5; i++) r->regs[i] = (int)(v[5 + i] & 0xFF);
    r->ticks = 0;

    int64_t stamp = (int64_t)le32(t + 40);
    if (len >= GB_RTC_LEN) stamp |= (int64_t)((uint64_t)le32(t + 44) << 32);
    int64_t now = now_known();
    /* Retro-Go wrote a made-up stamp in 2030: it is in the future and
     * skipped. More than ten years is a bad clock somewhere. */
    if (stamp >= 946684800 && now > stamp && now - stamp < 10LL * 366 * 86400) {
        uint32_t gone = (uint32_t)(now - stamp);
        rtc_advance(gone);
        gbx_log("clock moved on %u s since the save", (unsigned)gone);
    }
}

static void rtc_to_sav(uint8_t *t)
{
    const gb_rtc_t *r = &cart.rtc;
    uint32_t v[10] = {
        (uint32_t)r->s, (uint32_t)r->m, (uint32_t)r->h, (uint32_t)r->d & 0xFF,
        ((uint32_t)r->flags & 0xC0) | (((uint32_t)r->d >> 8) & 1),
        (uint32_t)r->regs[0] & 0xFF, (uint32_t)r->regs[1] & 0xFF, (uint32_t)r->regs[2] & 0xFF,
        (uint32_t)r->regs[3] & 0xFF, (uint32_t)r->regs[4] & 0xFF,
    };
    for (int i = 0; i < 10; i++) put_le32(t + 4 * i, v[i]);
    uint64_t now = (uint64_t)now_known();   /* 0: unknown, no catching up */
    put_le32(t + 40, (uint32_t)now);
    put_le32(t + 44, (uint32_t)(now >> 32));
}

/* ---- the battery save ------------------------------------------------ */

static void sram_open(const char *path)
{
    if (!path || !has_save()) return;
    s_save_path = dup_str(path);
    if (!s_save_path) {
        gbx_log("out of memory: the battery save is off");
        return;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return;                         /* a first game: nothing yet */

    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) size = 0;

    size_t ram = sram_bytes();
    size_t want = (size_t)size < ram ? (size_t)size : ram;
    size_t got = want ? fread(cart.rambanks, 1, want, f) : 0;

    bool rtc = false;
    if (cart.has_rtc && (size_t)size >= ram + GB_RTC_LEN_OLD) {
        uint8_t t[GB_RTC_LEN] = {0};
        size_t tl = (size_t)size - ram >= GB_RTC_LEN ? GB_RTC_LEN : GB_RTC_LEN_OLD;
        if (fseek(f, (long)ram, SEEK_SET) == 0 && fread(t, 1, tl, f) == tl) {
            rtc_from_sav(t, tl);
            rtc = true;
        }
    }
    fclose(f);
    cart.sram_dirty = 0;
    cart.rtc.dirty = 0;
    gbx_log("battery save read (%u bytes%s)", (unsigned)got, rtc ? ", clock" : "");
}

/* Writes the .sav when the game changed its RAM or set its clock since the
 * last time, and once per session for a game with a clock, so the file
 * carries the time it was written. To a .tmp first: a card pulled half way
 * through leaves the old save. */
bool gbx_sram_flush(void)
{
    if (!s_loaded || !s_save_path) return true;
    bool need = cart.sram_dirty != 0 || cart.rtc.dirty || (cart.has_rtc && !s_rtc_saved);
    if (!need) return true;

    size_t ram = sram_bytes();
    uint8_t t[GB_RTC_LEN];
    if (cart.has_rtc) rtc_to_sav(t);

    char tmp[300];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", s_save_path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return false;
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        gbx_log("cannot write %s", tmp);
        return false;
    }
    bool ok = !ram || fwrite(cart.rambanks, 1, ram, f) == ram;
    if (ok && cart.has_rtc) ok = fwrite(t, 1, GB_RTC_LEN, f) == GB_RTC_LEN;
    if (fclose(f) != 0) ok = false;
    if (ok) {
        remove(s_save_path);                /* FAT does not rename over a file */
        ok = rename(tmp, s_save_path) == 0;
    }
    if (!ok) {
        remove(tmp);
        gbx_log("writing %s failed", s_save_path);
        return false;
    }
    cart.sram_dirty = 0;
    cart.rtc.dirty = 0;
    s_rtc_saved = true;
    gbx_log("battery save written (%u bytes)", (unsigned)ram);
    return true;
}

bool gbx_has_battery(void)
{
    return s_loaded && s_save_path != NULL;
}

/* ---- load and unload ------------------------------------------------- */

static void audio_cb(void *buffer, size_t length)
{
    /* mono: 'length' counts samples */
    if (s_host && s_host->audio && length > 0) s_host->audio((const int16_t *)buffer, (int)length);
}

static void free_all(void)
{
    if (s_inited) {
        gnuboy_free_rom();                  /* the bank table and the cartridge's RAM */
        gnuboy_free_bios();
        gbx_mem_free(GB.rambanks);
        gbx_mem_free(GB.vbanks);
        memset(&GB, 0, sizeof(GB));
        memset(&cart, 0, sizeof(cart));
    }
    s_inited = false;
    s_loaded = false;
    gbx_mem_free(s_rom);
    gbx_mem_free(s_frame);
    gbx_mem_free(s_audio);
    gbx_mem_free(s_save_path);
    s_rom = NULL;
    s_rom_size = 0;
    s_frame = NULL;
    s_audio = NULL;
    s_save_path = NULL;
    s_ram_code = 0;
    s_cart_type = 0;
    s_rtc_saved = false;
}

void gbx_unload(void)
{
    free_all();
    s_host = NULL;
}

bool gbx_loaded(void)
{
    return s_loaded;
}

/* Cartridges gnuboy has no banking for: they would start and then run
 * into the wrong code. */
static bool type_unsupported(int type)
{
    return (type >= 0x0B && type <= 0x0D)   /* MMM01            */
        || type == 0x20                     /* MBC6             */
        || type == 0x22                     /* MBC7 (tilt)      */
        || type == 0xFC                     /* Pocket Camera    */
        || type == 0xFD;                    /* Bandai TAMA5     */
}

/* Reads the whole game into memory, padded with 0xFF to the size its
 * header declares (what gnuboy maps its banks from). */
static bool read_rom(const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "%s", N_("No se pudo abrir el archivo"));
        return false;
    }
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    uint8_t h[GB_ROM_MIN];
    if (size < (long)GB_ROM_MIN || fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, sizeof(h), f) != sizeof(h)) {
        fclose(f);
        snprintf(err, errlen, "%s", N_("No es un juego de Game Boy"));
        return false;
    }
    if ((unsigned long)size > GB_ROM_MAX) {
        fclose(f);
        snprintf(err, errlen, "%s", N_("El archivo es demasiado grande"));
        return false;
    }

    /* The banks the header declares, as gnuboy_load_rom() reads them. */
    int code = h[0x148];
    size_t banks;
    if (code < 9) banks = (size_t)2 << code;
    else if (code > 0x51 && code < 0x55) banks = 128;
    else {
        fclose(f);
        snprintf(err, errlen, "%s", N_("No es un juego de Game Boy"));
        return false;
    }
    s_cart_type = h[0x147];
    if (type_unsupported(s_cart_type)) {
        fclose(f);
        gbx_log("cartridge type 0x%02X is not supported", s_cart_type);
        snprintf(err, errlen, "%s", N_("Este tipo de cartucho no está soportado"));
        return false;
    }

    /* The boot ROM refuses a cartridge whose header checksum is wrong;
     * some homebrew never set it, so it is only told. */
    uint8_t sum = 0;
    for (int i = 0x134; i <= 0x14C; i++) sum = (uint8_t)(sum - h[i] - 1);
    if (sum != h[0x14D]) gbx_log("header checksum is wrong (%02X, not %02X)", h[0x14D], sum);

    size_t alloc = banks * GB_BANK;
    if ((size_t)size > alloc)
        gbx_log("file is %ld bytes, the header says %u: the rest is not used", size, (unsigned)alloc);
    s_rom = gbx_mem_alloc(alloc);
    if (!s_rom) {
        fclose(f);
        snprintf(err, errlen, "%s", N_("No hay memoria"));
        return false;
    }
    size_t want = (size_t)size < alloc ? (size_t)size : alloc;
    bool ok = fseek(f, 0, SEEK_SET) == 0 && fread(s_rom, 1, want, f) == want;
    fclose(f);
    if (!ok) {
        snprintf(err, errlen, "%s", N_("No se pudo leer el juego"));
        return false;
    }
    if (want < alloc) memset(s_rom + want, 0xFF, alloc - want);
    s_rom_size = alloc;
    s_ram_code = h[0x149];
    return true;
}

bool gbx_load(const gbx_host_t *host, const char *rom, const char *sav, int palette,
              bool big_endian, char *err, size_t errlen)
{
    free_all();
    s_host = host;
    s_log_count = 0;
    if (palette < 0 || palette >= GBX_PAL_N) palette = GBX_PAL_AUTO;

    if (!read_rom(rom, err, errlen)) {
        free_all();
        return false;
    }

    /* A game made for both consoles (0x80) runs as a Game Boy when a Game
     * Boy screen was asked for: gnuboy picks the console from this byte, so
     * the copy in memory says "Game Boy only". Colour-only games (0xC0)
     * stay as they are. */
    s_kind = s_rom[0x143] == 0xC0 ? GBX_KIND_COLOR : s_rom[0x143] == 0x80 ? GBX_KIND_BOTH : GBX_KIND_GB;
    if (palette != GBX_PAL_AUTO && s_kind == GBX_KIND_BOTH) s_rom[0x143] = 0x00;

    s_frame = gbx_mem_calloc(GBX_W * GBX_H, sizeof(uint16_t));
    s_audio = gbx_mem_calloc(GB_AUDIO_LEN, sizeof(int16_t));
    if (!s_frame || !s_audio) {
        free_all();
        snprintf(err, errlen, "%s", N_("No hay memoria"));
        return false;
    }

    s_inited = true;
    if (gnuboy_init(GBX_SAMPLE_RATE, GB_AUDIO_MONO_S16,
                    big_endian ? GB_PIXEL_565_BE : GB_PIXEL_565_LE, NULL, audio_cb) < 0) {
        free_all();
        snprintf(err, errlen, "%s", N_("No hay memoria"));
        return false;
    }
    gnuboy_set_framebuffer(s_frame);
    gnuboy_set_soundbuffer(s_audio, GB_AUDIO_LEN);

    int ret = gnuboy_load_rom(s_rom, s_rom_size);
    if (ret < 0) {
        free_all();
        if (ret == -3) snprintf(err, errlen, "%s", N_("No hay memoria"));
        else snprintf(err, errlen, "%s", N_("No es un juego de Game Boy"));
        return false;
    }

    gnuboy_set_palette(s_palette_map[palette]);
    gnuboy_reset(true);
    s_loaded = true;
    sram_open(sav);

    static const char *const mbc[] = {
        "ROM only", "MBC1", "MBC2", "MBC3", "MBC5", "MBC6", "MBC7", "HuC1", "HuC3", "MMM01",
    };
    snprintf(s_desc, sizeof(s_desc), "%s, %s%s%s", gbx_color() ? "GBC" : "GB",
             cart.mbc >= 0 && cart.mbc < 10 ? mbc[cart.mbc] : "?",
             cart.has_battery ? ", battery" : "", cart.has_rtc ? ", clock" : "");
    gbx_log("'%s', %s, type 0x%02X, ROM %uK, RAM %uK", cart.name, s_desc, s_cart_type,
            (unsigned)(cart.romsize * 16), (unsigned)(sram_bytes() / 1024));
    return true;
}

/* ---- running --------------------------------------------------------- */

bool gbx_run(int pad, bool draw)
{
    if (!s_loaded) return false;
    /* The pad cannot press both ways at once; some games break if it does. */
    if ((pad & (GBX_LEFT | GBX_RIGHT)) == (GBX_LEFT | GBX_RIGHT)) pad &= ~(GBX_LEFT | GBX_RIGHT);
    if ((pad & (GBX_UP | GBX_DOWN)) == (GBX_UP | GBX_DOWN)) pad &= ~(GBX_UP | GBX_DOWN);
    gnuboy_set_pad(pad & 0xFF);
    /* gnuboy draws nothing in a frame that starts with the screen off */
    bool lit = (R_LCDC & 0x80) != 0;
    gnuboy_run(draw);
    return draw && lit;
}

void gbx_set_target(uint16_t *px)
{
    if (s_loaded) gnuboy_set_framebuffer(px ? px : s_frame);
}

/* A reset is the power switch: the cartridge's RAM and clock live on
 * their own battery and survive it (gnuboy's hard reset clears both). */
void gbx_reset(void)
{
    if (!s_loaded) return;
    size_t ram = (size_t)cart.ramsize * 8192;
    uint8_t *keep = ram ? gbx_mem_alloc(ram) : NULL;
    if (keep) memcpy(keep, cart.rambanks, ram);
    gb_rtc_t rtc = cart.rtc;
    unsigned dirty = cart.sram_dirty;

    gnuboy_reset(true);

    if (keep) {
        memcpy(cart.rambanks, keep, ram);
        gbx_mem_free(keep);
    }
    cart.rtc = rtc;
    cart.sram_dirty = dirty;
}

void gbx_set_palette(int palette)
{
    if (palette < 0 || palette >= GBX_PAL_N) palette = GBX_PAL_AUTO;
    if (s_loaded) gnuboy_set_palette(s_palette_map[palette]);
}

bool gbx_color(void)
{
    return s_loaded && gnuboy_get_hwtype() == GB_HW_CGB;
}

int gbx_kind(void)
{
    return s_kind;
}

const char *gbx_describe(void)
{
    return s_loaded ? s_desc : "";
}

/* ---- save states ----------------------------------------------------- */

static long state_size(void)
{
    bool cgb = gnuboy_get_hwtype() == GB_HW_CGB;
    return (long)GB_STATE_BLOCK * (1 + (cgb ? 8 : 2) + (cgb ? 4 : 2) + cart.ramsize * 2);
}

bool gbx_state_save(const char *path)
{
    if (!s_loaded || !path) return false;
    char tmp[300];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return false;
    bool ok = gnuboy_save_state(tmp) == 0;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

/* gnuboy reads a state straight into the console block by block, so a
 * short or foreign file would leave the game half restored: the file's
 * size (it depends on GB or GBC and on the cartridge's RAM) and its first
 * tag, "GbSs" with the format's version, are checked first. */
static bool state_check(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[8];
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    bool ok = size == state_size() && fseek(f, 0, SEEK_SET) == 0
              && fread(h, 1, sizeof(h), f) == sizeof(h)
              && memcmp(h, "GbSs", 4) == 0 && le32(h + 4) == GB_STATE_VERSION;
    fclose(f);
    return ok;
}

bool gbx_state_load(const char *path)
{
    if (!s_loaded || !path) return false;
    if (!state_check(path)) {
        gbx_log("%s is not a state for this game", path);
        return false;
    }
    /* The cartridge's clock is real time: going back to a state does not
     * take it back with the rest (the latched registers do go back). */
    gb_rtc_t rtc = cart.rtc;
    if (gnuboy_load_state(path) != 0) {
        gbx_log("state load failed half way, game reset");
        gbx_reset();
        return false;
    }
    if (cart.has_rtc) {
        cart.rtc.d = rtc.d;
        cart.rtc.h = rtc.h;
        cart.rtc.m = rtc.m;
        cart.rtc.s = rtc.s;
        cart.rtc.flags = rtc.flags;
        cart.rtc.ticks = rtc.ticks;
        cart.rtc.dirty = rtc.dirty;
    }
    /* The state brought its own battery RAM: it goes to the .sav. */
    if (cart.has_battery && cart.ramsize > 0) cart.sram_dirty = (1u << cart.ramsize) - 1;
    return true;
}
