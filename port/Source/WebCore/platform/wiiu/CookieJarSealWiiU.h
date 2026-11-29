/*
 * The sealed cookie jar: the whole of cookie.jar.db's image under AES-256-GCM, with a key from
 * HKDF-SHA256 over the console's serial and product code and a fresh salt and nonce at every save.
 * The header, which holds when the file was saved, is the GCM associated data, so a changed byte
 * anywhere fails the open. A copy of the card on a computer or in another console can't be read or
 * used. Someone holding this console and its card still can, since no console-only secret is
 * reachable from an app.
 *
 *   magic "CRJS" | version 1 | saved at, seconds, 8 bytes big-endian | salt 16 | nonce 12 | data | tag 16
 *
 * WEBKIT_COOKIE_JAR_SEAL=1 seals saves; an app opts in by setting it before Biscotti::initialize. A
 * sealed file is opened whatever the switch says, so turning it off writes the next save plain. A
 * sealed file saved longer ago than WEBKIT_COOKIE_JAR_UNUSED_DAYS (30, 0 for never) opens empty.
 * Needs OpenSSL and SQLite's allocator only, so the Mac test runs it as it is.
 */

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <sqlite3.h>
#include <string>

#if defined(__WIIU__)
#include <coreinit/mcp.h>
#endif

namespace WebCore {
namespace CookieJarSealWiiU {

constexpr char magic[4] = { 'C', 'R', 'J', 'S' };
constexpr uint8_t version = 1;
constexpr size_t saltSize = 16;
constexpr size_t nonceSize = 12;
constexpr size_t tagSize = 16;
constexpr size_t headerSize = sizeof(magic) + 1 + 8 + saltSize + nonceSize;
constexpr unsigned defaultUnusedDays = 30;

struct Settings {
    bool seal { false };
    unsigned unusedDays { defaultUnusedDays };
};

// WEBKIT_COOKIE_JAR_SEAL and WEBKIT_COOKIE_JAR_UNUSED_DAYS as getenv answers them.
inline Settings readSettings(const char* seal, const char* unusedDays)
{
    Settings settings;
    settings.seal = seal && !strcmp(seal, "1");
    if (unusedDays && *unusedDays) {
        char* end = nullptr;
        unsigned long days = strtoul(unusedDays, &end, 10);
        if (end && !*end && days <= 3650)
            settings.unusedDays = static_cast<unsigned>(days);
    }
    return settings;
}

inline bool isSealed(const unsigned char* image, sqlite3_int64 size)
{
    return image && size >= static_cast<sqlite3_int64>(sizeof(magic)) && !memcmp(image, magic, sizeof(magic));
}

inline bool deriveKey(const std::string& material, const unsigned char* salt, unsigned char (&key)[32])
{
    static const char info[] = "Biscotti cookie jar";
    EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr);
    if (!context)
        return false;
    size_t length = sizeof(key);
    bool ok = EVP_PKEY_derive_init(context) > 0 && EVP_PKEY_CTX_set_hkdf_md(context, EVP_sha256()) > 0
        && EVP_PKEY_CTX_set1_hkdf_salt(context, salt, saltSize) > 0
        && EVP_PKEY_CTX_set1_hkdf_key(context, reinterpret_cast<const unsigned char*>(material.data()), static_cast<int>(material.size())) > 0
        && EVP_PKEY_CTX_add1_hkdf_info(context, reinterpret_cast<const unsigned char*>(info), static_cast<int>(sizeof(info) - 1)) > 0
        && EVP_PKEY_derive(context, key, &length) > 0 && length == sizeof(key);
    EVP_PKEY_CTX_free(context);
    return ok;
}

// image sealed with material, salt and nonce, stamped savedAt. Memory from sqlite3_malloc, or null.
inline unsigned char* sealWith(const unsigned char* image, sqlite3_int64 size, int64_t savedAt, const std::string& material,
    const unsigned char* salt, const unsigned char* nonce, sqlite3_int64* sealedSize)
{
    *sealedSize = 0;
    unsigned char key[32];
    if (material.empty() || size < 0 || size > 0x7fffffff || !deriveKey(material, salt, key))
        return nullptr;
    sqlite3_int64 total = static_cast<sqlite3_int64>(headerSize) + size + static_cast<sqlite3_int64>(tagSize);
    auto* out = static_cast<unsigned char*>(sqlite3_malloc64(total));
    if (!out) {
        OPENSSL_cleanse(key, sizeof(key));
        return nullptr;
    }
    memcpy(out, magic, sizeof(magic));
    out[sizeof(magic)] = version;
    uint64_t stamp = static_cast<uint64_t>(savedAt);
    for (int i = 0; i < 8; ++i)
        out[sizeof(magic) + 1 + i] = static_cast<unsigned char>(stamp >> (56 - 8 * i));
    memcpy(out + sizeof(magic) + 9, salt, saltSize);
    memcpy(out + sizeof(magic) + 9 + saltSize, nonce, nonceSize);

    EVP_CIPHER_CTX* context = EVP_CIPHER_CTX_new();
    int length = 0;
    int final = 0;
    bool ok = context && EVP_EncryptInit_ex(context, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) > 0
        && EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_IVLEN, nonceSize, nullptr) > 0
        && EVP_EncryptInit_ex(context, nullptr, nullptr, key, nonce) > 0
        && EVP_EncryptUpdate(context, nullptr, &length, out, headerSize) > 0
        && EVP_EncryptUpdate(context, out + headerSize, &length, image, static_cast<int>(size)) > 0
        && EVP_EncryptFinal_ex(context, out + headerSize + length, &final) > 0
        && length + final == size
        && EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_GET_TAG, tagSize, out + headerSize + size) > 0;
    EVP_CIPHER_CTX_free(context);
    OPENSSL_cleanse(key, sizeof(key));
    if (!ok) {
        sqlite3_free(out);
        return nullptr;
    }
    *sealedSize = total;
    return out;
}

