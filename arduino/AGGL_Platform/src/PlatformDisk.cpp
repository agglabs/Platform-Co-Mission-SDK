#include "PlatformDisk.h"
#include "PlatformNet.h"

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <vector>

namespace {

constexpr char TEMPORARY[] = "/.platform-"; // unfinished uploads
constexpr int TIMEOUT = 15000;
constexpr int MOST_ITEMS = 300; // in one folder, because the whole list has to fit in memory
constexpr int DEEPEST = 12;     // folders in folders
constexpr size_t PIECE = 4096;
constexpr uint64_t SPARE = 8192; // the file system needs some space for itself

struct Job {
  String id, path, token;
  bool isWrite;
  uint32_t from, size, total;
};

PlatformStorage storage;
QueueHandle_t jobs;

String quote(const String &text) {
  String out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    if (uint8_t(c) < 32) out += ' ';
    else out += c;
  }
  return out + "\"";
}

/** `rest` starts with a comma. */
void answer(const String &id, const String &rest, uint32_t wait = 0) {
  platformNetSend("{\"type\":\"files\",\"id\":" + quote(id) + rest + "}", wait);
}

void refuse(const String &id, const char *reason, uint32_t wait = 0) {
  answer(id, String(",\"error\":\"") + reason + "\"", wait);
}

/** Turns "Photos/a.jpg" into "/Photos/a.jpg". Empty when the path is not allowed. */
String placeOf(const char *path) {
  if (!path) return "";
  if (!*path) return "/";
  const String place = String("/") + path;
  if (place.startsWith(TEMPORARY)) return "";
  int start = 1;
  while (start <= int(place.length())) {
    int end = place.indexOf('/', start);
    if (end < 0) end = place.length();
    const String part = place.substring(start, end);
    if (!part.length() || part == "." || part == ".." || part.indexOf('\\') >= 0) return "";
    start = end + 1;
  }
  return place;
}

/** Every file has its own name for the time of the upload. */
String temporaryOf(const String &place) {
  uint64_t hash = 14695981039346656037ull;
  for (const char c : place) hash = (hash ^ uint8_t(c)) * 1099511628211ull;
  char text[17];
  snprintf(text, sizeof(text), "%08lx%08lx", (unsigned long)(hash >> 32),
           (unsigned long)(hash & 0xffffffff));
  return String(TEMPORARY) + text;
}

bool isFolder(const String &place) {
  if (place == "/") return true;
  if (!storage.disk->exists(place)) return false;
  File file = storage.disk->open(place);
  return file && file.isDirectory();
}

/** The size of a file, or -1 when there is no such file. */
int64_t sizeOf(const String &place) {
  if (!storage.disk->exists(place)) return -1;
  File file = storage.disk->open(place);
  return file && !file.isDirectory() ? int64_t(file.size()) : -1;
}

/** Makes the folder and everything above it. */
bool makeFolders(const String &place) {
  for (int end = place.indexOf('/', 1);; end = place.indexOf('/', end + 1)) {
    const String part = end < 0 ? place : place.substring(0, end);
    if (part.length() > 1 && !isFolder(part) && !storage.disk->mkdir(part)) return false;
    if (end < 0) return true;
  }
}

/** Without the time from the internet the board only knows how long it has been on. */
void addTime(String &out, File &file) {
  const time_t time = file.getLastWrite();
  if (time > 1600000000) out += ",\"time\":" + String((unsigned long)time);
}

void sendList(const String &id, const String &place) {
  if (!isFolder(place)) return refuse(id, "missing");
  File folder = storage.disk->open(place);
  String items;
  int count = 0;
  while (count < MOST_ITEMS) {
    File file = folder.openNextFile();
    if (!file) break;
    String name = file.name();
    name = name.substring(name.lastIndexOf('/') + 1);
    if (place == "/" && ("/" + name).startsWith(TEMPORARY)) continue;
    items += count++ ? ",{\"name\":" : "{\"name\":";
    items += quote(name);
    if (file.isDirectory()) {
      items += ",\"folder\":true";
    } else {
      items += ",\"size\":" + String((unsigned long)file.size());
      addTime(items, file);
    }
    items += "}";
  }
  if (count == MOST_ITEMS) Serial.println("Platform: this folder has too many files to show all.");
  const uint64_t total = storage.total(), used = storage.used();
  answer(id, ",\"items\":[" + items + "],\"free\":" + String(total > used ? total - used : 0) +
                 ",\"total\":" + String(total));
}

