#include "auth.hpp"

#include <cstdio>
#include <cstring>

#include "esp_random.h"
#include "psa/crypto.h"

namespace hub {
namespace {

std::string toHex(const uint8_t* data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 15]);
    }
    return out;
}

std::string digestOf(const std::string& salt, const std::string& password)
{
    psa_crypto_init();  // safe to call repeatedly
    uint8_t digest[32] = {};
    // Iterated to make brute force on a stolen NVS dump slower.
    std::string state = salt + password;
    for (int i = 0; i < 2000; ++i) {
        size_t length = 0;
        if (psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t*>(state.data()), state.size(), digest,
                             sizeof(digest), &length) != PSA_SUCCESS) {
            return {};
        }
        state.assign(reinterpret_cast<const char*>(digest), sizeof(digest));
        state += salt;
    }
    return toHex(digest, sizeof(digest));
}

bool constantTimeEqual(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

std::string randomHex(size_t bytes)
{
    std::string raw(bytes, '\0');
    esp_fill_random(raw.data(), bytes);
    return toHex(reinterpret_cast<const uint8_t*>(raw.data()), bytes);
}

}  // namespace

std::string AuthService::hash(const std::string& password)
{
    const std::string salt = randomHex(8);
    return "sha256$" + salt + "$" + digestOf(salt, password);
}

std::string AuthService::generateApiToken()
{
    return "hub_" + randomHex(16);
}

bool AuthService::verify(const std::string& stored, const std::string& password)
{
    const size_t first  = stored.find('$');
    const size_t second = first == std::string::npos ? first : stored.find('$', first + 1);
    if (second == std::string::npos) return false;
    const std::string salt   = stored.substr(first + 1, second - first - 1);
    const std::string expect = stored.substr(second + 1);
    const std::string actual = digestOf(salt, password);
    return !actual.empty() && constantTimeEqual(expect, actual);
}

void AuthService::setStored(const std::string& stored)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (stored != stored_) tokens_.clear();
    stored_ = stored;
}

void AuthService::setApiToken(const std::string& apiToken)
{
    std::lock_guard<std::mutex> lock(mutex_);
    apiToken_ = apiToken;
}

bool AuthService::usingDefault() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stored_.empty();
}

std::string AuthService::tokenOf(const std::string& headerOrToken)
{
    const std::string prefix = "Bearer ";
    if (headerOrToken.rfind(prefix, 0) == 0) return headerOrToken.substr(prefix.size());
    return headerOrToken;
}

bool AuthService::allows(const std::string& headerOrToken) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string token = tokenOf(headerOrToken);
    if (token.empty()) return false;
    if (!apiToken_.empty() && constantTimeEqual(apiToken_, token)) return true;
    for (const std::string& active : tokens_) {
        if (constantTimeEqual(active, token)) return true;
    }
    return false;
}

std::string AuthService::newSession()
{
    const std::string issued = randomHex(24);
    if (tokens_.size() >= kMaxSessions) tokens_.erase(tokens_.begin());
    tokens_.push_back(issued);
    return issued;
}

void AuthService::clearSessions()
{
    std::lock_guard<std::mutex> lock(mutex_);
    tokens_.clear();
}

std::string AuthService::login(const std::string& password)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const bool ok = stored_.empty() ? constantTimeEqual(password, kDefaultPassword) : verify(stored_, password);
    if (!ok) return {};
    return newSession();
}

}  // namespace hub
