#include "identity.h"
#include <windows.h>
#include <shlobj.h>
#include <wincrypt.h>
#include <fstream>
#include <memory>

namespace sailframe {
namespace fs = std::filesystem;
namespace {
DATA_BLOB blob(const std::string& data) {
    return {static_cast<DWORD>(data.size()),
            reinterpret_cast<BYTE*>(const_cast<char*>(data.data()))};
}

struct LocalBytes : DATA_BLOB {
    LocalBytes() : DATA_BLOB{} {}
    ~LocalBytes() {
        if (pbData) {
            SecureZeroMemory(pbData, cbData);
            LocalFree(pbData);
        }
    }
};
} // namespace

std::wstring wide(std::string_view text) {
    if (text.empty()) return {};
    auto convert = [&](wchar_t* dest, int size) {
        return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                   static_cast<int>(text.size()), dest, size);
    };
    const int size = convert(nullptr, 0);
    std::wstring result(size, 0);
    if (!size || convert(result.data(), size) != size) throw std::runtime_error("Invalid UTF-8");
    return result;
}

bool valid_id(std::string_view id) {
    return id.size() == 9 && id.find_first_not_of("0123456789") == id.npos;
}

bool valid_identity(std::string_view value) {
    return value.size() > 10 && value.size() <= 266 && value[9] == '@' &&
           valid_id(value.substr(0, 9)) && value.find_first_of("\r\n\0", 10, 3) == value.npos;
}

fs::path app_directory() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
        throw std::runtime_error("Local app directory unavailable");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(local, CoTaskMemFree);
    return fs::path(local) / L"Sailframe";
}

IdentityStore::IdentityStore(fs::path directory, std::string scope)
    : scope_(std::move(scope)) {
    auto name = scope_;
    for (char& c : name) if (c == ':') c = '_';
    file_ = directory / ("pc-" + name + ".bin");
}

std::string IdentityStore::load() const {
    if (!fs::exists(file_)) return {};
    const auto length = fs::file_size(file_);
    if (!length || length > 8192) throw std::runtime_error("Invalid registration size");

    std::ifstream in(file_, std::ios::binary);
    std::string data(static_cast<size_t>(length), '\0');
    if (!in.read(data.data(), data.size())) throw std::runtime_error("Read registration");
    auto bytes = blob(data), entropy = blob(scope_);
    LocalBytes clear;
    if (!CryptUnprotectData(&bytes, nullptr, &entropy, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &clear))
        throw std::runtime_error("Open registration");
    std::string identity(reinterpret_cast<char*>(clear.pbData), clear.cbData);
    if (!valid_identity(identity)) throw std::runtime_error("Invalid registration");
    return identity;
}

void IdentityStore::save(const std::string& identity) const {
    if (!valid_identity(identity)) throw std::invalid_argument("Invalid registration");
    auto bytes = blob(identity), entropy = blob(scope_);
    LocalBytes encrypted;
    if (!CryptProtectData(&bytes, nullptr, &entropy, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &encrypted))
        throw std::runtime_error("Seal registration");

    fs::create_directories(file_.parent_path());
    auto next = file_;
    next += L".new";
    std::ofstream out(next, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(encrypted.pbData), encrypted.cbData);
    out.close();
    if (!out || !MoveFileExW(next.c_str(), file_.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Save registration");
}
} // namespace sailframe