void sendInfo(const String &id, const String &place) {
  if (sizeOf(place) < 0) return refuse(id, "missing");
  File file = storage.disk->open(place);
  String rest = ",\"size\":" + String((unsigned long)file.size());
  addTime(rest, file);
  answer(id, rest);
}

/** Deletes a file, or a folder with everything in it. */
bool removeAll(const String &place, int depth = 0) {
  if (!isFolder(place)) return storage.disk->remove(place);
  if (depth >= DEEPEST) return false;
  std::vector<String> names;
  {
    File folder = storage.disk->open(place);
    for (File file = folder.openNextFile(); file; file = folder.openNextFile()) {
      const String name = file.name();
      names.push_back(name.substring(name.lastIndexOf('/') + 1));
    }
  }
  for (const String &name : names)
    if (!removeAll(place + "/" + name, depth + 1)) return false;
  return storage.disk->rmdir(place);
}

void movePath(const String &id, const String &from, const String &to) {
  if (from == "/" || to == "/" || !to.length()) return refuse(id, "denied");
  if (!storage.disk->exists(from)) return refuse(id, "missing");
  if (storage.disk->exists(to)) return refuse(id, "taken");
  if (!storage.disk->rename(from, to)) return refuse(id, "failed");
  answer(id, "");
}

void makeFolder(const String &id, const String &place) {
  if (sizeOf(place) >= 0) return refuse(id, "taken");
  if (!makeFolders(place)) return refuse(id, "failed");
  answer(id, "");
}

void removePath(const String &id, const String &place) {
  if (place == "/") return refuse(id, "denied");
  if (storage.disk->exists(place) && !removeAll(place)) return refuse(id, "failed");
  answer(id, "");
}

/** The address where Platform waits for one part of a file. */
esp_http_client_handle_t openPart(const Job &job, esp_http_client_method_t method) {
  const String url = String(PLATFORM_URL) + "/api/device/files/" + job.id;
  esp_http_client_config_t config = {};
  config.url = url.c_str();
  config.user_agent = PLATFORM_AGENT;
  config.method = method;
  config.timeout_ms = TIMEOUT;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.disable_auto_redirect = true;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return nullptr;
  esp_http_client_set_header(client, "Authorization", ("Bearer " + job.token).c_str());
  if (method == HTTP_METHOD_PUT)
    esp_http_client_set_header(client, "Content-Type", "application/octet-stream");
  const int length = method == HTTP_METHOD_PUT ? int(job.size) : 0;
  if (esp_http_client_open(client, length) == ESP_OK) return client;
  esp_http_client_cleanup(client);
  return nullptr;
}

/** Sends a part of a file. Returns nullptr when it worked, or the reason. */
const char *sendPart(const Job &job, char *piece) {
  const int64_t size = sizeOf(job.path);
  if (size < int64_t(job.from) + job.size) return "missing";
  File file = storage.disk->open(job.path);
  if (!file || !file.seek(job.from)) return "failed";
  esp_http_client_handle_t client = openPart(job, HTTP_METHOD_PUT);
  if (!client) return "failed";
  uint32_t left = job.size;
  while (left) {
    const int count = file.read(reinterpret_cast<uint8_t *>(piece), min<uint32_t>(left, PIECE));
    if (count <= 0 || esp_http_client_write(client, piece, count) != count) break;
    left -= count;
  }
  const bool sent = !left && esp_http_client_fetch_headers(client) >= 0 &&
                    esp_http_client_get_status_code(client) == 204;
  esp_http_client_cleanup(client);
  return sent ? nullptr : "failed";
}

/** Downloads a part to the unfinished file. */
const char *takePart(const Job &job, const String &unfinished, char *piece) {
  File file = storage.disk->open(unfinished, job.from ? "r+" : "w");
  if (!file || (job.from && !file.seek(job.from))) return "failed";
  if (!job.size) return nullptr; // an empty file has nothing to download
  esp_http_client_handle_t client = openPart(job, HTTP_METHOD_GET);
  if (!client) return "failed";
  const char *problem = nullptr;
  uint32_t left = job.size;
  if (esp_http_client_fetch_headers(client) < 0 || esp_http_client_get_status_code(client) != 200)
    problem = "failed";
  while (left && !problem) {
    const int count = esp_http_client_read(client, piece, min<uint32_t>(left, PIECE));
    if (count <= 0) problem = "failed";
    else if (file.write(reinterpret_cast<uint8_t *>(piece), count) != size_t(count)) problem = "full";
    else left -= count;
  }
  esp_http_client_cleanup(client);
  file.close(); // the rest goes to the disk now, so check the size after this
  if (!problem && sizeOf(unfinished) < int64_t(job.from) + job.size) problem = "full";
  return problem;
}

