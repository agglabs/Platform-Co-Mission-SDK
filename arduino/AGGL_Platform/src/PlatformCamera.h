#pragma once
#include "PlatformVideo.h"

#if !__has_include(<esp_camera.h>)
#error "This board has no camera. Choose an ESP32, ESP32-S2 or ESP32-S3 with one."
#endif
#include <Arduino.h>
#include <esp_camera.h>

// Cameras on popular boards, for device.camera(). Larger photos are sharper, but slower.

namespace PlatformCamera {

/** Any other camera. Set the pins in the config, the rest is ready. */
inline PlatformVideo custom(camera_config_t config, bool flip = false) {
  static camera_fb_t *photo = nullptr;
  PlatformVideo video;
  video.start = [config, flip]() mutable {
    if (!psramFound()) {
      config.fb_location = CAMERA_FB_IN_DRAM;
      config.fb_count = 1;
      config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
      if (config.frame_size > FRAMESIZE_QVGA) config.frame_size = FRAMESIZE_QVGA;
    }
    if (esp_camera_init(&config) != ESP_OK) return false;
    sensor_t *sensor = esp_camera_sensor_get();
    // This sensor is mounted upside down.
    if (sensor && (flip || sensor->id.PID == OV3660_PID)) sensor->set_vflip(sensor, 1);
    return true;
  };
  video.take = [](uint8_t *&data, size_t &length) {
    photo = esp_camera_fb_get();
    if (!photo) return false;
    data = photo->buf;
    length = photo->len;
    return true;
  };
  video.release = [] {
    if (photo) esp_camera_fb_return(photo);
    photo = nullptr;
  };
  return video;
}

/** Everything but the pins. */
inline camera_config_t defaults(framesize_t size) {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = size;
  config.jpeg_quality = 12; // 0 is the best and 63 the worst
  config.fb_count = 2;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.grab_mode = CAMERA_GRAB_LATEST;
  return config;
}

struct Pins {
  int pwdn, reset, xclk, sda, scl, d7, d6, d5, d4, d3, d2, d1, d0, vsync, href, pclk;
};

inline PlatformVideo board(const Pins &pins, framesize_t size, bool flip = false) {
  camera_config_t config = defaults(size);
  config.pin_pwdn = pins.pwdn;
  config.pin_reset = pins.reset;
  config.pin_xclk = pins.xclk;
  config.pin_sccb_sda = pins.sda;
  config.pin_sccb_scl = pins.scl;
  config.pin_d7 = pins.d7;
  config.pin_d6 = pins.d6;
  config.pin_d5 = pins.d5;
  config.pin_d4 = pins.d4;
  config.pin_d3 = pins.d3;
  config.pin_d2 = pins.d2;
  config.pin_d1 = pins.d1;
  config.pin_d0 = pins.d0;
  config.pin_vsync = pins.vsync;
  config.pin_href = pins.href;
  config.pin_pclk = pins.pclk;
  return custom(config, flip);
}

/** ESP32-CAM, also from other makers. */
inline PlatformVideo esp32Cam(framesize_t size = FRAMESIZE_VGA) {
  return board({32, -1, 0, 26, 27, 35, 34, 39, 36, 21, 19, 18, 5, 25, 23, 22}, size);
}
/** Seeed XIAO ESP32S3 Sense. */
inline PlatformVideo xiaoS3(framesize_t size = FRAMESIZE_VGA) {
  return board({-1, -1, 10, 40, 39, 48, 11, 12, 14, 16, 18, 17, 15, 38, 47, 13}, size);
}
/** ESP32-S3-EYE and boards with the same pins. */
inline PlatformVideo s3Eye(framesize_t size = FRAMESIZE_VGA) {
  return board({-1, -1, 15, 4, 5, 16, 17, 18, 12, 10, 8, 9, 11, 6, 7, 13}, size, true);
}

} // namespace PlatformCamera
