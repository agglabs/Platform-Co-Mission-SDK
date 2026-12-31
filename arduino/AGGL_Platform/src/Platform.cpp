#include "Platform.h"

#include <Preferences.h>
#include <cJSON.h>
#include <math.h>

#include "PlatformNet.h"

namespace {

constexpr uint32_t STATE_EVERY = 1000;
constexpr size_t MAX_DONE = 8;

// Survives a restart, so a button that restarts the board does not press itself again.
RTC_NOINIT_ATTR char lastCommand[40];

String quote(const String &text) {
  String out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    if (uint8_t(c) < 32) out += ' ';
    else out += c;
  }
  return out + "\"";
}

/** A number without zeros at the end. */
String format(double value, int decimals = 2) {
  if (value == floor(value) && fabs(value) < 1e15) return String((long long)value);
  String text(value, decimals);
  while (text.endsWith("0")) text.remove(text.length() - 1);
  if (text.endsWith(".")) text.remove(text.length() - 1);
  return text == "-0" ? "0" : text;
}

/** "Water level" → "water_level". */
String slug(const char *text) {
  String out;
  for (const char *c = text; *c && out.length() < 32; c++) {
    const char low = *c >= 'A' && *c <= 'Z' ? *c + 32 : *c;
    if ((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9')) out += low;
    else if (out.length() && !out.endsWith("_")) out += '_';
  }
  if (out.endsWith("_")) out.remove(out.length() - 1);
  if (!out.length() || out[0] < 'a') out = "x" + out;
  return out;
}

/** Names in flash have 15 characters at most, so this is a hash. */
String storeKey(const String &name) {
  uint32_t hash = 2166136261u;
  for (const char c : name) hash = (hash ^ uint8_t(c)) * 16777619u;
  return String(hash, HEX);
}

/** Joins ready JSON objects into `"name":[…]`. */
void addList(String &out, const char *name, const String &items) {
  if (items.length()) out += String(",\"") + name + "\":[" + items.substring(1) + "]";
}

/** Cuts a text to this many characters, the same way Platform counts them. */
String cut(const String &text, int max) {
  int count = 0;
  for (size_t i = 0; i < text.length(); i++) {
    const uint8_t c = text[i];
    if ((c & 0xC0) == 0x80) continue; // the rest of a longer character
    count += c >= 0xF0 ? 2 : 1;
    if (count > max) return text.substring(0, i);
  }
  return text;
}

void addText(String &out, const char *name, const String &value) {
  if (value.length()) out += String(",\"") + name + "\":" + quote(value);
}

} // namespace

// ---- Values ----

void Platform::Value::number(double value, bool isSwitch) {
  if (isSwitch) json_ = value ? "true" : "false";
  else if (isfinite(value)) json_ = format(value);
}

Platform::Value::Value(const char *text) : json_(text ? quote(text) : String()) {}
Platform::Value::Value(const String &text) : json_(quote(text)) {}

// ---- What the device has ----

String Platform::freeName(const String &wanted) const {
  String name = wanted;
  for (int n = 2;; n++) {
    bool taken = false;
    for (const auto &item : items_) taken = taken || item->name == name;
    if (!taken) return name;
    name = wanted + "_" + n;
  }
}

Platform::Item *Platform::add(Item::Kind kind, int group, const char *label) {
  if (started_) Serial.printf("Platform: add \"%s\" before begin().\n", label);
  auto item = std::make_unique<Item>();
  item->kind = kind;
  item->group = group;
  item->label = label;
  const String name = slug(label);
  item->name = freeName(group < 0 ? name : (sections_[group].name + "_" + name).substring(0, 36));
  items_.push_back(std::move(item));
  return items_.back().get();
}

Platform::Reading Platform::addReading(int group, const char *label, const char *unit,
                                       std::function<Value()> read) {
  Reading reading;
  reading.item = add(Item::Reading, group, label);
  reading.item->unit = unit;
  reading.item->look = "text";
  reading.item->read = std::move(read);
  return reading;
}

Platform::Button Platform::addButton(int group, const char *label, std::function<void()> press) {
  Button button;
  button.item = add(Item::Button, group, label);
  button.item->look = "outline";
  button.item->press = std::move(press);
  return button;
}

Platform::Toggle Platform::addToggle(int group, const char *label,
                                     std::function<void(bool)> change) {
  Toggle toggle;
  toggle.device = this;
  toggle.item = add(Item::Toggle, group, label);
  toggle.item->max = 1;
  if (change) toggle.item->change = [change](float value) { change(value != 0); };
  return toggle;
}

Platform::Slider Platform::addSlider(int group, const char *label, float min, float max,
                                     std::function<void(float)> change) {
  Slider slider;
  slider.device = this;
  slider.item = add(Item::Slider, group, label);
  slider.item->min = slider.item->value = min;
  slider.item->max = max;
  slider.item->change = std::move(change);
  return slider;
}

Platform::Choice Platform::addChoice(int group, const char *label, std::vector<String> options,
                                     std::function<void(const String &)> change) {
  if (options.size() < 2 || options.size() > 20)
    Serial.printf("Platform: \"%s\" needs from 2 to 20 options.\n", label);
  Choice choice;
  choice.device = this;
  choice.item = add(Item::Choice, group, label);
  for (auto &option : options) option = cut(option, 40);
  if (options.size()) choice.item->text = options[0];
  choice.item->options = std::move(options);
  choice.item->changeText = std::move(change);
  return choice;
}

Platform::Text Platform::addTextField(int group, const char *label,
                                 std::function<void(const String &)> change) {
  Text text;
  text.device = this;
  text.item = add(Item::Text, group, label);
  text.item->max = 60;
  text.item->changeText = std::move(change);
  return text;
}

void Platform::wifi(const char *name, const char *password) {
  wifiName_ = name;
  wifiPassword_ = password;
}

Platform::Reading Platform::reading(const char *label, std::function<Value()> read) {
  return addReading(-1, label, "", std::move(read));
}
Platform::Reading Platform::reading(const char *label, const char *unit,
                                    std::function<Value()> read) {
  return addReading(-1, label, unit, std::move(read));
}
Platform::Button Platform::button(const char *label, std::function<void()> press) {
  return addButton(-1, label, std::move(press));
}
Platform::Toggle Platform::toggle(const char *label, std::function<void(bool)> change) {
  return addToggle(-1, label, std::move(change));
}
Platform::Slider Platform::slider(const char *label, float min, float max,
                                  std::function<void(float)> change) {
  return addSlider(-1, label, min, max, std::move(change));
}
Platform::Choice Platform::choice(const char *label, std::vector<String> options,
                                  std::function<void(const String &)> change) {
  return addChoice(-1, label, std::move(options), std::move(change));
}
Platform::Text Platform::text(const char *label, std::function<void(const String &)> change) {
  return addTextField(-1, label, std::move(change));
}

Platform::Group Platform::group(const char *label) {
  Section section;
  section.label = label;
  const String wanted = slug(label).substring(0, 16);
  section.name = wanted;
  for (int n = 2;; n++) {
    bool taken = section.name == "other"; // Platform uses this one itself
    for (const auto &other : sections_) taken = taken || other.name == section.name;
    if (!taken) break;
    section.name = wanted + "_" + n;
  }
  sections_.push_back(section);
  Group group;
  group.device = this;
  group.index = sections_.size() - 1;
  return group;
}

// ---- Groups ----

Platform::Group &Platform::Group::hint(const char *text) {
  if (device) device->sections_[index].hint = text;
  return *this;
}
Platform::Group &Platform::Group::inSettings() {
  if (device) device->sections_[index].inSettings = true;
  return *this;
}
Platform::Reading Platform::Group::reading(const char *label, std::function<Value()> read) {
  return reading(label, "", std::move(read));
}
Platform::Reading Platform::Group::reading(const char *label, const char *unit,
                                           std::function<Value()> read) {
  return device ? device->addReading(index, label, unit, std::move(read)) : Reading();
}
Platform::Button Platform::Group::button(const char *label, std::function<void()> press) {
  return device ? device->addButton(index, label, std::move(press)) : Button();
}
Platform::Toggle Platform::Group::toggle(const char *label, std::function<void(bool)> change) {
  return device ? device->addToggle(index, label, std::move(change)) : Toggle();
}
Platform::Slider Platform::Group::slider(const char *label, float min, float max,
                                         std::function<void(float)> change) {
  return device ? device->addSlider(index, label, min, max, std::move(change)) : Slider();
}
Platform::Choice Platform::Group::choice(const char *label, std::vector<String> options,
                                         std::function<void(const String &)> change) {
  return device ? device->addChoice(index, label, std::move(options), std::move(change)) : Choice();
}
Platform::Text Platform::Group::text(const char *label,
                                     std::function<void(const String &)> change) {
  return device ? device->addTextField(index, label, std::move(change)) : Text();
}

// ---- Looks and values ----

Platform::Reading &Platform::Reading::progress(float min, float max) {
  if (item) {
    item->look = "progress";
    item->min = min;
    item->max = max;
  }
  return *this;
}
Platform::Reading &Platform::Reading::chart() {
  if (item) item->look = "chart";
  return *this;
}

Platform::Button &Platform::Button::icon(const char *name) {
  if (item) item->icon = name;
  return *this;
}
Platform::Button &Platform::Button::primary() {
  if (item) item->look = "primary";
  return *this;
}
Platform::Button &Platform::Button::danger() {
  if (item) item->look = "destructive";
  return *this;
}
Platform::Button &Platform::Button::confirm(const char *text) {
  if (item) item->confirm = text;
  return *this;
}

Platform::Toggle &Platform::Toggle::start(bool on) {
  if (item) item->value = on;
  return *this;
}
Platform::Toggle &Platform::Toggle::remember() {
  if (item) item->remembers = true;
  return *this;
}
Platform::Toggle &Platform::Toggle::hint(const char *text) {
  if (item) item->hint = text;
  return *this;
}
void Platform::Toggle::set(bool on) {
  if (item) device->change(*item, on);
}

Platform::Slider &Platform::Slider::unit(const char *text) {
  if (item) item->unit = text;
  return *this;
}
Platform::Slider &Platform::Slider::step(float size) {
  if (item && size > 0) item->step = size;
  return *this;
}
Platform::Slider &Platform::Slider::start(float value) {
  if (item) item->value = constrain(value, item->min, item->max);
  return *this;
}
Platform::Slider &Platform::Slider::remember() {
  if (item) item->remembers = true;
  return *this;
}
Platform::Slider &Platform::Slider::hint(const char *text) {
  if (item) item->hint = text;
  return *this;
}
void Platform::Slider::set(float value) {
  if (item) device->change(*item, constrain(value, item->min, item->max));
}

Platform::Choice &Platform::Choice::start(const char *option) {
  if (item) device->change(*item, String(option));
  return *this;
}
Platform::Choice &Platform::Choice::remember() {
  if (item) item->remembers = true;
  return *this;
}
Platform::Choice &Platform::Choice::hint(const char *text) {
  if (item) item->hint = text;
  return *this;
}
void Platform::Choice::set(const String &option) {
  if (item) device->change(*item, option);
}

Platform::Text &Platform::Text::max(int characters) {
  if (item) item->max = constrain(characters, 1, 200);
  return *this;
}
Platform::Text &Platform::Text::start(const char *text) {
  if (item) item->text = text;
  return *this;
}
Platform::Text &Platform::Text::remember() {
  if (item) item->remembers = true;
  return *this;
}
Platform::Text &Platform::Text::hint(const char *text) {
  if (item) item->hint = text;
  return *this;
}
void Platform::Text::set(const String &text) {
  if (item) device->change(*item, text);
}

/** The same for a list and a text. */
void Platform::change(Item &item, const String &wanted) {
  changed_ = true;
  const String text = item.kind == Item::Text ? cut(wanted, item.max) : wanted;
  bool fits = item.kind == Item::Text;
  for (const auto &option : item.options) fits = fits || option == text;
  if (!fits || item.text == text) return;
  item.text = text;
  if (!started_) return; // begin() runs the function
  if (item.remembers) {
    Preferences store;
    if (store.begin("platform_val")) store.putString(storeKey(item.name).c_str(), text);
  }
  if (item.changeText) item.changeText(text);
}

/** Changes a value, runs your function and tells Platform. */
void Platform::change(Item &item, float value) {
  changed_ = true; // Platform waits for an answer, also when nothing changed
  if (item.value == value || !isfinite(value)) return;
  item.value = value;
  if (!started_) return; // begin() runs the function
  if (item.remembers) {
    Preferences store;
    if (store.begin("platform_val")) store.putFloat(storeKey(item.name).c_str(), value);
  }
  if (item.change) item.change(value);
}

// ---- Work ----

void Platform::checkLimits() const {
  int counts[6] = {};
  for (const auto &item : items_) counts[item->kind]++;
  const auto check = [](const char *what, int count, int max) {
    if (count > max) Serial.printf("Platform: %d %s, only the first %d show up.\n", count, what, max);
  };
  check("readings", counts[Item::Reading], 40);
  check("buttons", counts[Item::Button], 20);
  check("settings", counts[Item::Toggle] + counts[Item::Slider] + counts[Item::Choice] + counts[Item::Text],
        40);
  check("groups", sections_.size(), 10);
}

void Platform::begin(const char *key) {
  if (started_) return;
  checkLimits();
  {
    Preferences store;
    const bool ready = store.begin("platform_val");
    for (auto &item : items_) {
      const String key = storeKey(item->name);
      if (item->kind == Item::Text) item->text = cut(item->text, item->max);
      if (!ready || !item->remembers) continue;
      if (item->kind == Item::Choice || item->kind == Item::Text)
        change(*item, store.getString(key.c_str(), item->text));
      else
        item->value = constrain(store.getFloat(key.c_str(), item->value), item->min, item->max);
    }
  }
  if (video_.start && !video_.start()) {
    Serial.println("Platform: the camera does not answer. Check the board and its ribbon cable.");
    video_ = {};
  }
  if (storage_.start && !storage_.start()) {
    Serial.println("Platform: there is no place for files. In Tools, choose a partition scheme "
                   "with SPIFFS or LittleFS.");
    storage_ = {};
  }
  started_ = true;
  // The outputs start with the same values that Platform shows.
  for (auto &item : items_) {
    if (item->change) item->change(item->value);
    if (item->changeText) item->changeText(item->text);
  }
  platformNetBegin({name_, wifiName_, wifiPassword_, key ? key : "", plain_, video_, storage_});
}

bool Platform::online() const { return platformNetOnline(); }

void Platform::loop() {
  if (!started_) return;
  PlatformEvent event;
  while (platformNetReceive(event)) {
    if (event.text) {
      receive(event.text);
      free(event.text);
    } else {
      sendAbout();
      changed_ = true;
    }
  }
  if (!online() || (!changed_ && millis() - sentAt_ < STATE_EVERY)) return;
  sentAt_ = millis();
  changed_ = false;
  sendState();
}

void Platform::receive(const char *text) {
  cJSON *message = cJSON_Parse(text);
  const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(message, "type"));
  if (type && !strcmp(type, "command")) {
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(message, "command"));
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(message, "id"));
    if (name && id && strlen(id) < sizeof(lastCommand)) press(name, id);
  } else if (type && !strcmp(type, "settings")) {
    const cJSON *values = cJSON_GetObjectItem(message, "values");
    for (auto &item : items_) {
      const cJSON *value = cJSON_GetObjectItem(values, item->name.c_str());
      if (item->kind == Item::Toggle && cJSON_IsBool(value)) change(*item, cJSON_IsTrue(value));
      if (item->kind == Item::Slider && cJSON_IsNumber(value))
        change(*item, constrain(float(cJSON_GetNumberValue(value)), item->min, item->max));
      if ((item->kind == Item::Choice || item->kind == Item::Text) && cJSON_IsString(value))
        change(*item, String(cJSON_GetStringValue(value)));
    }
    changed_ = true;
  }
  cJSON_Delete(message);
}

