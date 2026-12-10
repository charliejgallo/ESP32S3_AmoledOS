/*
 * AmoledOS - NES: nofrendo (as Retro-Go carries it) behind nes_core.h.
 *
 * Taken from P4OS's Emulador (apps/emulador/cores/nes/nes_core.c), where
 * the same code sat behind the multi-console table; here the table is
 * gone and the functions are called directly.
 *
 * nofrendo is a single console held in globals: one game at a time, which
 * is all the app asks for. It draws each frame as 8-bit palette indices
 * into a 272x240 buffer (8 pixels of margin on each side of the 256 the
 * console shows) and fills one frame of sound into a buffer of its own.
 * The app (na_run.c) scales the first straight into the panel's frame and
 * sends the second to the speaker.
 *
 * What nofrendo does not do and this file does: the battery save (Retro-Go
 * keeps it only inside its save states), checking a state file before
 * trusting it, and keeping the battery RAM across a reset.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nes_core.h"
#include "nes_rg_shim.h"
#include "nofrendo.h"
#include "aos_hal.h"

/* The errors are keys for the app's _(), translated on LVGL's side
 * (na_pad.c); N_() only marks them for the catalogs. */
#ifndef N_
#define N_(s) s
#endif

/* nofrendo refuses ROMs above this size (rom_loadfile): the biggest NES
 * games are 1 MB. */
#define NES_ROM_MAX 0x200000

#define NES_SRAM_MAX (ROM_PRG_BANK_SIZE * 4)

static nes_t *s_nes;
static bool s_loaded;

static uint8_t *s_vidbuf;           /* nofrendo's 8-bit frame, PITCH x 240 */

/* The palette, 256 entries: nofrendo's pixels carry two priority bits
 * above the 64 colours, and the GUI's 8 colours sit at 192. The PVM one,
 * the default of P4OS and Retro-Go. */
static uint16_t s_pal[256];
static bool s_pal_swap;

/* The battery save: where it goes, and the RAM as it was last written (or
 * read), to tell whether the game changed it. NULL when the game has no
 * battery. */
static char *s_save_path;
static uint8_t *s_sram_copy;
static size_t s_sram_size;

static char s_info[96];
static int s_err_mapper;

static void nc_build_palette(void)
{
    /* nofrendo_buildpalette(n, 16) gives plain RGB565 (red in the top
     * bits) in the CPU's byte order; the panel wants it big-endian. */
    uint16_t *pal = nofrendo_buildpalette(NES_PALETTE_PVM, 16);
    if (!pal) return;
    for (int i = 0; i < 256; i++) {
        uint16_t c = pal[i];
        s_pal[i] = s_pal_swap ? (uint16_t)((c >> 8) | (c << 8)) : c;
    }
    free(pal);
}

void ncore_palette_swap(bool big_endian)
{
    s_pal_swap = big_endian;
    nc_build_palette();
}

const uint16_t *ncore_palette(void)
{
    return s_pal;
}

/* ---- the battery save -------------------------------------------------- */

bool ncore_has_battery(void)
{
    return s_nes && s_nes->cart && s_nes->cart->type == ROM_TYPE_INES
        && s_nes->cart->battery && s_nes->cart->prg_ram && s_nes->cart->prg_ram_banks > 0;
}

/* Reads the save into PRG-RAM (if there is one) and keeps a copy to
 * compare against. */
static void nc_sram_open(const char *path)
{
    if (!path || !ncore_has_battery()) return;

    size_t size = (size_t)s_nes->cart->prg_ram_banks * ROM_PRG_BANK_SIZE;
    if (size > NES_SRAM_MAX) size = NES_SRAM_MAX;

    s_save_path = nes_rg_strdup(path);
    s_sram_copy = malloc(size);
    if (!s_save_path || !s_sram_copy) {
        free(s_save_path);
        free(s_sram_copy);
        s_save_path = NULL;
        s_sram_copy = NULL;
        aos_hal_log("nes", "no memory for the battery save");
        return;
    }
    s_sram_size = size;

    FILE *f = fopen(path, "rb");
    if (f) {
        size_t got = fread(s_nes->cart->prg_ram, 1, size, f);
        fclose(f);
        aos_hal_log("nes", "battery save read (%u bytes)", (unsigned)got);
    }
    memcpy(s_sram_copy, s_nes->cart->prg_ram, size);
}

