// microSD over SPI (GPIO39-42). Mount, health probe and a lock shared by the
// storage task and the web server for directory/metadata access.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sdcard {

constexpr const char* kVfsRoot = "/sd";  // POSIX paths: kVfsRoot + "/sessions/..."

struct Info {
  bool mounted = false;
  uint8_t card_type = 0;  // CARD_NONE/MMC/SD/SDHC
  uint64_t card_bytes = 0;
  uint64_t total_bytes = 0;
  uint64_t used_bytes = 0;
};

void begin();

// All of the following must be called with the lock held.
bool mount();               // refused while a failed mount still waits for unmount
void markFailed();          // stop using the card; unmount once no download is open
void completeUnmount();     // performs a pending unmount when no download is open
bool unmountPending();
bool probe();               // raw sector read
void refreshInfo();         // may scan the FAT: temporarily leaves the task watchdog
int fatDrive();             // FatFs logical drive number of the card, -1 if unknown

bool mounted();
Info info();                // cached

// Builds kVfsRoot + rel into out. Returns false if it does not fit.
bool vfsPath(const char* rel, char* out, size_t size);

// Open web downloads keep FatFs file handles; the card is not unmounted
// while any is open (the handle would dangle and could alias a new file).
void downloadOpened();
void downloadClosed();
int openDownloads();

bool lock(uint32_t timeout_ms);
void unlock();

const char* cardTypeName(uint8_t t);

}  // namespace sdcard
