#pragma once
#include <Arduino.h>
#include <FS.h>

#include <functional>

/** Where the files are. Take a ready one from PlatformFiles.h. */
struct PlatformStorage {
  fs::FS *disk = nullptr;
  std::function<bool()> start; // false when it does not work
  std::function<uint64_t()> total, used; // bytes
};
