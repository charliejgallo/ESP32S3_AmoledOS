/* AmoledOS - what an alarm sounds like. See aos_alarm_snd.h. */
#include "aos_alarm_snd.h"
#include "aos_audio.h"
#include "aos_hal.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define BIG_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define BIG_ALLOC(n) malloc(n)
#endif

/* hz 0 is a silence */
typedef struct { uint16_t hz, ms; } note_t;

static const note_t CLASSIC[] = { { 2200, 110 }, { 0, 70 }, { 2200, 110 }, { 0, 70 }, { 2200, 110 },
                                  { 0, 70 }, { 2200, 110 }, { 0, 480 } };
static const note_t BELLS[]   = { { 1319, 520 }, { 1047, 520 }, { 1175, 520 }, { 784, 900 },
                                  { 784, 520 }, { 1175, 520 }, { 1319, 520 }, { 1047, 1100 }, { 0, 700 } };
static const note_t DAWN[]    = { { 523, 260 }, { 659, 260 }, { 784, 260 }, { 1047, 520 }, { 784, 260 },
                                  { 1047, 260 }, { 1319, 760 }, { 0, 420 }, { 587, 260 }, { 698, 260 },
                                  { 880, 260 }, { 1175, 520 }, { 880, 260 }, { 1175, 260 }, { 1397, 760 },
                                  { 0, 900 } };
static const note_t URGENT[]  = { { 1760, 130 }, { 2349, 130 }, { 1760, 130 }, { 2349, 130 }, { 1760, 130 },
                                  { 2349, 130 }, { 0, 260 } };
#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const struct { const note_t *n; int count; } TONES[AOS_ALARM_SND_TONES] = {
    { CLASSIC, LEN(CLASSIC) }, { BELLS, LEN(BELLS) }, { DAWN, LEN(DAWN) }, { URGENT, LEN(URGENT) },
};

#define FILE_RATE   16000
#define FILE_S      20

static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
static volatile bool   s_on;
static volatile uint32_t s_serial;      /* which start() the loader works for */
static int             s_tone, s_note;
static float           s_at, s_phase;   /* seconds into the note; turns */
static int16_t        *s_pcm;           /* the file, at FILE_RATE */
static uint32_t        s_pcm_n;         /* decoded so far */
static bool            s_pcm_all;       /* no more is coming */
static float           s_pcm_at;
static char            s_path[200];

static void load(uint32_t serial)
{
    char path[sizeof s_path];
    pthread_mutex_lock(&s_mux);
    snprintf(path, sizeof path, "%s", s_path);
    pthread_mutex_unlock(&s_mux);

    aos_audio_info_t info = {0};
    aos_audio_t *a = aos_audio_open(path, &info);
    int16_t *chunk = a ? BIG_ALLOC(1152 * 2 * sizeof(int16_t)) : NULL;
    int16_t *pcm = chunk ? BIG_ALLOC(FILE_RATE * FILE_S * sizeof(int16_t)) : NULL;
    bool mine = false;
    pthread_mutex_lock(&s_mux);
    if (serial == s_serial && s_on && pcm) {
        s_pcm = pcm;
        mine = true;
    }
    pthread_mutex_unlock(&s_mux);
    if (!mine) free(pcm);

    if (mine && info.sample_rate && info.channels) {
        /* down to FILE_RATE by the mean of what falls in each sample, up by
         * repeating it: it is an alarm through a speaker of a centimetre */
        uint32_t acc = 0, out = 0, cnt = 0;
        int32_t  sum = 0;
        int n;
        while (mine && out < FILE_RATE * FILE_S && (n = aos_audio_read(a, chunk, 1152)) > 0) {
            pthread_mutex_lock(&s_mux);
            mine = serial == s_serial && s_on;
            for (int i = 0; mine && i < n; i++) {
                sum += info.channels == 2 ? (chunk[2 * i] + chunk[2 * i + 1]) / 2 : chunk[i];
                cnt++;
                acc += FILE_RATE;
                while (acc >= info.sample_rate && out < FILE_RATE * FILE_S) {
                    acc -= info.sample_rate;
                    if (cnt) {
                        s_pcm[out] = (int16_t)(sum / (int32_t)cnt);
                    } else {
                        s_pcm[out] = out ? s_pcm[out - 1] : 0;
                    }
                    out++;
                    sum = 0;
                    cnt = 0;
                }
            }
            if (mine) s_pcm_n = out;
            pthread_mutex_unlock(&s_mux);
        }
    }
    pthread_mutex_lock(&s_mux);
    if (serial == s_serial) {
        s_pcm_all = true;               /* with nothing in it: the tone sounds */
    }
    pthread_mutex_unlock(&s_mux);
    free(chunk);
    aos_audio_close(a);
}

