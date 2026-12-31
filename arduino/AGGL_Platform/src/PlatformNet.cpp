#include "PlatformNet.h"
#include "PlatformDisk.h"
#include "PlatformSecure.h"

#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_transport.h>
#include <esp_transport_ssl.h>
#include <esp_transport_tcp.h>
#include <esp_transport_ws.h>

namespace {

constexpr char HOST[] = "platform-api.agglabs.com";
constexpr char PAIR_URL[] = "https://platform-api.agglabs.com/api/device/pair";
constexpr int TIMEOUT = 10000;
constexpr uint32_t PING_EVERY = 10000;
constexpr uint32_t SILENCE = 25000;
constexpr uint32_t REPEAT_STATE = 2000; // Platform shows a device as offline after 6 s
constexpr size_t MAX_MESSAGE = 8000;
constexpr size_t MAX_PHOTO = 900000;
constexpr uint32_t PHOTO_EVERY = 100;
constexpr uint32_t CAMERA_PAUSE = 5000; // after a photo that did not work

std::atomic<bool> online{false};
std::atomic<int> refused{0};
QueueHandle_t incoming, outgoing;
PlatformLogin login;
Preferences store;
String token;

/** Letters and digits only, so spaces in the key do not matter. */
String cleanKey(const String &text) {
  String out;
  for (const char c : text)
    if (isalnum(uint8_t(c))) out += char(toupper(c));
  return out;
}

void setToken(const String &next) {
  token = next;
  if (next.length()) store.putString("token", next);
  else store.remove("token");
}

void clearOutgoing() {
  char *text;
  while (xQueueReceive(outgoing, &text, 0)) free(text);
}

/** Says each thing once, until it changes. */
void say(const char *text) {
  static String last;
  if (last == text) return;
  last = text;
  Serial.printf("Platform: %s\n", text);
}

bool joinWifi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  static uint32_t triedAt = 0;
  static bool started = false;
  if (!login.wifiName.length()) {
    say("waiting for Wi-Fi.");
  } else if (!started || millis() - triedAt > 15000) {
    started = true;
    triedAt = millis();
    refused = 0;
    WiFi.disconnect(false, false, 1000);
    WiFi.begin(login.wifiName.c_str(),
               login.wifiPassword.length() ? login.wifiPassword.c_str() : nullptr);
    say("joining Wi-Fi.");
  } else if (refused == WIFI_REASON_NO_AP_FOUND) {
    say("this Wi-Fi network was not found. Only 2.4 GHz works on most boards.");
  } else if (refused == WIFI_REASON_AUTH_FAIL || refused == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
             refused == WIFI_REASON_HANDSHAKE_TIMEOUT) {
    say("the Wi-Fi password is wrong.");
  }
  delay(200);
  return false;
}

/** What we say to add the device to an account. Free it with cJSON_free(). */
char *pairMessage(const String &key) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "type", "pair");
  cJSON_AddStringToObject(json, "key", key.c_str());
  cJSON_AddStringToObject(json, "model", login.name.c_str());
  cJSON_AddStringToObject(json, "device", "custom");
  cJSON_AddStringToObject(json, "serial", platformNetSerial().c_str());
  char *text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  return text;
}

/** Saves the token from an answer. */
bool readToken(const char *answer) {
  cJSON *reply = cJSON_Parse(answer);
  const char *next = cJSON_GetStringValue(cJSON_GetObjectItem(reply, "token"));
  const bool good = next && *next;
  if (good) setToken(next);
  cJSON_Delete(reply);
  return good;
}

bool hasNewKey() { return login.key.length() && login.key != store.getString("used", ""); }

/** Trades the key for a token. Returns the HTTP code, or 0 without an answer. */
int pair(const String &key) {
  char *body = pairMessage(key);
  const int length = strlen(body);

  esp_http_client_config_t config = {};
  config.url = PAIR_URL;
  config.user_agent = PLATFORM_AGENT;
  config.method = HTTP_METHOD_POST;
  config.timeout_ms = TIMEOUT;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.disable_auto_redirect = true;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  int code = 0;
  if (client) {
    esp_http_client_set_header(client, "Content-Type", "application/json");
    if (esp_http_client_open(client, length) == ESP_OK &&
        esp_http_client_write(client, body, length) == length &&
        esp_http_client_fetch_headers(client) >= 0) {
      code = esp_http_client_get_status_code(client);
      char answer[513] = {};
      const int size = esp_http_client_read_response(client, answer, sizeof(answer) - 1);
      if (code == 201 && (size <= 0 || !readToken(answer))) code = 0;
    }
    esp_http_client_cleanup(client);
  }
  cJSON_free(body);
  return code;
}

