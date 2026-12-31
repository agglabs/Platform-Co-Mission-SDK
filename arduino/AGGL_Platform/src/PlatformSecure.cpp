#include "PlatformSecure.h"

#include <esp_random.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/gcm.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <string.h>

#ifndef AGGL_PLATFORM_KEY // the public key of Platform
#define AGGL_PLATFORM_KEY                                                                         \
  0x6e, 0xbf, 0x6b, 0x28, 0x21, 0xaa, 0x01, 0x19, 0x6e, 0x85, 0xe4, 0x36, 0x8e, 0x83, 0xe0, 0xdc, \
  0xc6, 0x5c, 0xfe, 0x8f, 0x82, 0xcc, 0xba, 0x6f, 0x8f, 0xad, 0x0d, 0x55, 0x20, 0x67, 0xd5, 0x15
#endif

namespace {

constexpr char NAME[] = "AGGL Platform WS 1";
constexpr size_t NAME_LENGTH = sizeof(NAME) - 1;
constexpr uint8_t VERSION = 1;
constexpr size_t TAG = 16, NONCE = 12;
static_assert(PlatformSecure::EXTRA == TAG + 1, "One byte for the kind and the tag");
const uint8_t PLATFORM_KEY[] = {AGGL_PLATFORM_KEY};
static_assert(sizeof(PLATFORM_KEY) == PlatformSecure::KEY, "The key of Platform has 32 bytes");

int randomBytes(void *, unsigned char *out, size_t length) {
  esp_fill_random(out, length);
  return 0;
}

/** The number of the message. A key works for one connection, so it never repeats. */
void nonceOf(uint64_t count, uint8_t nonce[NONCE]) {
  memset(nonce, 0, NONCE);
  for (int i = 0; i < 8; i++) nonce[NONCE - 1 - i] = uint8_t(count >> (8 * i));
}

/** Everything that X25519 needs, freed at the end of a function. */
struct Curve {
  mbedtls_ecp_group group;
  mbedtls_mpi secret, shared;
  mbedtls_ecp_point point;
  Curve() {
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&secret);
    mbedtls_mpi_init(&shared);
    mbedtls_ecp_point_init(&point);
  }
  ~Curve() {
    mbedtls_ecp_point_free(&point);
    mbedtls_mpi_free(&shared);
    mbedtls_mpi_free(&secret);
    mbedtls_ecp_group_free(&group);
  }
  bool load() { return !mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_CURVE25519); }
  /** The secret that only we and the owner of `theirs` can calculate. */
  bool mix(const uint8_t *theirs, uint8_t *out) {
    return !mbedtls_ecp_point_read_binary(&group, &point, theirs, PlatformSecure::KEY) &&
           !mbedtls_ecdh_compute_shared(&group, &shared, &point, &secret, randomBytes, nullptr) &&
           !mbedtls_mpi_write_binary_le(&shared, out, PlatformSecure::KEY);
  }
};

struct Aes {
  mbedtls_gcm_context gcm;
  explicit Aes(const uint8_t *key) {
    mbedtls_gcm_init(&gcm);
    good = !mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
  }
  ~Aes() { mbedtls_gcm_free(&gcm); }
  bool good;
};

} // namespace

PlatformSecure::~PlatformSecure() {
  mbedtls_platform_zeroize(secret_, KEY);
  mbedtls_platform_zeroize(outKey_, KEY);
  mbedtls_platform_zeroize(inKey_, KEY);
}

bool PlatformSecure::begin(uint8_t hello[HELLO]) {
  Curve curve;
  size_t length = 0;
  if (!curve.load() ||
      mbedtls_ecdh_gen_public(&curve.group, &curve.secret, &curve.point, randomBytes, nullptr) ||
      mbedtls_mpi_write_binary_le(&curve.secret, secret_, KEY) ||
      mbedtls_ecp_point_write_binary(&curve.group, &curve.point, MBEDTLS_ECP_PF_UNCOMPRESSED,
                                     &length, own_, KEY) ||
      length != KEY)
    return false;
  hello[0] = VERSION;
  memcpy(hello + 1, own_, KEY);
  return true;
}

bool PlatformSecure::agree(const uint8_t *theirs, size_t length) {
  if (ready_ || length != KEY) return false;
  uint8_t mixed[2 * KEY], keys[2 * KEY], salt[32], names[NAME_LENGTH + 3 * KEY];
  memcpy(names, NAME, NAME_LENGTH);
  memcpy(names + NAME_LENGTH, PLATFORM_KEY, KEY);
  memcpy(names + NAME_LENGTH + KEY, own_, KEY);
  memcpy(names + NAME_LENGTH + 2 * KEY, theirs, KEY);

  Curve curve;
  const mbedtls_md_info_t *sha = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  ready_ = curve.load() && !mbedtls_mpi_read_binary_le(&curve.secret, secret_, KEY) &&
           curve.mix(theirs, mixed) && curve.mix(PLATFORM_KEY, mixed + KEY) &&
           !mbedtls_md(sha, names, sizeof(names), salt) &&
           !mbedtls_hkdf(sha, salt, sizeof(salt), mixed, sizeof(mixed),
                         reinterpret_cast<const uint8_t *>(NAME), NAME_LENGTH, keys, sizeof(keys));
  if (ready_) {
    memcpy(outKey_, keys, KEY);
    memcpy(inKey_, keys + KEY, KEY);
  }
  mbedtls_platform_zeroize(secret_, KEY);
  mbedtls_platform_zeroize(mixed, sizeof(mixed));
  mbedtls_platform_zeroize(keys, sizeof(keys));
  return ready_;
}

bool PlatformSecure::seal(Kind kind, const void *data, size_t length, uint8_t *out) {
  if (!ready_) return false;
  out[0] = kind;
  memcpy(out + 1, data, length);
  uint8_t nonce[NONCE];
  nonceOf(sent_++, nonce);
  Aes aes(outKey_);
  return aes.good && !mbedtls_gcm_crypt_and_tag(&aes.gcm, MBEDTLS_GCM_ENCRYPT, length + 1, nonce,
                                               NONCE, nullptr, 0, out, out, TAG, out + length + 1);
}

bool PlatformSecure::open(const uint8_t *data, size_t length, std::vector<uint8_t> &text) {
  if (!ready_ || length <= TAG) return false;
  const size_t size = length - TAG;
  std::vector<uint8_t> body(size);
  uint8_t nonce[NONCE];
  nonceOf(received_++, nonce);
  Aes aes(inKey_);
  if (!aes.good || mbedtls_gcm_auth_decrypt(&aes.gcm, size, nonce, NONCE, nullptr, 0, data + size,
                                            TAG, data, body.data()) ||
      body[0] != Text)
    return false;
  text.assign(body.begin() + 1, body.end());
  return true;
}
