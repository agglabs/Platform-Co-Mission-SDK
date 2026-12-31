#pragma once
#include <stddef.h>
#include <stdint.h>

#include <vector>

// Encryption for a connection without TLS. Every connection has new AES-256 keys, made from two
// one-time X25519 keys and from the fixed key of Platform. So the board knows that it talks with
// Platform, and nobody else can read or change a message.

class PlatformSecure {
public:
  static constexpr size_t HELLO = 33;
  static constexpr size_t KEY = 32;

  ~PlatformSecure();
  /** Makes a one-time key. The hello goes to Platform as the first message. */
  bool begin(uint8_t hello[HELLO]);
  /** Makes the keys from the one-time key that Platform sent back. */
  bool agree(const uint8_t *theirs, size_t length);
  static constexpr size_t EXTRA = 17; // how much longer the encrypted message is
  enum Kind : uint8_t { Text = 0, Photo = 1 };
  /** Writes `length` + EXTRA bytes to `out`. */
  bool seal(Kind kind, const void *data, size_t length, uint8_t *out);
  /** False when someone changed, repeated or skipped a message. */
  bool open(const uint8_t *data, size_t length, std::vector<uint8_t> &text);

private:
  uint8_t secret_[KEY] = {}, own_[KEY] = {}, outKey_[KEY] = {}, inKey_[KEY] = {};
  uint64_t sent_ = 0, received_ = 0;
  bool ready_ = false;
};
