#include "autostart.h"
#include <oleauto.h>
#include <shellapi.h>
#include <taskschd.h>
#include <wrl/client.h>
#include <cwchar>
#include <filesystem>
#include <vector>

namespace sailframe {
namespace {
using Microsoft::WRL::ComPtr;

constexpr wchar_t kDefaultSubkey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kDefaultValue[] = L"Sailframe";
constexpr wchar_t kDefaultPrefsSubkey[] = L"Software\\Sailframe";
constexpr wchar_t kSilentValue[] = L"AutostartSilent";
constexpr wchar_t kBypassProxyValue[] = L"BypassProxy";
constexpr wchar_t kTaskFolder[] = L"\\";
constexpr wchar_t kTaskName[] = L"Sailframe";
constexpr wchar_t kTrayArg[] = L"--tray";

struct ComScope {
    HRESULT hr = E_FAIL;
    bool uninit = false;
    bool ok = false;

    ComScope() {
        hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        uninit = (hr == S_OK || hr == S_FALSE);
        ok = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    ~ComScope() {
        if (uninit) CoUninitialize();
    }
};

struct Bstr {
    BSTR value = nullptr;
    Bstr() = default;
    explicit Bstr(const wchar_t* text) : value(text ? SysAllocString(text) : nullptr) {}
    explicit Bstr(const std::wstring& text) : Bstr(text.c_str()) {}
    ~Bstr() { reset(); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    void reset() {
        if (value) {
            SysFreeString(value);
            value = nullptr;
        }
    }
    BSTR* put() {
        reset();
        return &value;
    }
    operator BSTR() const { return value; }
};

VARIANT empty_variant() {
    VARIANT v;
    VariantInit(&v);
    return v;
}

bool is_default_store(HKEY root, const wchar_t* subkey, const wchar_t* value_name) {
    return root == HKEY_CURRENT_USER && subkey && value_name &&
           _wcsicmp(subkey, kDefaultSubkey) == 0 && _wcsicmp(value_name, kDefaultValue) == 0;
}

std::wstring current_user_account() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD len = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    if (!len) {
        CloseHandle(token);
        return {};
    }
    std::vector<BYTE> buffer(len);
    const BOOL ok = GetTokenInformation(token, TokenUser, buffer.data(), len, &len);
    CloseHandle(token);
    if (!ok) return {};

    auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
    wchar_t name[256]{};
    wchar_t domain[256]{};
    DWORD name_len = 256, domain_len = 256;
    SID_NAME_USE use{};
    if (!LookupAccountSidW(nullptr, user->User.Sid, name, &name_len, domain, &domain_len, &use)) {
        return {};
    }
    if (domain[0] != L'\0') return std::wstring(domain) + L"\\" + name;
    return name;
}

bool connect_task_root(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& root) {
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&service))) || !service) {
        return false;
    }
    const VARIANT empty = empty_variant();
    if (FAILED(service->Connect(empty, empty, empty, empty))) return false;
    Bstr folder_path(kTaskFolder);
    return folder_path.value && SUCCEEDED(service->GetFolder(folder_path, &root)) && root;
}

bool reg_autostart_enabled(const std::wstring& target, HKEY root, const wchar_t* subkey,
                           const wchar_t* value_name) {
    const std::wstring silent_cmd = autostart_command(target, true);
    const std::wstring visible_cmd = autostart_command(target, false);
    if (silent_cmd.empty()) return false;

    DWORD bytes = 0;
    LSTATUS status = RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes);
    if (status != ERROR_SUCCESS || bytes < sizeof(wchar_t)) return false;

    std::vector<wchar_t> actual(bytes / sizeof(wchar_t) + 1, L'\0');
    DWORD read_bytes = static_cast<DWORD>(actual.size() * sizeof(wchar_t));
    status = RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, nullptr, actual.data(), &read_bytes);
    if (status != ERROR_SUCCESS) return false;

    return _wcsicmp(actual.data(), silent_cmd.c_str()) == 0 ||
           _wcsicmp(actual.data(), visible_cmd.c_str()) == 0;
}

bool set_reg_autostart(bool enabled, const std::wstring& target, HKEY root, const wchar_t* subkey,
                       const wchar_t* value_name, bool silent) {
    if (!enabled) {
        HKEY key = nullptr;
        LSTATUS open_status = RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &key);
        if (open_status == ERROR_FILE_NOT_FOUND) return true;
        if (open_status != ERROR_SUCCESS) return false;
        LSTATUS del_status = RegDeleteValueW(key, value_name);
        RegCloseKey(key);
        return del_status == ERROR_SUCCESS || del_status == ERROR_FILE_NOT_FOUND;
    }

    const std::wstring command = autostart_command(target, silent);
    if (command.empty()) return false;

    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                     KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return false;

    const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    status = RegSetValueExW(key, value_name, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(command.c_str()), bytes);
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

