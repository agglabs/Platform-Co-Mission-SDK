#pragma once
#include <LittleFS.h>

#include "PlatformStorage.h"

// Shows files in Platform: device.files(PlatformFiles::littleFS());

namespace PlatformFiles {

/** A disk that already works, for example PlatformFiles::on(SD) after SD.begin(). */
template <typename Disk> PlatformStorage on(Disk &disk) {
  PlatformStorage storage;
  storage.disk = &disk;
  storage.total = [&disk]() -> uint64_t { return disk.totalBytes(); };
  storage.used = [&disk]() -> uint64_t { return disk.usedBytes(); };
  return storage;
}

/** The flash of the board. When there is no LittleFS on it yet, it is formatted. */
inline PlatformStorage littleFS() {
  PlatformStorage storage = on(LittleFS);
  storage.start = [] { return LittleFS.begin(true); };
  return storage;
}

} // namespace PlatformFiles