// The same with a fresh salt and nonce.
inline unsigned char* seal(const unsigned char* image, sqlite3_int64 size, int64_t savedAt, const std::string& material, sqlite3_int64* sealedSize)
{
    unsigned char salt[saltSize];
    unsigned char nonce[nonceSize];
    *sealedSize = 0;
    if (RAND_bytes(salt, sizeof(salt)) != 1 || RAND_bytes(nonce, sizeof(nonce)) != 1)
        return nullptr;
    return sealWith(image, size, savedAt, material, salt, nonce, sealedSize);
}

enum class Open {
    // Not sealed, left as it was.
    Plain,
    // Sealed, and now the plain image.
    Opened,
    // Sealed, but saved more than unusedDays ago. Freed.
    Unused,
    // Sealed, and there's no key, or no memory or cipher to open it with. Left as it was.
    NoKey,
    // Sealed, but cut short, of another version or changed, or under another console's key. Freed.
    Broken,
};

// When *image (from sqlite3_malloc) is sealed, puts the plain image in its place, or frees it when
// it can't be used. *savedAt gets the file's stamp, or 0.
inline Open open(unsigned char** image, sqlite3_int64* size, int64_t now, const std::string& material, unsigned unusedDays, int64_t* savedAt)
{
    *savedAt = 0;
    if (!isSealed(*image, *size))
        return Open::Plain;
    if (material.empty())
        return Open::NoKey;
    auto drop = [&](Open result) {
        sqlite3_free(*image);
        *image = nullptr;
        *size = 0;
        return result;
    };
    const unsigned char* in = *image;
    if (*size < static_cast<sqlite3_int64>(headerSize + tagSize) || in[sizeof(magic)] != version || *size - headerSize - tagSize > 0x7fffffff)
        return drop(Open::Broken);
    uint64_t stamp = 0;
    for (int i = 0; i < 8; ++i)
        stamp = (stamp << 8) | in[sizeof(magic) + 1 + i];
    const unsigned char* salt = in + sizeof(magic) + 9;
    const unsigned char* nonce = salt + saltSize;
    sqlite3_int64 plainSize = *size - static_cast<sqlite3_int64>(headerSize + tagSize);
    unsigned char key[32];
    // A key or cipher that can't be set up (no memory) is no verdict on the file either. Only the
    // tag check is.
    if (!deriveKey(material, salt, key))
        return Open::NoKey;
    auto* plain = static_cast<unsigned char*>(sqlite3_malloc64(plainSize ? plainSize : 1));
    // No room to open it is no verdict on the file, so it stays as it was and the jar stays off it.
    if (!plain) {
        OPENSSL_cleanse(key, sizeof(key));
        return Open::NoKey;
    }
    unsigned char tag[tagSize];
    memcpy(tag, in + headerSize + plainSize, tagSize);
    EVP_CIPHER_CTX* context = EVP_CIPHER_CTX_new();
    int length = 0;
    int final = 0;
    bool ready = context && EVP_DecryptInit_ex(context, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) > 0
        && EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_IVLEN, nonceSize, nullptr) > 0
        && EVP_DecryptInit_ex(context, nullptr, nullptr, key, nonce) > 0
        && EVP_DecryptUpdate(context, nullptr, &length, in, headerSize) > 0
        && EVP_DecryptUpdate(context, plain, &length, in + headerSize, static_cast<int>(plainSize)) > 0
        && EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_TAG, tagSize, tag) > 0;
    bool ok = ready && EVP_DecryptFinal_ex(context, plain + length, &final) > 0;
    EVP_CIPHER_CTX_free(context);
    OPENSSL_cleanse(key, sizeof(key));
    if (!ok) {
        OPENSSL_cleanse(plain, static_cast<size_t>(plainSize));
        sqlite3_free(plain);
        return ready ? drop(Open::Broken) : Open::NoKey;
    }
    *savedAt = static_cast<int64_t>(stamp);
    // A clock that went back counts as just saved.
    if (unusedDays && now > *savedAt && now - *savedAt > static_cast<int64_t>(unusedDays) * 86400) {
        OPENSSL_cleanse(plain, static_cast<size_t>(plainSize));
        sqlite3_free(plain);
        return drop(Open::Unused);
    }
    sqlite3_free(*image);
    *image = plain;
    *size = plainSize;
    return Open::Opened;
}