/** Runs a button once. After a lost connection the same command can come again. */
void Platform::press(const char *name, const char *id) {
  bool ran = !strncmp(lastCommand, id, sizeof(lastCommand));
  for (const auto &other : done_) ran = ran || other == id;
  if (!ran) {
    strlcpy(lastCommand, id, sizeof(lastCommand));
    if (done_.size() >= MAX_DONE) done_.erase(done_.begin());
    done_.push_back(id);
    for (auto &item : items_)
      if (item->kind == Item::Button && item->name == name && item->press) item->press();
  }
  platformNetSend(String("{\"type\":\"done\",\"id\":") + quote(id) + "}");
  changed_ = true;
}

void Platform::sendAbout() {
  String groups, readings, commands, settings;
  for (const auto &section : sections_) {
    groups += ",{\"name\":" + quote(section.name) + ",\"label\":" + quote(section.label);
    addText(groups, "hint", section.hint);
    groups += section.inSettings ? ",\"place\":\"settings\"}" : "}";
  }
  for (const auto &item : items_) {
    String &list = item->kind == Item::Reading  ? readings
                   : item->kind == Item::Button ? commands
                                                : settings;
    list += ",{\"name\":" + quote(item->name) + ",\"label\":" + quote(item->label);
    if (item->group >= 0) addText(list, "group", sections_[item->group].name);
    addText(list, "unit", item->unit);
    addText(list, "hint", item->hint);
    addText(list, "icon", item->icon);
    addText(list, "confirm", item->confirm);
    if (item->kind == Item::Reading) addText(list, "view", item->look);
    if (item->kind == Item::Button) addText(list, "variant", item->look);
    if (item->kind == Item::Toggle) list += ",\"type\":\"switch\"";
    if (item->kind == Item::Slider)
      list += ",\"type\":\"range\",\"step\":" + String(item->step, 4);
    if (item->kind == Item::Choice) {
      String options;
      for (const auto &option : item->options) options += "," + quote(option);
      list += ",\"type\":\"select\"";
      addList(list, "options", options);
    }
    if (item->kind == Item::Text) list += ",\"type\":\"text\",\"max\":" + format(item->max);
    if (item->min < item->max && (item->kind == Item::Reading || item->kind == Item::Slider))
      list += ",\"min\":" + format(item->min, 4) + ",\"max\":" + format(item->max, 4);
    list += "}";
  }
  String about = "{\"type\":\"about\",\"device\":\"custom\",\"recordings\":false,\"video\":";
  about += video_.take ? "true" : "false";
  if (storage_.disk) about += drive_ ? ",\"files\":true,\"drive\":true" : ",\"files\":true";
  addText(about, "model", name_);
  addText(about, "serial", platformNetSerial());
  addText(about, "icon", icon_);
  addText(about, "label", label_);
  addList(about, "groups", groups);
  addList(about, "commands", commands);
  addList(about, "settings", settings);
  addList(about, "readings", readings);
  platformNetSend(about + "}");
}

void Platform::sendState() {
  String readings, settings;
  for (const auto &item : items_) {
    if (item->kind == Item::Reading && item->read) {
      const Value value = item->read();
      if (value.json().length()) readings += "," + quote(item->name) + ":" + value.json();
    } else if (item->kind == Item::Toggle) {
      settings += "," + quote(item->name) + (item->value ? ":true" : ":false");
    } else if (item->kind == Item::Slider) {
      settings += "," + quote(item->name) + ":" + format(item->value, 4);
    } else if (item->kind == Item::Choice || item->kind == Item::Text) {
      settings += "," + quote(item->name) + ":" + quote(item->text);
    }
  }
  platformNetSend("{\"type\":\"state\",\"settings\":{" + settings.substring(1) +
                  "},\"readings\":{" + readings.substring(1) + "}}");
}
