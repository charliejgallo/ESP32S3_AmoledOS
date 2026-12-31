/*
 * AmoledOS - startup on the Waveshare ESP32-S3-Touch-AMOLED-1.8 board.
 *
 * app_main() brings the hardware up through the HAL, builds the UI and then
 * settles into a slow loop handing out ticks. All the drawing is done by the
 * LVGL task esp_lvgl_port creates; that is why every access to LVGL objects
 * from here goes between aos_hal_lock()/aos_hal_unlock().
 */
#include "aos_a11y.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include <time.h>

#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_splash.h"
#include "aos_sdr_bank.h"
#include "aos_theme.h"
#include "aos_alarm_ui.h"
#include "aos_apps.h"
#include "aos_dynapp.h"
#include "aos_web.h"
#include "aos_log.h"   /* the log ring the portal serves */
#include "aos_usb.h"   /* the USB PHY mux back on the console at boot */
#include "aos_usb_net.h" /* the USB network counts as a network for the portal */
#include "aos_ble.h"   /* F0: measurement, see docs/HANDOFF-BLE-ANCS.md */
#include "aos_i18n.h"

static const char *TAG = "amoledos";

/* The BOOT button acts as "back"; holding it down goes back to the clock. It
 * is offered to the front app first, which may want it for something else (in
 * a game it is the trigger). It runs in the HAL's background task, so it takes
 * the LVGL lock. */
static bool s_pwr_was_active;
static bool s_pwr_snoozed;      /* this press snoozed an alarm, and only that */

/* What the PMU reports, turned into a toast. The HAL powers off by itself
 * three seconds after CRITICAL; here the screen is lit so the message is
 * seen. */
static void power_cb(aos_power_event_t event, int percent)
{
    char text[64];
    const char *msg = NULL;
    switch (event) {
    case AOS_POWER_USB_IN:      msg = _("USB conectado");                 break;
    case AOS_POWER_USB_OUT:     return;
    case AOS_POWER_CHARGE_DONE: msg = _("Carga completa");                break;
    case AOS_POWER_LOW_BATTERY:
        snprintf(text, sizeof(text), _("Bateria baja: %d%%"), percent);
        msg = text;
        break;
    case AOS_POWER_CRITICAL:    msg = _("Bateria agotada, apagando");     break;
    case AOS_POWER_OVERHEAT:    msg = _("Temperatura alta");              break;
    }
    if (event == AOS_POWER_LOW_BATTERY || event == AOS_POWER_CRITICAL) {
        aos_hal_activity();
    }
    if (msg && aos_hal_lock(500)) {
        aos_ui_toast(msg, event == AOS_POWER_CRITICAL ? 3000 : 1800);
        aos_hal_unlock();
    }
}

/* The night's deep sleep asks here before it goes (aos_hal_esp32.c, "Deep
 * sleep at night"): the alarms live in aos_apps, which the HAL cannot see.
 * The next enabled alarm in the coming two days brings the wake-up forward;
 * the HAL wakes two minutes ahead of it, with a full boot. */
static bool night_guard(int64_t *wake_by)
{
    time_t now = time(NULL);
    struct tm today;
    localtime_r(&now, &today);
    int64_t next = 0;
    for (int i = 0; i < AOS_ALARM_MAX; i++) {
        int minute = -1, days = 0;
        bool enabled = false;
        aos_alarm_get(i, &minute, &enabled, &days);
        if (!enabled || minute < 0) {
            continue;
        }
        for (int d = 0; d < 3; d++) {
            struct tm t = today;
            t.tm_mday += d;
            t.tm_hour = minute / 60;
            t.tm_min  = minute % 60;
            t.tm_sec  = 0;
            t.tm_isdst = -1;
            time_t at = mktime(&t);         /* normalises the day and the weekday */
            if (at > now && (days & (1 << t.tm_wday))) {
                if (!next || at < next) {
                    next = at;
                }
                break;
            }
        }
    }
    time_t snoozed = aos_alarm_snoozed_until();
    if (snoozed > now && (!next || snoozed < next)) {
        next = snoozed;
    }
    if (next && next < *wake_by) {
        *wake_by = next;
    }
    return true;
}

