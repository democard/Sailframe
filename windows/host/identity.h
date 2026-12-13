#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace sailframe {
bool valid_id(std::string_view id);
bool valid_identity(std::string_view value);
std::wstring wide(std::string_view utf8);

// One Windows account, one signalling endpoint. No imports from other apps.
class IdentityStore {
public:
    IdentityStore(std::filesystem::path directory, std::string scope);
    std::string load() const;
    void save(const std::string& identity) const;
private:
    std::filesystem::path file_;
    std::string scope_;
};
std::filesystem::path app_directory();
} // namespace sailframe
