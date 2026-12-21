/*
 * AmoledOS - Speech: the watch says a text out loud (aos_hal_say, aos_hal.h).
 *
 * P4OS's aos_tts.c (2026-12-08), brought over on 2026-12-21 with three
 * changes: the card's path comes from aos_hal_path_sd_root() (no card, no
 * voice), the voice's name, and the speaker's streaming API, which is the
 * same here.
 *
 * The engine is PicoTTS (SVOX Pico, Apache-2.0, components/picotts) with
 * DiUS's loader of its resources from memory. Its voices are files on the
 * card, two a language, as the Android sources name them:
 *
 *   <card>/tts/es-ES_ta.bin  es-ES_zl0_sg.bin       (castellano, 0.86 MB)
 *   /sdcard/tts/en-US_ta.bin  en-US_lh0_sg.bin      (or en-GB_*: English)
 *   de-DE, fr-FR, it-IT the same                    (no Portuguese voice exists)
 *
 * They are read into PSRAM when the board first speaks, with the engine's
 * 1.1 MB of working memory, and all of it goes after IDLE_MS without a word:
 * nothing of this stays while the board is quiet. The voice follows the
 * system's language (the "lang" preference) unless the caller names one.
 *
 * The task's 12 KB stack is in PSRAM, so nothing it calls may reach NVS
 * (a flash read disables the cache, and with the stack in PSRAM that is an
 * assert on the S3): it reads the card, writes the speaker, and the one NVS
 * value the speaker's opening reads (the music mix) is read at boot.
 *
 * One task does the work: it takes the queued text, feeds it to the engine
 * and writes the samples (16 kHz, mono) to the streaming speaker, keeping
 * no more than half a second queued there so a stop is heard at once. It
 * opens the speaker only if nobody has it (the music pauses and comes back
 * on its own, as for any app's sound), and closes it when it is done.
 */
#include "aos_hal.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

#include "picoapi.h"
#include "picoapid.h"
#include "esp_picorsrc.h"

#define TAG       "tts"
#define TTS_SUB   "/tts"
#define PICO_MEM  1100000
#define RATE      16000
#define QUEUE_MAX (16 * 1024)       /* text waiting to be said */
#define AHEAD     (RATE / 2)        /* samples kept queued at the speaker */
#define IDLE_MS   30000

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static char *s_text;                /* what is waiting, NUL-terminated */
static int s_len;
static char s_want[8];              /* the language of what is waiting: "es-ES" */
static volatile bool s_stop, s_speaking;
static bool s_prep;                 /* load s_want's voice with nothing to say */

/* the voice loaded */
static char s_have[8];
static void *s_mem, *s_ta, *s_sg;
static pico_System s_sys;
static pico_Resource s_rta, s_rsg;
static pico_Engine s_eng;
static const pico_Char VOICE[] = "AmoledOS";

/* "<card>/tts", or "" with no card */
static const char *tts_dir(void)
{
    static char dir[40];
    const char *sd = aos_hal_path_sd_root();
    snprintf(dir, sizeof dir, "%s%s", sd ? sd : "", sd ? TTS_SUB : "");
    return dir;
}

/* "es" -> "es-ES"; a full code as it is; NULL with no voice for it */
static const char *lang_code(const char *lang, char *out, size_t n)
{
    char sys[8] = "es";
    if (!lang || !lang[0]) {
        if (!aos_hal_pref_get_str("lang", sys, sizeof sys) || !sys[0]) snprintf(sys, sizeof sys, "es");
        lang = sys;
    }
    if (strlen(lang) == 5 && lang[2] == '-') {
        snprintf(out, n, "%s", lang);
        return out;
    }
    static const char *const MAP[][3] = { { "es", "es-ES", NULL }, { "en", "en-US", "en-GB" },
                                          { "de", "de-DE", NULL }, { "fr", "fr-FR", NULL },
                                          { "it", "it-IT", NULL } };
    for (size_t i = 0; i < sizeof MAP / sizeof MAP[0]; i++) {
        if (strncmp(lang, MAP[i][0], 2)) continue;
        snprintf(out, n, "%s", MAP[i][1]);
        if (MAP[i][2] && !aos_hal_say_has(out)) snprintf(out, n, "%s", MAP[i][2]);
        return out;
    }
    return NULL;
}