/** Uses a new key. The one that was used before stays in the code and is skipped. */
bool useKey() {
  if (!hasNewKey()) return true;
  say("adding the device to your account.");
  const int code = pair(login.key);
  if (code == 201) {
    say("added.");
  } else if (code == 403) {
    say("this key is wrong or too old. Take a new one in Platform, under Add device.");
  } else {
    say("no answer from Platform, trying again.");
    return false;
  }
  store.putString("used", login.key);
  return true;
}

/** An open connection. With WS it encrypts every message. */
struct Line {
  esp_transport_handle_t ws;
  PlatformSecure *secure; // nullptr with WSS
};

bool sendFrame(esp_transport_handle_t ws, int opcode, const char *data, int length) {
  const auto frame = static_cast<ws_transport_opcodes_t>(opcode | WS_TRANSPORT_OPCODES_FIN);
  return esp_transport_ws_send_raw(ws, frame, data, length, 5000) == length;
}

using Kind = PlatformSecure::Kind;

/** Sends one message. False when the connection does not work any more. */
bool sendMessage(const Line &line, Kind kind, const void *data, size_t length) {
  if (!line.secure) {
    const int opcode = kind == Kind::Text ? WS_TRANSPORT_OPCODES_TEXT : WS_TRANSPORT_OPCODES_BINARY;
    return sendFrame(line.ws, opcode, static_cast<const char *>(data), length);
  }
  const size_t size = length + PlatformSecure::EXTRA;
  uint8_t *sealed = static_cast<uint8_t *>(malloc(size));
  if (!sealed) return kind == Kind::Photo; // the next photo can fit again
  const bool sent = line.secure->seal(kind, data, length, sealed) &&
                    sendFrame(line.ws, WS_TRANSPORT_OPCODES_BINARY,
                              reinterpret_cast<const char *>(sealed), size);
  free(sealed);
  return sent;
}

bool sendText(const Line &line, const char *text) {
  return sendMessage(line, Kind::Text, text, strlen(text));
}

/** Takes and sends one photo. `next` is the time for another one. */
bool sendPhoto(const Line &line, uint32_t &next) {
  next = millis() + PHOTO_EVERY;
  uint8_t *data = nullptr;
  size_t length = 0;
  if (!login.video.take(data, length)) {
    next = millis() + CAMERA_PAUSE;
    say("the camera gave no photo, trying again.");
    return true;
  }
  const bool isJpeg = length > 3 && length < MAX_PHOTO && data[0] == 0xff && data[1] == 0xd8;
  const bool sent = !isJpeg || sendMessage(line, Kind::Photo, data, length);
  if (login.video.release) login.video.release();
  return sent;
}

/** Reads if anyone needs the picture. Other messages change nothing. */
void readLive(const char *text, bool &live) {
  if (!login.video.take || !strstr(text, "\"live\"")) return;
  cJSON *json = cJSON_Parse(text);
  const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(json, "type"));
  if (type && !strcmp(type, "live")) live = cJSON_IsTrue(cJSON_GetObjectItem(json, "on"));
  cJSON_Delete(json);
}

/** Answers a question about files. False when the message is about something else. */
bool readFiles(const char *text) {
  if (!login.storage.disk || !strstr(text, "\"files\"")) return false;
  cJSON *json = cJSON_Parse(text);
  const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(json, "type"));
  const bool found = type && !strcmp(type, "files");
  if (found) platformDiskReceive(json, token);
  cJSON_Delete(json);
  return found;
}

/** Reads the message that Platform sends before it closes an encrypted connection. */
int closedCode(const char *text) {
  if (!strstr(text, "\"closed\"")) return 0;
  cJSON *json = cJSON_Parse(text);
  const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(json, "type"));
  const cJSON *code = cJSON_GetObjectItem(json, "code");
  const int found = type && !strcmp(type, "closed") && cJSON_IsNumber(code) ? code->valueint : 0;
  cJSON_Delete(json);
  return found;
}

