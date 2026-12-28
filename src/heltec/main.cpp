// SMK-37 rescue for the Heltec Wireless Tracker V1.1 (ESP32-S3).
//
// The cardputer-synth-rescue flow on this board: the USB host on the OTG pins
// (GPIO20 = D+, GPIO19 = D-) puts the JieLi WL82 into its ROM download mode
// (usbkey.cpp), becomes host (uboot_host.cpp), runs M-Flasher's loader
// (jl.cpp), dumps the whole 1 MiB flash in 64 KiB chunks stashed in our own
// flash, verifies it against the chip's CRC32 and installs the m-bootloader
// rescue image (writer.cpp). The OTG PHY and the USB-Serial-JTAG console share
// the pins, so the dump is streamed over COM3 after a reboot (the dumper's
// stash+restart design), one status line per chunk on the ST7735 and DONE.

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_system.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "heltec_lcd.h"
#include "jl.h"
#include "uboot_host.h"
#include "usbkey.h"
#include "writer.h"

static constexpr uint32_t FLASH_SIZE = 0x100000;
static constexpr uint32_t DUMP_OFF = 0x180000;  // stash in our own flash
static constexpr uint32_t CHUNK = 0x10000;      // 64 KiB, one status line each
static constexpr uint32_t STASHED = 0x444D5244;

static uint8_t chunk[CHUNK];
static volatile bool in_host;  // the failsafe only reboots mid-session

typedef struct {
    uint32_t magic;
    uint32_t crc;
    char stage[24];
} stash_t;
__attribute__((section(".noinit"))) static stash_t st;

#define STAGE(s) snprintf(st.stage, sizeof st.stage, "%s", s)

static void wprog(uint32_t done, uint32_t total) { hlcd::status("WRITE %u/%u", (unsigned)done, (unsigned)total); }

static void vlog(const char *fmt, ...);

static uint32_t g_poll_ms;
static bool poll_log(const usbkey::KeyStats *ks) {
    uint32_t m = millis();
    if (m - g_poll_ms > 1000) {
        g_poll_ms = m;
        vlog("key %lums pk %lu\n", (unsigned long)m, (unsigned long)ks->packets);
    }
    return false;
}

static WiFiUDP udp;
static bool net_up;
static esp_reset_reason_t g_rst;

static void vlog(const char *fmt, ...) {
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    printf("%s", line);
    if (net_up) {
        udp.beginPacket(IPAddress(255, 255, 255, 255), 41234);
        udp.write((const uint8_t *)line, (size_t)n);
        udp.endPacket();
    }
}

// If the host session ever hangs, reboot anyway; the stash decides what the
// second boot does.
static const char *rst_name(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON: return "poweron";
        case ESP_RST_EXT: return "ext";
        case ESP_RST_SW: return "sw";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "intwdt";
        case ESP_RST_TASK_WDT: return "taskwdt";
        case ESP_RST_WDT: return "wdt";
        case ESP_RST_DEEPSLEEP: return "deep";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_SDIO: return "sdio";
        case ESP_RST_USB: return "usb";
        case ESP_RST_JTAG: return "jtag";
        default: return "?";
    }
}

static void failsafe_task(void *) {
    vTaskDelay(pdMS_TO_TICKS(90000));
    // Only a hung host session reboots; an idle NO KEY retry must not.
    if (st.magic != STASHED && in_host) esp_restart();
    vTaskDelete(NULL);
}

// Second boot: the port is alive (the host never ran); stream the stash.
static void stream_dump() {
    printf("JLDUMP %u %08lX\n", (unsigned)FLASH_SIZE, (unsigned long)st.crc);
    fflush(stdout);
    for (uint32_t off = 0; off < FLASH_SIZE; off += CHUNK) {
        esp_flash_read(NULL, chunk, DUMP_OFF + off, CHUNK);
        fwrite(chunk, 1, CHUNK, stdout);
    }
    fflush(stdout);
    hlcd::status("DONE");
    st.magic = 0;
}