bool ncore_sram_flush(void)
{
    if (!s_loaded || !s_sram_copy) return true;
    const uint8_t *ram = s_nes->cart->prg_ram;
    if (memcmp(ram, s_sram_copy, s_sram_size) == 0) return true;

    FILE *f = fopen(s_save_path, "wb");
    if (!f) {
        aos_hal_log("nes", "cannot write %s", s_save_path);
        return false;
    }
    bool ok = fwrite(ram, 1, s_sram_size, f) == s_sram_size;
    if (fclose(f) != 0) ok = false;
    if (ok) {
        memcpy(s_sram_copy, ram, s_sram_size);
        aos_hal_log("nes", "battery save written");
    } else {
        aos_hal_log("nes", "writing %s failed", s_save_path);
    }
    return ok;
}

/* ---- load and unload --------------------------------------------------- */

static void nc_free_all(void)
{
    if (s_nes) nes_shutdown();
    s_nes = NULL;
    s_loaded = false;
    free(s_vidbuf);
    free(s_save_path);
    free(s_sram_copy);
    s_vidbuf = NULL;
    s_save_path = NULL;
    s_sram_copy = NULL;
    s_sram_size = 0;
}

void ncore_unload(void)
{
    nc_free_all();
}

/* A look at the file before nofrendo gets it, for an error the player can
 * act on: nofrendo only says -1 for all of these. The mapper is read here
 * too because nofrendo frees the cart before saying it does not know it. */
static bool nc_precheck(const char *path, int *mapper, char *err, size_t errlen)
{
    *mapper = -1;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "%s", N_("No se pudo abrir el archivo"));
        return false;
    }
    uint8_t h[16];
    size_t got = fread(h, 1, sizeof(h), f);
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    fclose(f);

    if (got < sizeof(h) || size < 16) {
        snprintf(err, errlen, "%s", N_("No es un juego de NES"));
        return false;
    }
    if (size > NES_ROM_MAX) {
        snprintf(err, errlen, "%s", N_("El archivo es demasiado grande"));
        return false;
    }
    if (memcmp(h, ROM_NES_MAGIC, 4) == 0) {
        /* The same rule as rom_loadmem(): junk in the last header bytes
         * of an old iNES dump means the high nibble is junk too. */
        *mapper = (h[7] & 0xF0) | (h[6] >> 4);
        if (h[12] | h[13] | h[14] | h[15]) *mapper &= 0x0F;
        return true;
    }
    snprintf(err, errlen, "%s", N_("No es un juego de NES"));
    return false;
}

bool ncore_load(const char *rom, const char *save, int rate, char *err, size_t errlen)
{
    nc_free_all();
    nes_rg_shim_init(2);

    int mapper = -1;
    if (!nc_precheck(rom, &mapper, err, errlen)) return false;

    s_vidbuf = calloc(NCORE_PITCH * NCORE_H, 1);
    if (!s_vidbuf) {
        nc_free_all();
        snprintf(err, errlen, "%s", N_("No hay memoria"));
        return false;
    }

    /* Mono: the watch has one speaker. No Famicom Disk System BIOS: the
     * app plays .nes files only. */
    s_nes = nes_init(SYS_DETECT, rate, false, NULL);
    if (!s_nes) {
        nc_free_all();
        snprintf(err, errlen, "%s", N_("No hay memoria"));
        return false;
    }

    int ret = nes_loadfile(rom);
    if (ret < 0) {
        /* nofrendo has shut itself down already; shutting down twice is
         * harmless (it frees and clears). */
        nc_free_all();
        if (ret == -2) {
            /* the key for _(); the number goes apart (ncore_error_mapper) */
            s_err_mapper = mapper;
            snprintf(err, errlen, "%s", N_("Mapper %d no soportado"));
        }
        else
            snprintf(err, errlen, "%s", N_("No se pudo cargar el juego"));
        return false;
    }

    s_nes->blit_func = NULL;
    nes_setvidbuf(s_vidbuf);

    nc_build_palette();
    ppu_setopt(PPU_LIMIT_SPRITES, true);

    s_loaded = true;
    nc_sram_open(save);

    /* Retro-Go runs two frames before anything else, "necessary for
     * successful state restoration". Their sound is dropped. */
    nes_emulate(false);
    nes_emulate(false);

    const rom_t *cart = s_nes->cart;
    snprintf(s_info, sizeof s_info, "mapper %d (%s), %s, PRG %dK, CHR %dK%s",
             s_nes->mapper->number, s_nes->mapper->name ? s_nes->mapper->name : "?",
             s_nes->system == SYS_NES_PAL ? "PAL" : "NTSC",
             cart->prg_rom_banks * 8, cart->chr_rom_banks * 8,
             cart->battery ? ", battery" : "");
    return true;
}

int ncore_error_mapper(void)
{
    return s_err_mapper;
}

const char *ncore_info(void)
{
    return s_loaded ? s_info : "";
}