/** Talks with Platform until the connection ends. Returns true when the device was removed. */
bool talk(const Line &line) {
  const esp_transport_handle_t ws = line.ws;
  char buffer[1024];
  String state;
  std::vector<uint8_t> message;
  int received = 0;
  uint32_t heardAt = millis(), pingedAt = millis(), sentAt = millis(), photoAt = millis();
  bool live = false;
  if (login.video.take && !sendText(line, "{\"type\":\"video\",\"codec\":\"jpeg\"}")) return false;

  while (WiFi.status() == WL_CONNECTED) {
    char *text;
    while (xQueueReceive(outgoing, &text, 0)) {
      const bool sent = sendText(line, text);
      if (!strncmp(text, "{\"type\":\"state\"", 15)) state = text;
      free(text);
      if (!sent) return false;
      sentAt = millis();
    }
    // Your code can be busy for longer. The last state then keeps the device online.
    if (state.length() && millis() - sentAt > REPEAT_STATE) {
      sentAt = millis();
      if (!sendText(line, state.c_str())) return false;
    }
    if (millis() - pingedAt > PING_EVERY) {
      pingedAt = millis();
      if (!sendFrame(ws, WS_TRANSPORT_OPCODES_PING, nullptr, 0)) return false;
    }
    if (millis() - heardAt > SILENCE) return false;
    if (live && int32_t(millis() - photoAt) >= 0 && !sendPhoto(line, photoAt)) return false;

    const int size = esp_transport_read(ws, buffer, sizeof(buffer), 20);
    if (size < 0) return false;
    const int opcode = esp_transport_ws_get_read_opcode(ws);
    const bool control = opcode == WS_TRANSPORT_OPCODES_PING ||
                         opcode == WS_TRANSPORT_OPCODES_PONG ||
                         opcode == WS_TRANSPORT_OPCODES_CLOSE;
    if (size == 0 && !control) continue;
    heardAt = millis();

    if (opcode == WS_TRANSPORT_OPCODES_CLOSE) {
      const int code = size >= 2 ? (uint8_t(buffer[0]) << 8) | uint8_t(buffer[1]) : 0;
      sendFrame(ws, WS_TRANSPORT_OPCODES_CLOSE, buffer, size >= 2 ? 2 : 0);
      // Without TLS anyone on the way can close it, so only the encrypted message counts.
      return !line.secure && code == 4403;
    }
    if (opcode == WS_TRANSPORT_OPCODES_PING) {
      if (!sendFrame(ws, WS_TRANSPORT_OPCODES_PONG, buffer, size)) return false;
      continue;
    }
    if (opcode == WS_TRANSPORT_OPCODES_PONG) continue;

    // One message can come in several parts.
    message.insert(message.end(), buffer, buffer + size);
    received += size;
    if (message.size() > MAX_MESSAGE) return false;
    if (received < esp_transport_ws_get_read_payload_len(ws)) continue;
    received = 0;
    if (!esp_transport_ws_get_fin_flag(ws)) continue;
    if (line.secure) {
      std::vector<uint8_t> text;
      if (!line.secure->open(message.data(), message.size(), text)) return false;
      message.swap(text);
    }
    message.push_back(0);
    const char *plain = reinterpret_cast<const char *>(message.data());
    if (line.secure) {
      const int code = closedCode(plain);
      if (code) return code == 4401 || code == 4403;
    }
    readLive(plain, live);
    if (readFiles(plain)) {
      message.clear();
      continue;
    }
    PlatformEvent event = {strdup(plain)};
    message.clear();
    if (event.text && !xQueueSend(incoming, &event, pdMS_TO_TICKS(1000))) free(event.text);
  }
  return false;
}

/** Waits for one whole message of the hello. Empty when it did not come. */
std::vector<uint8_t> waitFor(esp_transport_handle_t ws) {
  std::vector<uint8_t> message;
  char buffer[512];
  const uint32_t since = millis();
  while (millis() - since < TIMEOUT && WiFi.status() == WL_CONNECTED) {
    const int size = esp_transport_read(ws, buffer, sizeof(buffer), 100);
    if (size < 0) break;
    if (size == 0 || esp_transport_ws_get_read_opcode(ws) != WS_TRANSPORT_OPCODES_BINARY) continue;
    message.insert(message.end(), buffer, buffer + size);
    if (message.size() > MAX_MESSAGE) break;
    if (int(message.size()) >= esp_transport_ws_get_read_payload_len(ws)) return message;
  }
  return {};
}

/** The next encrypted message of the hello, or an empty text. */
String waitForText(const Line &line) {
  const std::vector<uint8_t> sealed = waitFor(line.ws);
  std::vector<uint8_t> text;
  if (sealed.empty() || !line.secure->open(sealed.data(), sealed.size(), text)) return "";
  text.push_back(0);
  return reinterpret_cast<const char *>(text.data());
}

