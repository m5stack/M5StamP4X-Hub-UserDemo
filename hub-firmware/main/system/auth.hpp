#pragma once

#include <mutex>
#include <string>
#include <vector>

namespace hub {

// Admin password check, bearer sessions, and persistent API token.
// The stored password form is "sha256$<salt hex>$<digest hex>".
// Up to kMaxSessions ephemeral login tokens are valid at once alongside one
// persistent NVS apiToken for external HTTP automation.
class AuthService {
public:
    static constexpr size_t kMaxSessions = 8;
    // Used while no password hash is stored (new device or after factory reset).
    static constexpr const char* kDefaultPassword = "12345678";

    void setStored(const std::string& stored);
    void setApiToken(const std::string& apiToken);
    bool usingDefault() const;
    bool allows(const std::string& headerOrToken) const;
    // Returns a new token, or empty if the password is wrong.
    std::string login(const std::string& password);
    // Hash for storing. Caller persists it, then calls setStored().
    static std::string hash(const std::string& password);
    static std::string generateApiToken();
    std::string newSession();
    void clearSessions();

private:
    static std::string tokenOf(const std::string& headerOrToken);
    static bool verify(const std::string& stored, const std::string& password);
    mutable std::mutex mutex_;
    std::string stored_;
    std::string apiToken_;
    std::vector<std::string> tokens_;
};

}  // namespace hub