bool task_autostart_enabled(const std::wstring& target) {
    if (target.empty()) return false;
    ComScope com;
    if (!com.ok) return false;

    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root;
    if (!connect_task_root(service, root)) return false;

    Bstr task_name(kTaskName);
    ComPtr<IRegisteredTask> task;
    if (!task_name.value || FAILED(root->GetTask(task_name, &task)) || !task) return false;

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled)) || enabled != VARIANT_TRUE) return false;

    ComPtr<ITaskDefinition> def;
    if (FAILED(task->get_Definition(&def)) || !def) return false;

    ComPtr<IPrincipal> principal;
    TASK_RUNLEVEL_TYPE run_level = TASK_RUNLEVEL_LUA;
    if (FAILED(def->get_Principal(&principal)) || !principal ||
        FAILED(principal->get_RunLevel(&run_level)) || run_level != TASK_RUNLEVEL_HIGHEST) {
        return false;
    }

    ComPtr<IActionCollection> actions;
    if (FAILED(def->get_Actions(&actions)) || !actions) return false;

    ComPtr<IAction> action;
    if (FAILED(actions->get_Item(1, &action)) || !action) return false;

    ComPtr<IExecAction> exec;
    if (FAILED(action.As(&exec)) || !exec) return false;

    Bstr path, args;
    if (FAILED(exec->get_Path(path.put())) || !path.value) return false;
    if (FAILED(exec->get_Arguments(args.put()))) return false;
    const wchar_t* actual_args = args.value ? args.value : L"";
    return _wcsicmp(path.value, target.c_str()) == 0 &&
           (_wcsicmp(actual_args, kTrayArg) == 0 || actual_args[0] == L'\0');
}

bool set_task_autostart(bool enabled, const std::wstring& target, bool silent) {
    ComScope com;
    if (!com.ok) return false;

    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root;
    if (!connect_task_root(service, root)) return false;

    Bstr task_name(kTaskName);
    if (!task_name.value) return false;

    if (!enabled) {
        const HRESULT hr = root->DeleteTask(task_name, 0);
        return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }

    if (target.empty()) return false;
    const std::wstring account = current_user_account();
    if (account.empty()) return false;

    ComPtr<ITaskDefinition> def;
    if (FAILED(service->NewTask(0, &def)) || !def) return false;

    ComPtr<IRegistrationInfo> reg_info;
    if (SUCCEEDED(def->get_RegistrationInfo(&reg_info)) && reg_info) {
        Bstr desc(L"Sailframe elevated autostart");
        if (desc.value) reg_info->put_Description(desc);
    }

    ComPtr<IPrincipal> principal;
    if (FAILED(def->get_Principal(&principal)) || !principal) return false;
    Bstr user_bstr(account);
    if (!user_bstr.value ||
        FAILED(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN)) ||
        FAILED(principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST)) ||
        FAILED(principal->put_UserId(user_bstr))) {
        return false;
    }

    ComPtr<ITaskSettings> settings;
    if (FAILED(def->get_Settings(&settings)) || !settings) return false;
    Bstr zero_limit(L"PT0S");
    if (FAILED(settings->put_Enabled(VARIANT_TRUE)) ||
        FAILED(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE)) ||
        FAILED(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE)) ||
        FAILED(settings->put_StartWhenAvailable(VARIANT_TRUE)) ||
        FAILED(settings->put_AllowHardTerminate(VARIANT_FALSE)) ||
        FAILED(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW)) ||
        !zero_limit.value ||
        FAILED(settings->put_ExecutionTimeLimit(zero_limit))) {
        return false;
    }

    ComPtr<ITriggerCollection> triggers;
    if (FAILED(def->get_Triggers(&triggers)) || !triggers) return false;
    ComPtr<ITrigger> trigger;
    if (FAILED(triggers->Create(TASK_TRIGGER_LOGON, &trigger)) || !trigger) return false;
    ComPtr<ILogonTrigger> logon;
    if (FAILED(trigger.As(&logon)) || !logon ||
        FAILED(logon->put_UserId(user_bstr)) ||
        FAILED(logon->put_Enabled(VARIANT_TRUE))) {
        return false;
    }

    ComPtr<IActionCollection> actions;
    if (FAILED(def->get_Actions(&actions)) || !actions) return false;
    ComPtr<IAction> action;
    if (FAILED(actions->Create(TASK_ACTION_EXEC, &action)) || !action) return false;
    ComPtr<IExecAction> exec;
    if (FAILED(action.As(&exec)) || !exec) return false;

    Bstr exe_bstr(target), args_bstr(silent ? kTrayArg : L"");
    const std::wstring work_dir = std::filesystem::path(target).parent_path().wstring();
    Bstr work_bstr(work_dir);
    if (!exe_bstr.value || !args_bstr.value ||
        FAILED(exec->put_Path(exe_bstr)) ||
        FAILED(exec->put_Arguments(args_bstr)) ||
        (!work_dir.empty() && (!work_bstr.value || FAILED(exec->put_WorkingDirectory(work_bstr))))) {
        return false;
    }

    const VARIANT empty = empty_variant();
    ComPtr<IRegisteredTask> registered;
    return SUCCEEDED(root->RegisterTaskDefinition(
        task_name, def.Get(), TASK_CREATE_OR_UPDATE, empty, empty,
        TASK_LOGON_INTERACTIVE_TOKEN, empty, &registered));
}
} // namespace