/** Saves a part. The file shows up under its name when it is complete. */
const char *savePart(const Job &job, char *piece) {
  fs::FS &disk = *storage.disk;
  const String unfinished = temporaryOf(job.path);
  const uint64_t end = uint64_t(job.from) + job.size;
  if (isFolder(job.path)) return "taken";
  if (job.from) {
    const int64_t saved = sizeOf(unfinished);
    // The same last part can come twice when the first answer was lost.
    if (saved < 0 && end == job.total && sizeOf(job.path) == job.total) return nullptr;
    if (saved < int64_t(job.from)) return "missing";
  } else if (disk.exists(unfinished)) {
    disk.remove(unfinished);
  }
  if (storage.used() + (job.total - job.from) + SPARE > storage.total()) {
    if (disk.exists(unfinished)) disk.remove(unfinished);
    return "full";
  }

  const char *problem = takePart(job, unfinished, piece);
  if (problem) {
    if (!job.from || !strcmp(problem, "full")) disk.remove(unfinished);
    return problem;
  }
  if (end < job.total) return nullptr;

  const int slash = job.path.lastIndexOf('/');
  if (slash > 0 && !makeFolders(job.path.substring(0, slash))) {
    disk.remove(unfinished);
    return "taken";
  }
  // LittleFS replaces the old file by itself. A memory card needs it gone first.
  if (disk.rename(unfinished, job.path)) return nullptr;
  if (disk.exists(job.path)) disk.remove(job.path);
  if (disk.rename(unfinished, job.path)) return nullptr;
  disk.remove(unfinished);
  return "failed";
}

void run(void *) {
  static char piece[PIECE];
  for (;;) {
    Job *job;
    if (!xQueueReceive(jobs, &job, portMAX_DELAY)) continue;
    const char *problem = job->isWrite ? savePart(*job, piece) : sendPart(*job, piece);
    if (problem) refuse(job->id, problem, 2000);
    else if (job->isWrite) answer(job->id, "", 2000);
    // A part that was read is already the answer.
    delete job;
  }
}

/** Reads a whole number that fits in a file of the board. */
bool readNumber(const cJSON *message, const char *name, uint32_t &out) {
  const cJSON *value = cJSON_GetObjectItem(message, name);
  if (!cJSON_IsNumber(value)) return false;
  const double number = cJSON_GetNumberValue(value);
  if (number < 0 || number > 4294967295.0) return false;
  out = uint32_t(number);
  return true;
}

} // namespace

void platformDiskBegin(const PlatformStorage &next) {
  storage = next;
  std::vector<String> old;
  {
    File root = storage.disk->open("/");
    for (File file = root.openNextFile(); file; file = root.openNextFile()) {
      const String name = file.name();
      const String place = "/" + name.substring(name.lastIndexOf('/') + 1);
      if (place.startsWith(TEMPORARY)) old.push_back(place);
    }
  }
  for (const String &place : old) storage.disk->remove(place);
  jobs = xQueueCreate(8, sizeof(Job *));
  xTaskCreatePinnedToCore(run, "platform files", 10240, nullptr, 1, nullptr, 0);
}

void platformDiskReceive(const cJSON *message, const String &token) {
  const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(message, "id"));
  const char *asked = cJSON_GetStringValue(cJSON_GetObjectItem(message, "action"));
  if (!name || !asked) return;
  const String id = name, action = asked;
  const String place = placeOf(cJSON_GetStringValue(cJSON_GetObjectItem(message, "path")));
  if (!place.length()) return refuse(id, "denied");

  if (action == "list") return sendList(id, place);
  if (action == "info") return sendInfo(id, place);
  if (action == "folder") return makeFolder(id, place);
  if (action == "remove") return removePath(id, place);
  if (action == "move")
    return movePath(id, place, placeOf(cJSON_GetStringValue(cJSON_GetObjectItem(message, "to"))));
  if (action != "read" && action != "write") return refuse(id, "failed");

  auto *job = new Job{id, place, token, action == "write", 0, 0, 0};
  const bool isGood = readNumber(message, "from", job->from) &&
                      readNumber(message, "size", job->size) &&
                      (!job->isWrite || readNumber(message, "total", job->total));
  // A file that is too big for the numbers is also too big for the disk.
  if (!isGood || !xQueueSend(jobs, &job, 0)) {
    refuse(id, isGood ? "failed" : "full");
    delete job;
  }
}