static void button_cb(aos_button_t button, aos_button_action_t action)
{
    /* The power button is the physical screen switch: a click lights the
     * screen if it was off and switches it off if it was on. What it was is
     * remembered at the press, because by the release the HAL may already
     * have lit it. Holding it is the PMU's own power-off; the "long" event
     * at 1.5 s only warns about it. */
    if (button == AOS_BUTTON_PWR) {
        if (aos_alarm_ui_ringing()) {       /* any press snoozes it */
            if (action == AOS_BUTTON_PRESS && aos_hal_lock(500)) {
                aos_alarm_ui_snooze();
                aos_hal_unlock();
                s_pwr_snoozed = true;
            }
            return;
        }
        if (s_pwr_snoozed) {                /* the rest of that same press */
            if (action != AOS_BUTTON_PRESS) {
                s_pwr_snoozed = action == AOS_BUTTON_LONG;
                return;
            }
            s_pwr_snoozed = false;
        }
        if (action == AOS_BUTTON_PRESS) {
            s_pwr_was_active = (aos_hal_display_state() == AOS_DISPLAY_ACTIVE);
        } else if (action == AOS_BUTTON_CLICK) {
            /* Settings > Accessibility > Say the time: two clicks within
             * 700 ms say it out loud. Each click still switches the screen,
             * so the two leave it as it was, and no gesture is taken from
             * anyone. The clicks are timed as they are read, and switching
             * the screen off holds this task some 300 ms: two quick clicks
             * used to arrive 510 ms apart. The main loop says it: here the
             * LVGL lock was missed while the screen woke, and with it the
             * time (2026-12-21). */
            static int64_t s_pwr_last_click;
            int64_t now = (int64_t)aos_hal_uptime_ms();
            if (s_pwr_last_click && now - s_pwr_last_click < 700 && aos_a11y_say_time_on()) {
                s_pwr_last_click = 0;
                aos_a11y_say_time_soon();
            } else {
                s_pwr_last_click = now;
            }
            if (s_pwr_was_active) {
                aos_hal_display_on(false);
            } else {
                aos_hal_activity();
            }
        } else if (action == AOS_BUTTON_LONG) {
            aos_hal_activity();
            if (aos_hal_lock(500)) {
                aos_ui_toast(_("Mantene apretado para apagar"), 2500);
                aos_hal_unlock();
            }
        }
        return;
    }
    if (button != AOS_BUTTON_BOOT) {
        return;
    }
    if (aos_hal_lock(200)) {
        if (!aos_ui_button((int)action)) {
            if (action == AOS_BUTTON_LONG) {
                aos_ui_home();
            } else if (action == AOS_BUTTON_CLICK) {
                aos_ui_back();
            }
        }
        aos_hal_unlock();
    }
}

#if CONFIG_HEAP_TRACING_STANDALONE
#include "esp_heap_trace.h"
/* RAM audit: every allocation from here on keeps its call stack (LEAKS mode
 * drops the record on free, so the buffer holds what is live). 5000 records
 * of ~80 B in PSRAM. Read back by /api/mem. */
#define AUDIT_TRACE_RECORDS 5000
static void audit_trace_start(void)
{
    heap_trace_record_t *buf = heap_caps_calloc(AUDIT_TRACE_RECORDS, sizeof(*buf),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf || heap_trace_init_standalone(buf, AUDIT_TRACE_RECORDS) != ESP_OK ||
        heap_trace_start(HEAP_TRACE_LEAKS) != ESP_OK) {
        ESP_LOGW(TAG, "audit: heap tracing NOT started");
    }
}
#endif

#if CONFIG_HEAP_TRACING_STANDALONE
/* RAM audit builds only: is the .bss placed in PSRAM really backed by PSRAM?
 * E1 died reading a NimBLE global that lives there as NULL right after
 * writing it; this says at boot whether the region is mapped, and proves a
 * write. */
