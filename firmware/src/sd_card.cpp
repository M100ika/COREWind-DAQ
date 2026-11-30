#include "sd_card.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <esp_task_wdt.h>
#include <ff.h>

#include <atomic>
#include <cstdio>

#include "app_config.h"
#include "sys_state.h"

namespace sdcard {

namespace {

SPIClass g_spi(FSPI);
SemaphoreHandle_t g_lock = nullptr;
SemaphoreHandle_t g_info_mutex = nullptr;
std::atomic<bool> g_mounted{false};
std::atomic<int> g_downloads{0};
bool g_unmount_pending = false;  // guarded by g_lock
int g_fat_drive = -1;            // guarded by g_lock
Info g_info;
uint8_t g_sector[512];

// The Arduino SD library does not expose its FatFs drive number. Unmounted
// drives answer FR_NOT_ENABLED at once; the card's drive has /sessions.
int detectFatDrive() {
  for (int d = 0; d < FF_VOLUMES; ++d) {
    char dir[24];
    snprintf(dir, sizeof(dir), "%d:/sessions", d);
    FILINFO fi;
    if (f_stat(dir, &fi) == FR_OK) return d;
  }
  return -1;
}

void setInfo(const Info& i) {
  xSemaphoreTake(g_info_mutex, portMAX_DELAY);
  g_info = i;
  xSemaphoreGive(g_info_mutex);
}

}  // namespace

void begin() {
  g_lock = xSemaphoreCreateRecursiveMutex();
  g_info_mutex = xSemaphoreCreateMutex();
  g_spi.begin(cfg::kPinSdSck, cfg::kPinSdMiso, cfg::kPinSdMosi, cfg::kPinSdCs);
}

bool mount() {
  if (g_mounted.load()) return true;
  if (g_unmount_pending) return false;
  if (!SD.begin(cfg::kPinSdCs, g_spi, cfg::kSdSpiHz, kVfsRoot, 5, false)) {
    SD.end();
    return false;
  }
  if (SD.cardType() == CARD_NONE) {
    SD.end();
    return false;
  }
  if (!SD.exists("/sessions")) SD.mkdir("/sessions");
  g_fat_drive = detectFatDrive();
  g_mounted.store(true);
  sys::diag().sd_mounts++;
  refreshInfo();
  log_i("SD mounted: %s, %llu MB, FatFs drive %d", cardTypeName(SD.cardType()),
        SD.cardSize() >> 20, g_fat_drive);
  return true;
}

void markFailed() {
  g_mounted.store(false);
  g_unmount_pending = true;
  setInfo(Info());
  completeUnmount();
}

void completeUnmount() {
  if (!g_unmount_pending || g_downloads.load() > 0) return;
  SD.end();
  g_unmount_pending = false;
  g_fat_drive = -1;
}

bool unmountPending() { return g_unmount_pending; }

bool probe() {
  if (!g_mounted.load()) return false;
  return SD.readRAW(g_sector, 0);
}

void refreshInfo() {
  Info i;
  i.mounted = g_mounted.load();
  if (i.mounted) {
    i.card_type = SD.cardType();
    i.card_bytes = SD.cardSize();
    i.total_bytes = SD.totalBytes();
    // usedBytes() -> f_getfree() scans the whole FAT when the FSInfo sector is
    // invalid (seconds on large cards): do it outside the task watchdog.
    const bool subscribed = esp_task_wdt_status(nullptr) == ESP_OK;
    if (subscribed) esp_task_wdt_delete(nullptr);
    i.used_bytes = SD.usedBytes();
    if (subscribed) esp_task_wdt_add(nullptr);
  }
  setInfo(i);
}

int fatDrive() { return g_fat_drive; }

bool mounted() { return g_mounted.load(); }

Info info() {
  xSemaphoreTake(g_info_mutex, portMAX_DELAY);
  Info i = g_info;
  xSemaphoreGive(g_info_mutex);
  i.mounted = g_mounted.load();
  return i;
}

bool vfsPath(const char* rel, char* out, size_t size) {
  const int n = snprintf(out, size, "%s%s", kVfsRoot, rel);
  return n > 0 && static_cast<size_t>(n) < size;
}

void downloadOpened() { g_downloads++; }
void downloadClosed() { g_downloads--; }
int openDownloads() { return g_downloads.load(); }

bool lock(uint32_t timeout_ms) {
  return xSemaphoreTakeRecursive(g_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void unlock() { xSemaphoreGiveRecursive(g_lock); }

const char* cardTypeName(uint8_t t) {
  switch (t) {
    case CARD_MMC: return "MMC";
    case CARD_SD: return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    case CARD_NONE: return "NONE";
    default: return "UNKNOWN";
  }
}

}  // namespace sdcard