// First boot: download mode, host, loader, dump, verify, install.
static void rescue() {
    char err[96];
    // The synth may be off or unplugged: keep asking until it answers.
    for (;;) {
    hlcd::status("Sending UBOOT key");
    usbkey::init();  // takes GPIO19/20 from the USB PHY
    usbkey::KeyStats ks;
    vlog("step key send\n");
    usbkey::KeyResult kr = usbkey::send_key(&ks, 8000, poll_log);
    if (kr == usbkey::TIMEOUT) {
        STAGE("nokey");
        hlcd::status("No keyboard found");
        vlog("no ACK in 8 s\n");
        return;  // synth absent: idle stably instead of retrying
    }
    vlog("key: %d, %lu packets\n", (int)kr, (unsigned long)ks.packets);
    // With the synth unplugged D+ floats and send_key can return
    // DP_HIGH_AT_START; calibrating on a floating line panicked.
    if (kr == usbkey::DP_HIGH_AT_START) {
        // D+ already up: the ROM is in download mode; no key needed.
        vlog("D+ high at start: already in download mode\n");
    }
    if (kr != usbkey::DP_HIGH_AT_START) {
        // calibrate() panics on this build; the ROM trims from the key packets
        // themselves, so go straight to the host.
        vlog("calibration skipped\n");
    }

    hlcd::status("HOST");
    usbkey::bus_float();
    vlog("step host start\n");
    if (!host::start()) {
        STAGE("hosterr");
        hlcd::status("HOST ERR");
        return;
    }
    in_host = true;
    vlog("step wait dev\n");
    uint16_t vid = 0, pid = 0;
    if (!host::wait_device(30000, &vid, &pid, vlog, err, sizeof err)) {
        STAGE("nodev");
        hlcd::status("NO DEV");
        vlog("wait: %s\n", err);
        return;
    }
    vlog("USB %04X:%04X\n", vid, pid);

    jl::Info info;
    vlog("step loader\n");
    if (!jl::start(&info, vlog, err, sizeof err)) {
        STAGE("loader");
        hlcd::status("LOADER ERR");
        vlog("loader: %s\n", err);
        return;
    }
    vlog("loader %s at %08lX, flash %06lX\n", info.loader, (unsigned long)info.loader_addr,
         (unsigned long)info.flash_id);
    hlcd::status("DUMP 0/16");

    uint32_t crc = 0;
    for (uint32_t off = 0; off < FLASH_SIZE; off += CHUNK) {
        if (!jl::read(off, chunk, CHUNK, err, sizeof err)) {
            STAGE("rderr");
            hlcd::status("RD ERR");
            vlog("read 0x%05lX: %s\n", (unsigned long)off, err);
            return;
        }
        crc = jl::crc32_update(crc, chunk, CHUNK);
        esp_flash_write(NULL, chunk, DUMP_OFF + off, CHUNK);
        hlcd::status("DUMP %u/16", (unsigned)(off / CHUNK + 1));
        hlcd::bar((int)(off / CHUNK + 1), 16);
        vlog("step chunk %u\n", (unsigned)(off / CHUNK + 1));
    }

    // Verify: the chip's own CRC32 of the whole flash against what we read.
    uint32_t chip_crc = 0;
    if (!jl::crc32(0, FLASH_SIZE, &chip_crc, err, sizeof err)) {
        STAGE("crcerr");
        hlcd::status("CRC ERR");
        vlog("chip crc: %s\n", err);
        return;
    }
    if (chip_crc != crc) {
        STAGE("crcbad");
        hlcd::status("CRC BAD");
        vlog("crc %08lX vs chip %08lX\n", (unsigned long)crc, (unsigned long)chip_crc);
        return;
    }
    vlog("crc ok %08lX\n", (unsigned long)crc);

    // Install the m-bootloader rescue image on the SMK-37.
    hlcd::status("INSTALL");
    vlog("step install\n");
    const writer::Image &img = writer::image(writer::SMK37);
    writer::Plan plan;
    if (!writer::plan(img, &plan, wprog, err, sizeof err)) {
        STAGE("plan");
        hlcd::status("PLAN ERR");
        vlog("plan: %s\n", err);
        return;
    }
    if (!writer::apply(img, plan, vlog, wprog, err, sizeof err)) {
        STAGE("write");
        hlcd::status("WRITE ERR");
        vlog("apply: %s\n", err);
        return;
    }
    hlcd::status("WRITE OK");
    vlog("installed %s\n", img.name);

    STAGE("stashed");
    st.crc = crc;
    st.magic = STASHED;
    // No reboot: drop the host, hand the pins back to the console, say
    // "plug now" over UDP and with the backlight, then stream the stash.
    host::stop();
    vlog("PLUG NOW\n");
    hlcd::blink(10);
    // The dump also goes out over UDP, so no console is needed at all.
    if (net_up) {
        char hd[32];
        int hn = snprintf(hd, sizeof hd, "DUMPBEGIN %lu\n", (unsigned long)FLASH_SIZE);
        udp.beginPacket(IPAddress(255, 255, 255, 255), 41234);
        udp.write((const uint8_t *)hd, (size_t)hn);
        udp.endPacket();
        for (uint32_t off = 0; off < FLASH_SIZE; off += 4096) {
            esp_flash_read(NULL, chunk, DUMP_OFF + off, 4096);
            udp.beginPacket(IPAddress(255, 255, 255, 255), 41234);
            udp.write(chunk, 4096);
            udp.endPacket();
        }
        udp.beginPacket(IPAddress(255, 255, 255, 255), 41234);
        udp.write((const uint8_t *)"DUMPEND\n", 8);
        udp.endPacket();
    }
    // The console only re-enumerates on a fresh boot; stream then.
    esp_restart();
    }
}

// The session runs with the PHY taken, so the same lines go out over UDP
// while a WiFi STA is up; COM3 stays for the final dump only.
static void net_up_init() {
#ifdef WIFI_SSID
    if (sizeof WIFI_SSID <= 1) return;
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    for (int i = 0; i < 80 && WiFi.status() != WL_CONNECTED; i++) delay(100);
    net_up = WiFi.status() == WL_CONNECTED;
    if (net_up) udp.begin(41235);
    hlcd::status("WIFI %d", (int)WiFi.status());
    vlog("RST %s\n", rst_name(g_rst));
    vlog("wifi status %d ip %s\n", (int)WiFi.status(), WiFi.localIP().toString().c_str());
#endif
}

void setup() {
    // The console is alive only until the host takes the PHY; a banner here
    // (and the stage of the last boot) is what a reader can catch.
    hlcd::init();
    esp_reset_reason_t rr = esp_reset_reason();
    g_rst = rr;
    printf("RST %s\n", rst_name(rr));
    fflush(stdout);
    hlcd::status("RST %s", rst_name(rr));
    hlcd::test_pattern();
    xTaskCreate(failsafe_task, "failsafe", 3072, nullptr, 4, nullptr);
    net_up_init();
}

void loop() {
    static bool ran = false;
    if (ran) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        return;
    }
    ran = true;
    if (st.magic == STASHED)
        stream_dump();
    else
        rescue();
}