#include "esp_mmu_map.h"
#include "esp_rom_sys.h"
#include "esp_memory_utils.h"
extern uint8_t _ext_ram_bss_start, _ext_ram_bss_end;
EXT_RAM_BSS_ATTR static volatile uint32_t s_audit_probe;
static void audit_psram_bss_check(void)
{
    esp_paddr_t pa = 0;
    mmu_target_t tg = 0;
    esp_err_t r = esp_mmu_vaddr_to_paddr(&_ext_ram_bss_start, &pa, &tg);
    s_audit_probe = 0xA5A5C3C3u;
    esp_rom_printf("AUDIT ext_ram_bss %p..%p external=%d v2p=%d target=%d paddr=0x%x probe=%s\n",
                   &_ext_ram_bss_start, &_ext_ram_bss_end,
                   (int)esp_ptr_external_ram(&_ext_ram_bss_start), (int)r, (int)tg,
                   (unsigned)pa, s_audit_probe == 0xA5A5C3C3u ? "OK" : "LOST");
    esp_mmu_map_dump_mapped_blocks(stdout);
    fflush(stdout);
}
#endif

void app_main(void)
{
#if CONFIG_HEAP_TRACING_STANDALONE
    audit_trace_start();
    audit_psram_bss_check();
#endif
    /* Before anything that stays: the radio's sample bank is kept clear. */
    aos_sdr_bank_boot_hold();
    /* From here on the log is also kept for /registro. */
    aos_log_init();
    /* Second: the USB port back on the console, whatever the last mode was
     * (the mux survives a software reset; docs/USB.md). */
    aos_usb_init();

    ESP_LOGI(TAG, "AmoledOS %s starting up", aos_hal_firmware_version());

    /* If the board restarted by itself, this says why. Without that fact, a
     * spontaneous restart is indistinguishable from a power cut. */
    {
        const char *causa;
        switch (esp_reset_reason()) {
        case ESP_RST_POWERON:  causa = "normal power-on";            break;
        case ESP_RST_SW:       causa = "software restart";       break;
        case ESP_RST_PANIC:    causa = "PANIC (exception)";           break;
        case ESP_RST_TASK_WDT: causa = "WATCHDOG, task hung";   break;
        case ESP_RST_INT_WDT:  causa = "WATCHDOG, interrupts";  break;
        case ESP_RST_WDT:      causa = "chip watchdog";           break;
        case ESP_RST_BROWNOUT: causa = "BROWNOUT (voltage dropped)";  break;
        case ESP_RST_USB:      causa = "USB restart";            break;
        default:               causa = "other";                        break;
        }
        ESP_LOGI(TAG, "boot reason: %s", causa);
    }

    if (!aos_hal_init()) {
        ESP_LOGE(TAG, "hardware initialisation failed");
        return;
    }
    ESP_LOGI(TAG, "board: %s", aos_hal_board_name());

    aos_hal_set_button_cb(button_cb);
    aos_hal_set_power_event_cb(power_cb);
    aos_hal_set_night_guard_cb(night_guard);

    /* The watchfaces that come as modules (v0.15.0, docs/FACES.md): the
     * card's are installed into the flash and every installed one goes into
     * the registry BEFORE the UI exists, so the face chosen is mounted at
     * once, from the flash, with or without a card. */
    if (aos_hal_lock(portMAX_DELAY)) {
        aos_theme_init();       /* LVGL's own first screen is white */
        aos_hal_unlock();
    }
    int faces = aos_dynapp_faces_init();
    ESP_LOGI(TAG, "watchfaces from modules: %d", faces);

    if (aos_hal_lock(portMAX_DELAY)) {
        aos_ui_init();
        aos_apps_register_builtin();
        aos_splash_close();
        aos_hal_unlock();
    }

    /* Dynamic apps: every .so in /sdcard/apps is loaded and registered in the
     * menu as one more app. */
    int loaded = aos_dynapp_scan();
    ESP_LOGI(TAG, "dynamic apps loaded: %d", loaded);

    /* the first switch-on: language, touch, Wi-Fi, time... */
    if (aos_hal_lock(portMAX_DELAY)) {
        aos_setup_check();
        aos_hal_unlock();
    }

    /* This is where the BLE stack will start in phase F5. The F0 measurement
     * script -aos_ble_measure_start()- was left in components/aos_ble/ with
     * nobody calling it: it switches WiFi and the radio off and on to take the
     * figures, which is exactly what you do not want in an everyday watch. It
     * gets plugged back in here when measuring is needed again. See
     * docs/HANDOFF-BLE-ANCS.md section 2.4.
     *
     * With nobody calling it, the linker drops NimBLE's ~217 KB and the
     * firmware weighs what it always did. */

    uint32_t ticks = 0;

    /* An image installed over the air boots ON TRIAL: if nobody confirms it,
     * the bootloader goes back to the previous one at the next restart. The
     * confirmation is below, at 30 s.
     *
     * Why 30 s and not right here: what the trial protects against is an image
     * that compiles and then does not come up -a panic in aos_hal_init(), a
     * watchdog while the .so files load, a screen that never draws-. All of
     * that has already happened or not by the time this loop has been turning
     * for half a minute, so half a minute is the evidence.
     *
     * And why it does NOT wait for the network, which was the first idea: an
     * image is not broken because the router is down. Asking for wifi would
     * roll back a firmware that works perfectly in a house whose internet went
     * out, and the user would never find out why the watch went backwards. */
    bool trial = aos_hal_ota_pending_verify();
    if (trial) {
        ESP_LOGW(TAG, "this image is on trial: it is confirmed at 30 s "
                      "or the bootloader goes back to the previous one");
    }

    while (1) {
        /* 200 ms with the screen lit, a second with it off (each pass is a
         * wake-up of the chip), and at once when the display changes. */
        aos_hal_main_wait();

        if (trial && aos_hal_uptime_ms() >= 30000) {
            aos_hal_ota_mark_valid();
            trial = false;
        }

        /* The portal starts with the network ready, and also with the setup
         * access point up: that is precisely where it is needed. Since the
         * USB branch the network over the cable counts too - measured
         * 2026-09-13: switching WiFi off from the portal over USB took the
         * portal down with it, and with WiFi off there was no way back but
         * the watch's own Settings. */
        /* With no network there is no point leaving the server taking up
         * memory. */
        bool network_up = aos_hal_net_state() == AOS_NET_CONNECTED ||
                          aos_hal_net_ap_active() || aos_usb_net_up();
        if (aos_web_running() && !network_up) {
            aos_web_stop();
            ESP_LOGI(TAG, "web portal off: there is no network");
        }

        if (!aos_web_running() && network_up) {
            if (aos_web_start() == ESP_OK) {
                ESP_LOGI(TAG, "web portal at http://%s/",
                         aos_hal_net_state() == AOS_NET_CONNECTED ? aos_hal_net_ip()
                         : aos_usb_net_up() ? "192.168.7.1" : aos_hal_net_ip());
            }
        }

        /* All that stays is made by now, the portal the last. */
        if (aos_web_running() || aos_hal_uptime_ms() >= 15000) {
            aos_sdr_bank_boot_release();
        }

        if (aos_hal_lock(100)) {
            aos_ui_tick();
            aos_alarm_service_tick();
            aos_update_note_tick();
            aos_a11y_tick();        /* the hourly chime, when it is asked for */
            aos_hal_unlock();

            aos_dynapp_tick();      /* closes the .so files that were left unused */
        }

        /* Diagnostic heartbeat. If the screen stops responding, this line says
         * whether the system is still alive, what state the display is in and
         * whether the touch panel is still reading and detecting fingers. */
        static uint32_t last_beat_ms;
        ++ticks;
        if (aos_hal_uptime_ms() - last_beat_ms >= 3000) {
            last_beat_ms = (uint32_t)aos_hal_uptime_ms();
            uint32_t reads = 0, presses = 0;
            aos_ui_touch_stats(&reads, &presses);
            aos_display_state_t st = aos_hal_display_state();
            aos_ble_tick();
            aos_bt_state_t bt = aos_hal_bt_state();
            ESP_LOGI(TAG, "heartbeat: display=%s touch reads=%lu fingers=%lu "
                          "bt=%s heap_int=%u psram=%u exec=%u",
                     st == AOS_DISPLAY_ACTIVE ? "active" :
                     st == AOS_DISPLAY_AOD    ? "dimmed" : "off",
                     (unsigned long)reads, (unsigned long)presses,
                     bt == AOS_BT_CONNECTED   ? "connected" :
                     bt == AOS_BT_PAIRING     ? "pairing" :
                     bt == AOS_BT_ADVERTISING ? "advertising" : "off",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_EXEC));

            char cargadas[160];
            int n = aos_dynapp_loaded_list(cargadas, sizeof(cargadas));
            if (n > 0) {
                ESP_LOGI(TAG, "  %d .so still loaded (%u K executable "
                              "free): %s", n,
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_EXEC) / 1024),
                         cargadas);
            }
        }
    }
}