std::wstring current_executable_path() {
    std::wstring buffer(260, L'\0');
    for (;;) {
        DWORD copied = GetModuleFileNameW(nullptr, &buffer[0], static_cast<DWORD>(buffer.size()));
        if (copied == 0) return {};
        if (copied < buffer.size()) {
            buffer.resize(copied);
            return buffer;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buffer.size() >= 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring autostart_command(const std::wstring& exe_path, bool silent) {
    if (exe_path.empty()) return {};
    return silent ? (L"\"" + exe_path + L"\" --tray") : (L"\"" + exe_path + L"\"");
}

bool autostart_silent(HKEY root, const wchar_t* prefs_subkey) {
    DWORD value = 1;
    DWORD bytes = sizeof(value);
    const LSTATUS status = RegGetValueW(
        root, prefs_subkey ? prefs_subkey : kDefaultPrefsSubkey,
        kSilentValue, RRF_RT_REG_DWORD, nullptr, &value, &bytes);
    if (status != ERROR_SUCCESS) return true;
    return value != 0;
}

bool bypass_proxy_enabled(HKEY root, const wchar_t* prefs_subkey) {
    DWORD value = 1;
    DWORD bytes = sizeof(value);
    const LSTATUS status = RegGetValueW(
        root, prefs_subkey ? prefs_subkey : kDefaultPrefsSubkey,
        kBypassProxyValue, RRF_RT_REG_DWORD, nullptr, &value, &bytes);
    if (status != ERROR_SUCCESS) return true;
    return value != 0;
}

bool set_bypass_proxy_pref(bool enabled, HKEY root, const wchar_t* prefs_subkey) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(
        root, prefs_subkey ? prefs_subkey : kDefaultPrefsSubkey,
        0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return false;
    const DWORD raw = enabled ? 1u : 0u;
    status = RegSetValueExW(key, kBypassProxyValue, 0, REG_DWORD,
                            reinterpret_cast<const BYTE*>(&raw), sizeof(raw));
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

bool set_autostart_silent(bool silent, const std::wstring& exe_path, HKEY root,
                          const wchar_t* run_subkey, const wchar_t* value_name,
                          const wchar_t* prefs_subkey) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(
        root, prefs_subkey ? prefs_subkey : kDefaultPrefsSubkey,
        0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return false;
    const DWORD raw = silent ? 1u : 0u;
    status = RegSetValueExW(key, kSilentValue, 0, REG_DWORD,
                            reinterpret_cast<const BYTE*>(&raw), sizeof(raw));
    RegCloseKey(key);
    if (status != ERROR_SUCCESS) return false;

    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    if (!autostart_enabled(target, root, run_subkey, value_name)) return true;
    if (!is_default_store(root, run_subkey, value_name)) {
        return set_reg_autostart(true, target, root, run_subkey, value_name, silent);
    }
    if (set_task_autostart(true, target, silent)) {
        set_reg_autostart(false, target, root, run_subkey, value_name, silent);
        return true;
    }
    return !is_process_elevated() &&
           set_reg_autostart(true, target, root, run_subkey, value_name, silent);
}

bool has_tray_flag(const wchar_t* command_line) {
    if (!command_line || !*command_line) return false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(command_line, &argc);
    if (!argv) return false;
    bool found = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], kTrayArg) == 0) {
            found = true;
            break;
        }
    }
    LocalFree(argv);
    return found;
}

bool is_process_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD returned = 0;
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation,
                                        sizeof(elevation), &returned);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

bool migrate_autostart_if_needed(const std::wstring& exe_path) {
    if (!is_process_elevated()) return false;
    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    if (target.empty()) return false;
    if (!reg_autostart_enabled(target, HKEY_CURRENT_USER, kDefaultSubkey, kDefaultValue)) {
        return false;
    }
    return set_autostart(true, target);
}

bool autostart_enabled(const std::wstring& exe_path, HKEY root, const wchar_t* subkey,
                       const wchar_t* value_name) {
    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    if (is_default_store(root, subkey, value_name)) {
        if (task_autostart_enabled(target)) return true;
        return !is_process_elevated() && reg_autostart_enabled(target, root, subkey, value_name);
    }
    return reg_autostart_enabled(target, root, subkey, value_name);
}

bool set_autostart(bool enabled, const std::wstring& exe_path, HKEY root, const wchar_t* subkey,
                   const wchar_t* value_name) {
    const std::wstring target = exe_path.empty() ? current_executable_path() : exe_path;
    const bool silent = autostart_silent();
    if (!is_default_store(root, subkey, value_name)) {
        return set_reg_autostart(enabled, target, root, subkey, value_name, silent);
    }
    if (!enabled) {
        const bool reg_ok = set_reg_autostart(false, target, root, subkey, value_name, silent);
        const bool task_ok = set_task_autostart(false, target, silent);
        return reg_ok && task_ok;
    }
    if (set_task_autostart(true, target, silent)) {
        set_reg_autostart(false, target, root, subkey, value_name, silent);
        return true;
    }
    return !is_process_elevated() &&
           set_reg_autostart(true, target, root, subkey, value_name, silent);
}
} // namespace sailframe