/* ---- running ----------------------------------------------------------- */

void ncore_run(uint8_t pad, bool draw)
{
    if (!s_loaded) return;
    /* The NCORE_* bits are nofrendo's NES_PAD_* ones. */
    input_update(0, pad);
    /* nes_reset() forgets the buffer: give it every frame. */
    nes_setvidbuf(s_vidbuf);
    nes_emulate(draw);
}

const uint8_t *ncore_frame(void)
{
    return s_vidbuf ? NES_SCREEN_GETPTR(s_vidbuf, 0, 0) : NULL;
}

const int16_t *ncore_audio(int *n)
{
    if (!s_loaded) {
        *n = 0;
        return NULL;
    }
    *n = s_nes->apu->samples_per_frame;
    return s_nes->apu->buffer;
}

uint32_t ncore_frame_us(void)
{
    if (!s_loaded || s_nes->apu->samples_per_frame <= 0 || s_nes->apu->sample_rate <= 0)
        return 16639;
    /* In integers: printf's and the division's floats are soft doubles
     * on the board. */
    return (uint32_t)(((uint64_t)s_nes->apu->samples_per_frame * 1000000u)
                      / (uint32_t)s_nes->apu->sample_rate);
}

bool ncore_is_pal(void)
{
    return s_loaded && s_nes->system == SYS_NES_PAL;
}

int ncore_overscan(void)
{
    return s_loaded ? s_nes->overscan : 8;
}

void ncore_reset(void)
{
    if (!s_loaded) return;
    uint8_t *keep = NULL;
    if (s_sram_copy) {
        keep = malloc(s_sram_size);
        if (keep) memcpy(keep, s_nes->cart->prg_ram, s_sram_size);
    }
    nes_reset(true);
    if (keep) {
        memcpy(s_nes->cart->prg_ram, keep, s_sram_size);
        free(keep);
    }
    nes_setvidbuf(s_vidbuf);
}

/* ---- save states ------------------------------------------------------- */

static uint32_t nc_be32(const uint8_t *p)
{
    /* Byte by byte on purpose: gcc turns the shifted form into
     * __bswapsi2, which the firmware does not lend (Doom's trap). */
    uint32_t v = p[0];
    v = v * 256u + p[1];
    v = v * 256u + p[2];
    v = v * 256u + p[3];
    return v;
}

/* nofrendo's state_load() writes into the console block by block as it
 * reads, so a broken or foreign file would leave the game half restored.
 * This walks the file first: the SNSS header, every block inside the
 * file, a base block of the right size, and RAM blocks that fit this
 * cartridge. */
static bool nc_state_check(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    long size = -1;
    uint8_t h[12];

    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    if (size < 8 || fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, 8, f) != 8
        || memcmp(h, "SNSS", 4) != 0)
        goto done;

    uint32_t blocks = nc_be32(h + 4);
    if (blocks == 0 || blocks > 16) goto done;

    const rom_t *cart = s_nes->cart;
    bool base = false;
    long pos = 8;
    for (uint32_t i = 0; i < blocks; i++) {
        if (fseek(f, pos, SEEK_SET) != 0 || fread(h, 1, 12, f) != 12) goto done;
        uint32_t len = nc_be32(h + 8);
        if (len > (uint32_t)(size - pos - 12)) goto done;
        if (memcmp(h, "BASR", 4) == 0) {
            if (len < 9 + 0x800 + 0x100 + 0x1000 + 0x20 + 8) goto done;
            base = true;
        } else if (memcmp(h, "VRAM", 4) == 0) {
            if (len > (uint32_t)cart->chr_ram_banks * ROM_CHR_BANK_SIZE) goto done;
        } else if (memcmp(h, "SRAM", 4) == 0) {
            if (len < 1 || len - 1 > (uint32_t)cart->prg_ram_banks * ROM_PRG_BANK_SIZE) goto done;
        }
        pos += 12 + (long)len;
    }
    ok = base;
done:
    fclose(f);
    return ok;
}

bool ncore_state_save(const char *path)
{
    if (!s_loaded) return false;
    return state_save(path) == 0;
}

bool ncore_state_load(const char *path)
{
    if (!s_loaded) return false;
    if (!nc_state_check(path)) {
        aos_hal_log("nes", "%s is not a state for this game", path);
        return false;
    }
    if (state_load(path) != 0) {
        /* Only a read error after the check gets here, with the console
         * half restored: start the game again rather than run that. */
        aos_hal_log("nes", "state load failed half way, game reset");
        ncore_reset();
        return false;
    }
    nes_setvidbuf(s_vidbuf);
    return true;
}