#ifdef ESP_PLATFORM
/* Internal stack, like the player's: it opens files (FATFS) */
static void load_task(void *arg)
{
    load((uint32_t)(uintptr_t)arg);
    vTaskDelete(NULL);
}
static bool load_start(uint32_t serial)
{
    return xTaskCreate(load_task, "aos_almsnd", 6144, (void *)(uintptr_t)serial, 3, NULL) == pdPASS;
}
#else
static void *load_thread(void *arg)
{
    load((uint32_t)(uintptr_t)arg);
    return NULL;
}
static bool load_start(uint32_t serial)
{
    pthread_t th;
    if (pthread_create(&th, NULL, load_thread, (void *)(uintptr_t)serial) != 0) return false;
    pthread_detach(th);
    return true;
}
#endif

/* With the lock. */
static void drop_file(void)
{
    free(s_pcm);
    s_pcm = NULL;
    s_pcm_n = 0;
    s_pcm_at = 0;
}

void aos_alarm_snd_start(int tone, const char *file)
{
    pthread_mutex_lock(&s_mux);
    drop_file();
    s_tone = tone >= 0 && tone < AOS_ALARM_SND_TONES ? tone : 0;
    s_note = 0;
    s_at = s_phase = 0;
    snprintf(s_path, sizeof s_path, "%s", file ? file : "");
    s_pcm_all = !s_path[0];
    uint32_t serial = ++s_serial;
    s_on = true;
    bool want = s_path[0] != 0;
    pthread_mutex_unlock(&s_mux);
    if (want && !load_start(serial)) {
        s_pcm_all = true;
    }
}

void aos_alarm_snd_stop(void)
{
    pthread_mutex_lock(&s_mux);
    s_on = false;
    s_serial++;
    drop_file();
    pthread_mutex_unlock(&s_mux);
}

bool aos_alarm_snd_on(void)
{
    return s_on;
}

static void render_file(int16_t *out, int n, uint32_t rate)
{
    float step = (float)FILE_RATE / (float)rate;
    for (int i = 0; i < n; i++) {
        uint32_t k = (uint32_t)s_pcm_at;
        if (k >= s_pcm_n) {
            if (!s_pcm_all) {           /* the decoder is behind: a silence */
                out[i] = 0;
                continue;
            }
            s_pcm_at = 0;
            k = 0;
        }
        out[i] = s_pcm[k];
        s_pcm_at += step;
    }
}

static void render_tone(int16_t *out, int n, uint32_t rate)
{
    const float dt = 1.0f / (float)rate;
    for (int i = 0; i < n; i++) {
        const note_t *k = &TONES[s_tone].n[s_note];
        float len = (float)k->ms * 0.001f;
        if (k->hz) {
            float t = s_at / len;
            float env = t < 0.04f ? t / 0.04f : expf(-3.5f * (t - 0.04f));
            float ph = 6.2831853f * s_phase;
            out[i] = (int16_t)((sinf(ph) + 0.22f * sinf(3.0f * ph)) * env * 13000.0f);
            s_phase += (float)k->hz * dt;
            if (s_phase >= 1.0f) s_phase -= 1.0f;
        } else {
            out[i] = 0;
        }
        s_at += dt;
        if (s_at >= len) {
            s_at = 0;
            s_phase = 0;
            s_note = (s_note + 1) % TONES[s_tone].count;
        }
    }
}

void aos_alarm_snd_render(int16_t *out, int n, uint32_t rate)
{
    pthread_mutex_lock(&s_mux);
    if (!s_on || !rate) {
        memset(out, 0, (size_t)n * sizeof *out);
    } else if (s_pcm && (s_pcm_n || !s_pcm_all)) {
        render_file(out, n, rate);
    } else if (!s_pcm_all) {
        memset(out, 0, (size_t)n * sizeof *out);    /* the file is being opened */
    } else {
        render_tone(out, n, rate);
    }
    pthread_mutex_unlock(&s_mux);
}
