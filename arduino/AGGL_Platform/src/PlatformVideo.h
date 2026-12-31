#pragma once
#include <stddef.h>
#include <stdint.h>

#include <functional>

/** Where the live picture comes from. For a camera on the board, see PlatformCamera.h. */
struct PlatformVideo {
  /** Turns the camera on. False when it does not work. */
  std::function<bool()> start;
  /** Takes the newest photo, a whole JPEG file in RAM. It runs in the background, not in loop(). */
  std::function<bool(uint8_t *&data, size_t &length)> take;
  /** The photo was sent, so its memory is free again. */
  std::function<void()> release;
};