// What the jar does after open(): save soon, to seal a plain file, restamp a sealed one, write a
// plain one again with the switch off or write over one that can't be used; or keep off the file,
// when it's sealed and there's no key.
struct Plan {
    bool saveSoon { false };
    bool keepOff { false };
};

inline Plan planFor(Open result, const Settings& settings)
{
    Plan plan;
    switch (result) {
    case Open::Plain:
        plan.saveSoon = settings.seal;
        break;
    case Open::Opened:
    case Open::Unused:
    case Open::Broken:
        plan.saveSoon = true;
        break;
    case Open::NoKey:
        plan.keepOff = true;
        break;
    }
    return plan;
}

// For the log line, never with a value from the file.
inline const char* describe(Open result)
{
    switch (result) {
    case Open::Plain:
        return "plain";
    case Open::Opened:
        return "sealed, opened";
    case Open::Unused:
        return "sealed, unused too long, starting with none";
    case Open::NoKey:
        return "sealed, can't open it now (no console key or no memory), keeping cookies in memory only";
    case Open::Broken:
        return "sealed, but doesn't open (changed, cut short or another console's), starting with none";
    }
    return "";
}

// The image a save writes: sealed when the switch is on, with image freed, or image itself. Null
// when sealing fails or there's no key, with image freed, since a plain save would leak what the
// switch asks to keep sealed.
inline unsigned char* forSave(unsigned char* image, sqlite3_int64* size, int64_t now, const Settings& settings, const std::string& material)
{
    if (!settings.seal)
        return image;
    sqlite3_int64 sealedSize = 0;
    unsigned char* sealed = material.empty() ? nullptr : seal(image, *size, now, material, &sealedSize);
    OPENSSL_cleanse(image, static_cast<size_t>(*size));
    sqlite3_free(image);
    *size = sealed ? sealedSize : 0;
    return sealed;
}

// What the key comes from: the console's product code and serial, empty when MCP gives none.
// Never logged or written.
inline std::string consoleKeyMaterial()
{
    std::string material;
#if defined(__WIIU__)
    int mcp = MCP_Open();
    if (mcp < 0)
        return material;
    alignas(0x40) MCPSysProdSettings product;
    memset(&product, 0, sizeof(product));
    if (MCP_GetSysProdSettings(mcp, &product) == 0) {
        std::string serial(product.serial_id, strnlen(product.serial_id, sizeof(product.serial_id)));
        std::string code(product.code_id, strnlen(product.code_id, sizeof(product.code_id)));
        if (!serial.empty())
            material = "Biscotti cookie jar\n" + code + "\n" + serial;
    }
    OPENSSL_cleanse(&product, sizeof(product));
    MCP_Close(mcp);
#endif
    return material;
}

// The key material, read once on first use.
inline const std::string& keyMaterial()
{
    static const std::string* material = new std::string(consoleKeyMaterial());
    return *material;
}

} // namespace CookieJarSealWiiU
} // namespace WebCore