/** Agrees on the keys, adds the device when the key is new and sends the token. */
bool introduce(const Line &line) {
  uint8_t hello[PlatformSecure::HELLO];
  if (!line.secure->begin(hello) || !sendFrame(line.ws, WS_TRANSPORT_OPCODES_BINARY,
                                               reinterpret_cast<const char *>(hello),
                                               sizeof(hello)))
    return false;
  const std::vector<uint8_t> theirs = waitFor(line.ws);
  if (!line.secure->agree(theirs.data(), theirs.size())) return false;
  if (waitForText(line).indexOf("\"ready\"") < 0) {
    say("this is not Platform, so nothing was sent.");
    return false;
  }

  if (hasNewKey()) {
    say("adding the device to your account.");
    char *text = pairMessage(login.key);
    const bool sent = sendText(line, text);
    cJSON_free(text);
    const String answer = sent ? waitForText(line) : String();
    if (closedCode(answer.c_str()) == 4401) {
      say("this key is wrong or too old. Take a new one in Platform, under Add device.");
      store.putString("used", login.key);
      return false;
    }
    if (!readToken(answer.c_str())) return false;
    store.putString("used", login.key);
    say("added.");
  }
  return sendText(line, (String("{\"type\":\"hello\",\"token\":\"") + token + "\"}").c_str());
}

/** One connection, from start to end. Returns true when it worked. */
bool connect() {
  const bool plain = login.plain;
  const String auth = "Bearer " + token;
  esp_transport_handle_t base = plain ? esp_transport_tcp_init() : esp_transport_ssl_init();
  if (!plain) esp_transport_ssl_crt_bundle_attach(base, esp_crt_bundle_attach);
  esp_transport_handle_t ws = esp_transport_ws_init(base);
  esp_transport_ws_config_t config = {};
  config.ws_path = plain ? "/api/device/ws" : "/api/device/socket";
  config.user_agent = PLATFORM_AGENT;
  config.auth = plain ? nullptr : auth.c_str(); // without TLS the token goes later, encrypted
  config.propagate_control_frames = true;       // code 4403 means that the device was removed
  esp_transport_ws_set_config(ws, &config);

  PlatformSecure secure;
  const Line line = {ws, plain ? &secure : nullptr};
  bool connected = esp_transport_connect(ws, HOST, plain ? 80 : 443, TIMEOUT) >= 0;
  bool removed = !plain && esp_transport_ws_get_upgrade_request_status(ws) == 401;
  if (connected && plain) connected = introduce(line);
  if (connected && !removed) {
    clearOutgoing();
    PlatformEvent hello = {nullptr};
    online = true;
    xQueueSend(incoming, &hello, pdMS_TO_TICKS(1000));
    say("online.");
    removed = talk(line);
    online = false;
    if (!removed) say("connection lost, trying again.");
  }
  esp_transport_close(ws);
  esp_transport_destroy(ws);
  esp_transport_destroy(base);
  if (removed) setToken("");
  return connected;
}

void run(void *) {
  uint32_t pause = 1000;
  for (;;) {
    if (!joinWifi()) continue;
    // With WS the key goes through the encrypted connection.
    if (login.plain || useKey()) {
      if (!token.length() && !(login.plain && hasNewKey())) {
        say("this device is not in your account. Take a key in Platform, under Add device.");
        delay(1000);
        continue;
      }
      if (connect()) pause = 1000;
    }
    delay(pause);
    pause = min<uint32_t>(pause * 2, 30000);
  }
}

} // namespace

void platformNetBegin(const PlatformLogin &next) {
  login = next;
  login.key = cleanKey(login.key);
  incoming = xQueueCreate(16, sizeof(PlatformEvent));
  outgoing = xQueueCreate(16, sizeof(char *));
  store.begin("platform");
  token = store.getString("token", "");
  if (login.storage.disk) platformDiskBegin(login.storage);

  WiFi.mode(WIFI_STA);
  if (login.video.take) WiFi.setSleep(false); // saving power makes the picture stop and jump
  if (login.wifiName.length()) {
    WiFi.persistent(false);
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN); // the strongest access point, not the first one
    WiFi.setAutoReconnect(false);              // joinWifi() does it
    WiFi.onEvent(
        [](WiFiEvent_t, WiFiEventInfo_t info) {
          refused = info.wifi_sta_disconnected.reason;
        },
        ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
  xTaskCreatePinnedToCore(run, "platform", 12288, nullptr, 1, nullptr, 0);
}

bool platformNetOnline() { return online; }

String platformNetSerial() {
  char text[13];
  snprintf(text, sizeof(text), "%012llX", ESP.getEfuseMac());
  return text;
}

void platformNetSend(const String &text, uint32_t wait) {
  if (!online) return;
  char *copy = strdup(text.c_str());
  if (copy && !xQueueSend(outgoing, &copy, pdMS_TO_TICKS(wait))) free(copy);
}

bool platformNetReceive(PlatformEvent &event) {
  return incoming && xQueueReceive(incoming, &event, 0);
}