/* the two files of a voice: "<code>_ta.bin" and "<code>_*_sg.bin" */
static bool voice_files(const char *code, char *ta, char *sg, size_t n)
{
    ta[0] = sg[0] = 0;
    const char *dir = tts_dir();
    if (!dir[0]) return false;
    DIR *d = opendir(dir);
    if (!d) return false;
    size_t cl = strlen(code);
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *f = e->d_name;
        size_t fl = strlen(f);
        if (strncmp(f, code, cl) || f[cl] != '_' || fl < 8 || strcmp(f + fl - 4, ".bin")) continue;
        if (!strcmp(f + cl, "_ta.bin")) snprintf(ta, n, "%s/%s", dir, f);
        else if (fl > 7 && !strcmp(f + fl - 7, "_sg.bin")) snprintf(sg, n, "%s/%s", dir, f);
    }
    closedir(d);
    return ta[0] && sg[0];
}

bool aos_hal_say_has(const char *lang)
{
    char code[8], ta[300], sg[300];
    if (!lang || strlen(lang) != 5) {
        if (!lang_code(lang, code, sizeof code)) return false;
        lang = code;
    }
    return voice_files(lang, ta, sg, sizeof ta);
}

static void *read_file(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    /* 16-aligned: the loader points the engine straight into it */
    void *b = heap_caps_aligned_alloc(16, (*n + 15) & ~15L, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (b && fread(b, 1, *n, f) != (size_t)*n) {
        heap_caps_free(b);
        b = NULL;
    }
    fclose(f);
    return b;
}

static void voice_free(void)
{
    if (s_eng) pico_disposeEngine(s_sys, &s_eng);
    if (s_sys) {
        pico_releaseVoiceDefinition(s_sys, VOICE);
        if (s_rsg) esp_pico_unloadResource(s_sys, &s_rsg);
        if (s_rta) esp_pico_unloadResource(s_sys, &s_rta);
        pico_terminate(&s_sys);
    }
    s_eng = NULL;
    s_sys = NULL;
    s_rta = s_rsg = NULL;
    heap_caps_free(s_ta);
    heap_caps_free(s_sg);
    heap_caps_free(s_mem);
    s_ta = s_sg = s_mem = NULL;
    s_have[0] = 0;
}

static bool voice_load(const char *code)
{
    if (s_eng && !strcmp(s_have, code)) return true;
    voice_free();
    char ta[300], sg[300];
    if (!voice_files(code, ta, sg, sizeof ta)) {
        ESP_LOGW(TAG, "no voice for %s in %s", code, tts_dir());
        return false;
    }
    int64_t t0 = esp_timer_get_time();
    long nta = 0, nsg = 0;
    s_ta = read_file(ta, &nta);
    s_sg = read_file(sg, &nsg);
    s_mem = heap_caps_malloc(PICO_MEM, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int r = -1;
    if (!s_ta || !s_sg || !s_mem) {
        ESP_LOGE(TAG, "no memory for the voice %s (%ld + %ld + %d bytes)", code, nta, nsg, PICO_MEM);
        goto fail;
    }
    if ((r = pico_initialize(s_mem, PICO_MEM, &s_sys))) goto fail;
    if ((r = esp_pico_loadResource(s_sys, s_ta, &s_rta))) goto fail;
    if ((r = esp_pico_loadResource(s_sys, s_sg, &s_rsg))) goto fail;
    pico_Char tan[PICO_RETSTRINGSIZE], sgn[PICO_RETSTRINGSIZE];      /* what pico_getResourceName() writes into */
    pico_getResourceName(s_sys, s_rta, (char *)tan);
    pico_getResourceName(s_sys, s_rsg, (char *)sgn);
    if ((r = pico_createVoiceDefinition(s_sys, VOICE)) || (r = pico_addResourceToVoiceDefinition(s_sys, VOICE, tan)) ||
        (r = pico_addResourceToVoiceDefinition(s_sys, VOICE, sgn)) || (r = pico_newEngine(s_sys, VOICE, &s_eng)))
        goto fail;
    snprintf(s_have, sizeof s_have, "%s", code);
    ESP_LOGI(TAG, "voice %s up in %lld ms (%ld + %ld KB from the card)", code,
             (long long)(esp_timer_get_time() - t0) / 1000, nta / 1024, nsg / 1024);
    return true;
fail:
    ESP_LOGE(TAG, "voice %s: PicoTTS error %d", code, r);
    voice_free();
    return false;
}

/* Out with what a voice cannot say well: Markdown's marks and emoji. */
static int clean_text(char *t)
{
    int w = 0;
    const int len = (int)strlen(t);
    /* against len and not the NUL: a text cut in the middle of an emoji ends
     * short of the 3 or 4 bytes skipped here */
    for (int r = 0; r < len;) {
        unsigned char c = (unsigned char)t[r];
        if (c == '*' || c == '#' || c == '`' || c == '_' || c == '|' || c == '>' || c == '~') {
            r++;
            continue;
        }
        if (c >= 0xF0) {                                /* 4-byte UTF-8: emoji and other pictures */
            r += 4;
            continue;
        }
        if (c == 0xE2 && (unsigned char)t[r + 1] >= 0x98 && (unsigned char)t[r + 1] <= 0x9E) {
            r += 3;                                     /* U+2600..U+27BF: symbols, dingbats */
            continue;
        }
        if (c == 0xEF && (unsigned char)t[r + 1] == 0xB8 && (unsigned char)t[r + 2] == 0x8F) {
            r += 3;                                     /* the emoji variation selector */
            continue;
        }
        t[w++] = t[r++];
    }
    t[w] = 0;
    return w;
}

/* The S3 is slower than the P4 PicoTTS was first measured on: every
 * utterance logs how much audio it made and the time the engine spent on
 * it, waits for the speaker left out. Below 1.0 it speaks faster than real
 * time. */
static void speak(char *text, int len, bool *spk_mine)
{
    const pico_Char *p = (const pico_Char *)text;
    int left = len + 1;                                 /* its NUL ends the text for the engine */
    int16_t buf[256];
    int64_t busy_us = 0, t_step = esp_timer_get_time();
    long samples = 0;
    while (left > 0 && !s_stop) {
        pico_Int16 took = 0;
        if (pico_putTextUtf8(s_eng, p, (pico_Int16)(left > 32000 ? 32000 : left), &took)) break;
        p += took;
        left -= took;
        int st;
        do {
            pico_Int16 bytes = 0, type = 0;
            st = pico_getData(s_eng, buf, sizeof buf, &bytes, &type);
            int64_t now = esp_timer_get_time();
            busy_us += now - t_step;
            t_step = now;
            if (bytes <= 0) continue;
            samples += bytes / 2;
            if (!*spk_mine) {
                if (aos_hal_spk_is_open() || !aos_hal_spk_open(RATE)) {
                    ESP_LOGW(TAG, "the speaker is someone else's: not said");
                    s_stop = true;
                    break;
                }
                *spk_mine = true;
            }
            int n = bytes / 2, off = 0;
            while (off < n && !s_stop) {
                while (aos_hal_spk_queued() > AHEAD && !s_stop) vTaskDelay(pdMS_TO_TICKS(20));
                off += aos_hal_spk_write(buf + off, n - off);
            }
            t_step = esp_timer_get_time();              /* the speaker's waits are not the engine's */
        } while (st == PICO_STEP_BUSY && !s_stop);
        if (st != PICO_STEP_BUSY && st != PICO_STEP_IDLE) break;
    }
    if (s_stop) pico_resetEngine(s_eng, PICO_RESET_SOFT);
    if (samples > 0) {
        long audio_ms = samples * 1000 / RATE;
        ESP_LOGI(TAG, "said %ld ms of audio in %lld ms of engine (%lld%% of real time)",
                 audio_ms, (long long)busy_us / 1000, (long long)busy_us / 10 / audio_ms);
    }
}

static void tts_task(void *arg)
{
    (void)arg;
    int64_t last = esp_timer_get_time();
    bool spk_mine = false;
    for (;;) {
        char *t = NULL, code[8] = "";
        bool prep = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_len) {
            t = s_text;
            s_text = NULL;
            s_len = 0;
            snprintf(code, sizeof code, "%s", s_want);
            s_stop = false;
            s_speaking = true;
        } else if (s_prep) {
            snprintf(code, sizeof code, "%s", s_want);
            prep = true;
        }
        s_prep = false;
        xSemaphoreGive(s_lock);
        if (prep) {                                     /* aos_hal_say_prepare() */
            voice_load(code);
            last = esp_timer_get_time();
            continue;
        }
        if (t) {
            int len = clean_text(t);
            if (voice_load(code)) speak(t, len, &spk_mine);
            free(t);
            last = esp_timer_get_time();
            continue;
        }
        /* nothing more: let the speaker run out, then give it back */
        if (spk_mine) {
            while (aos_hal_spk_queued() > 0 && !s_stop) vTaskDelay(pdMS_TO_TICKS(20));
            aos_hal_spk_close();
            spk_mine = false;
        }
        s_speaking = false;
        if (esp_timer_get_time() - last > (int64_t)IDLE_MS * 1000) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (!s_len) {
                voice_free();
                s_task = NULL;
                xSemaphoreGive(s_lock);
                ESP_LOGI(TAG, "quiet: the voice is let go");
                vTaskDeleteWithCaps(NULL);
                return;
            }
            xSemaphoreGive(s_lock);
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    }
}

bool aos_hal_say_lang(const char *text, const char *lang)
{
    if (!text || !text[0]) return false;
    char code[8];
    if (!lang_code(lang, code, sizeof code) || !aos_hal_say_has(code)) return false;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_len && strcmp(s_want, code)) {                /* another language: the new one wins */
        free(s_text);
        s_text = NULL;
        s_len = 0;
    }
    int n = (int)strlen(text);
    if (s_len + n + 2 > QUEUE_MAX) n = QUEUE_MAX - s_len - 2;
    bool ok = n > 0;
    if (ok) {
        char *b = realloc(s_text, s_len + n + 2);
        if (!b) {
            ok = false;
        } else {
            s_text = b;
            if (s_len) s_text[s_len++] = '\n';
            memcpy(s_text + s_len, text, n);
            s_len += n;
            s_text[s_len] = 0;
            snprintf(s_want, sizeof s_want, "%s", code);
        }
    }
    if (ok && !s_task &&
        xTaskCreatePinnedToCoreWithCaps(tts_task, "tts", 12288, NULL, 3, &s_task, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        s_task = NULL;
        ok = false;
    }
    TaskHandle_t t = s_task;
    xSemaphoreGive(s_lock);
    if (ok && t) xTaskNotifyGive(t);
    return ok;
}

/* The voice into memory ahead of the first word (2-3.5 s from the card):
 * for a face that speaks on a tap. Again while it is in view keeps it
 * there; IDLE_MS after the last call, or the last word, it goes. */
bool aos_hal_say_prepare(const char *lang)
{
    char code[8];
    if (!lang_code(lang, code, sizeof code) || !aos_hal_say_has(code)) return false;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = true;
    if (!s_len) {
        snprintf(s_want, sizeof s_want, "%s", code);
        s_prep = true;
    }
    if (!s_task &&
        xTaskCreatePinnedToCoreWithCaps(tts_task, "tts", 12288, NULL, 3, &s_task, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        s_task = NULL;
        ok = false;
    }
    TaskHandle_t t = s_task;
    xSemaphoreGive(s_lock);
    if (ok && t) xTaskNotifyGive(t);
    return ok;
}

bool aos_hal_say(const char *text)
{
    return aos_hal_say_lang(text, NULL);
}

void aos_hal_say_stop(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    free(s_text);
    s_text = NULL;
    s_len = 0;
    s_stop = true;
    TaskHandle_t t = s_task;
    xSemaphoreGive(s_lock);
    if (t) xTaskNotifyGive(t);
}

bool aos_hal_say_busy(void)
{
    return s_speaking || s_len > 0;
}
