#pragma once
#include <Arduino.h>

#include "PlatformStorage.h"
#include "PlatformVideo.h"

// Wi-Fi, adding to the account and one connection with Platform. It works in its own task,
// so a slow network does not stop your code.

constexpr char PLATFORM_URL[] = "https://platform-api.agglabs.com";
constexpr char PLATFORM_AGENT[] = "aggl-platform-arduino/1.1";

struct PlatformEvent {
  char *text; // a message to free(), or nullptr right after connecting
};

struct PlatformLogin {
  String name, wifiName, wifiPassword, key;
  bool plain = false; // WS with our own encryption instead of WSS
  PlatformVideo video;
  PlatformStorage storage;
};

void platformNetBegin(const PlatformLogin &login);
bool platformNetOnline();
String platformNetSerial();
/** Without a connection it does nothing. `wait` is for a full queue, in milliseconds. */
void platformNetSend(const String &text, uint32_t wait = 0);
bool platformNetReceive(PlatformEvent &event);
