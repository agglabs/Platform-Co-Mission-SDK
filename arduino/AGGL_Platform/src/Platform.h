#pragma once
#include <Arduino.h>

#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

#include "PlatformStorage.h"
#include "PlatformVideo.h"

/**
 * One device in Platform. Describe it in setup(), then call begin() once and loop() all the time.
 * All your functions run inside loop(), never in the background.
 */
class Platform {
public:
  /** What a reading returns: a number, a text or true/false. */
  class Value {
  public:
    template <typename T, typename = std::enable_if_t<std::is_arithmetic<T>::value>>
    Value(T value) { number(double(value), std::is_same<T, bool>::value); }
    Value(const char *text);
    Value(const String &text);
    /** Ready to send. Empty when the sensor gave no number (NAN). */
    const String &json() const { return json_; }

  private:
    void number(double value, bool isSwitch);
    String json_;
  };

private:
  struct Item {
    enum Kind { Reading, Button, Toggle, Slider, Choice, Text } kind;
    int group;
    String name, label, unit, hint, icon, confirm, text;
    std::vector<String> options;
    const char *look = "";
    float min = 0, max = 0, step = 1, value = 0;
    bool remembers = false;
    std::function<Value()> read;
    std::function<void()> press;
    std::function<void(float)> change;
    std::function<void(const String &)> changeText;
  };
  struct Section {
    String name, label, hint;
    bool inSettings = false;
  };

public:
  class Reading {
  public:
    /** A bar from min to max. */
    Reading &progress(float min = 0, float max = 100);
    /** A chart. Platform keeps its history for 30 days. */
    Reading &chart();

  private:
    friend class Platform;
    Item *item = nullptr;
  };

  class Button {
  public:
    /** An icon from cornui.dev. */
    Button &icon(const char *name);
    /** The main button, in white. */
    Button &primary();
    /** A red button. */
    Button &danger();
    /** Asks first, with this text. */
    Button &confirm(const char *text);

  private:
    friend class Platform;
    Item *item = nullptr;
  };

  class Toggle {
  public:
    /** The value after power-on. Off without it. */
    Toggle &start(bool on);
    /** Keeps the last value when the power goes off. */
    Toggle &remember();
    Toggle &hint(const char *text);
    /** Changes it from your code, for example from a button on the board. */
    void set(bool on);
    operator bool() const { return item && item->value != 0; }

  private:
    friend class Platform;
    Item *item = nullptr;
    Platform *device = nullptr;
  };

  class Slider {
  public:
    Slider &unit(const char *text);
    Slider &step(float size);
    /** The value after power-on. The lowest one without it. */
    Slider &start(float value);
    /** Keeps the last value when the power goes off. */
    Slider &remember();
    Slider &hint(const char *text);
    void set(float value);
    float value() const { return item ? item->value : 0; }

  private:
    friend class Platform;
    Item *item = nullptr;
    Platform *device = nullptr;
  };

  /** A list with one option chosen. */
  class Choice {
  public:
    /** The option after power-on. The first one without it. */
    Choice &start(const char *option);
    /** Keeps the last option when the power goes off. */
    Choice &remember();
    Choice &hint(const char *text);
    /** Changes it from your code. An option that is not on the list is ignored. */
    void set(const String &option);
    String value() const { return item ? item->text : String(); }

  private:
    friend class Platform;
    Item *item = nullptr;
    Platform *device = nullptr;
  };

  /** A field for one line of text. */
  class Text {
  public:
    /** The most characters, up to 200. 60 without it. */
    Text &max(int characters);
    /** The text after power-on. Empty without it. */
    Text &start(const char *text);
    /** Keeps the last text when the power goes off. */
    Text &remember();
    Text &hint(const char *text);
    void set(const String &text);
    String value() const { return item ? item->text : String(); }

  private:
    friend class Platform;
    Item *item = nullptr;
    Platform *device = nullptr;
  };

  /** A card with its own title. */
  class Group {
  public:
    Group &hint(const char *text);
    /** Moves the card to the settings of the device. */
    Group &inSettings();
    Reading reading(const char *label, std::function<Value()> read);
    Reading reading(const char *label, const char *unit, std::function<Value()> read);
    Button button(const char *label, std::function<void()> press);
    Toggle toggle(const char *label, std::function<void(bool)> change);
    Slider slider(const char *label, float min, float max, std::function<void(float)> change);
    Choice choice(const char *label, std::vector<String> options,
                  std::function<void(const String &)> change);
    Text text(const char *label, std::function<void(const String &)> change);

  private:
    friend class Platform;
    Platform *device = nullptr;
    int index = -1;
  };

  explicit Platform(const char *name) : name_(name) {}

  /** The network to join. Without it, connect to Wi-Fi yourself. */
  void wifi(const char *name, const char *password = "");
  /** Connects over WS with AES-256 instead of WSS. Needs less memory. */
  void useWs() { plain_ = true; }
  /** Shows a live picture, for example from PlatformCamera::esp32Cam(). */
  void camera(const PlatformVideo &video) { video_ = video; }
  /** Shows the files of the board, for example from PlatformFiles::littleFS(). */
  void files(const PlatformStorage &storage) { storage_ = storage; }
  /**
   * Shows the files and lets you turn on a network drive in the settings of the device, for
   * example networkDrive(PlatformFiles::on(SD)). Nothing is open until you turn it on there.
   */
  void networkDrive(const PlatformStorage &storage, bool available = true) {
    files(storage);
    drive_ = available;
  }
  /** The icon of the device, from cornui.dev. */
  void icon(const char *name) { icon_ = name; }
  /** What it is, in a few words, for example "Garden controller". */
  void label(const char *text) { label_ = text; }

  Reading reading(const char *label, std::function<Value()> read);
  Reading reading(const char *label, const char *unit, std::function<Value()> read);
  Button button(const char *label, std::function<void()> press);
  Toggle toggle(const char *label, std::function<void(bool)> change);
  Slider slider(const char *label, float min, float max, std::function<void(float)> change);
  /** A list, for example choice("Mode", {"Auto", "Eco", "Off"}, setMode). From 2 to 20 options. */
  Choice choice(const char *label, std::vector<String> options,
                std::function<void(const String &)> change);
  Text text(const char *label, std::function<void(const String &)> change);
  Group group(const char *label);

  /** Connects. The key is in Platform, under Add device. It is needed only the first time. */
  void begin(const char *key = "");
  void loop();
  bool online() const;

private:
  Item *add(Item::Kind kind, int group, const char *label);
  Reading addReading(int group, const char *label, const char *unit, std::function<Value()> read);
  Button addButton(int group, const char *label, std::function<void()> press);
  Toggle addToggle(int group, const char *label, std::function<void(bool)> change);
  Slider addSlider(int group, const char *label, float min, float max,
                   std::function<void(float)> change);
  Choice addChoice(int group, const char *label, std::vector<String> options,
                   std::function<void(const String &)> change);
  Text addTextField(int group, const char *label, std::function<void(const String &)> change);
  String freeName(const String &wanted) const;
  void change(Item &item, float value);
  void change(Item &item, const String &text);
  void receive(const char *text);
  void press(const char *name, const char *id);
  void checkLimits() const;
  void sendAbout();
  void sendState();

  PlatformVideo video_;
  PlatformStorage storage_;
  String name_, icon_, label_, wifiName_, wifiPassword_;
  std::vector<std::unique_ptr<Item>> items_;
  std::vector<Section> sections_;
  std::vector<String> done_; // commands that already ran
  bool started_ = false, changed_ = false, plain_ = false, drive_ = false;
  uint32_t sentAt_ = 0;
};
