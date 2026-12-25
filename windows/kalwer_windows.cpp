#include "../release_selection.hpp"
#include "../passive_koins.hpp"
#include "../calculator_format.hpp"
#include "../native_results.hpp"
#include "../latest_worker.hpp"
#include "../system_file_index.hpp"
#include "../launcher_commands.hpp"
#include "../update_status.hpp"
#include <windows.h>
#include <windowsx.h>
#include "../games.hpp"
#include "../live_backdrop.hpp"
#include "../gpu_dither_windows.hpp"
#include <commctrl.h>
#include <bcrypt.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <knownfolders.h>
#include <propkey.h>
#include <shellscalingapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <winhttp.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstring>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <deque>
#include <condition_variable>
#include <unordered_map>
#include <utility>
#include <map>
#include <vector>
#include "file_popup.hpp"
#include "../dither_press.hpp"
#include "../delayed_input_command.hpp"
#include "categories.hpp"
#include "fred.hpp"

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClass[] = L"KalwerWindowsHost";
constexpr wchar_t kWindowTitle[] = L"Kalwer";
constexpr int kLogicalWidth = 650;
constexpr int kLogicalHeight = 632;
constexpr int kPopupLogicalWidth = 510;
constexpr int kExpandedLogicalWidth = kLogicalWidth + kPopupLogicalWidth;
constexpr float kSearchX = 15.0f;
constexpr float kSearchY = 12.0f;
constexpr float kSearchWidth = 620.0f;
float input_extra_height=0;
float search_height() { return 66.0f+input_extra_height; }
float results_y() { return 88.0f+input_extra_height; }
constexpr float kResultX = 25.0f;
constexpr float kResultWidth = 600.0f;
constexpr float kRowHeight = 58.0f;
constexpr float kRowPitch = 66.0f;
constexpr int kVisibleResults = 8;
constexpr int kSelectableResults = 5;
constexpr UINT kHotkeyId = 1;
constexpr UINT kCancelInputHotkey = 2;
constexpr UINT kTimerId = 1;
constexpr UINT kToggleMessage = WM_APP + 41;
constexpr UINT kCommandChangedMessage = WM_APP + 42;
constexpr UINT kCloseAdminPopupMessage = WM_APP + 45;
constexpr wchar_t kAdminWindowTitle[] = L"Kalwer Administrator PTY";
constexpr float kCloseDurationMs = 280.0f;
constexpr wchar_t kKalwerVersion[] = L"0.13.15";
constexpr wchar_t kLatestReleaseUrl[] =
    L"https://github.com/aridlin/kalwer/releases/latest";

enum class PopupButton {
    none,
    copy,
    background,
    close,
};

constexpr D2D1_COLOR_F color(float red, float green, float blue, float alpha = 1.0f) {
    return D2D1_COLOR_F{red, green, blue, alpha};
}

std::wstring lower_copy(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return value;
}

std::wstring trim_copy(std::wstring value) {
    const auto first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return {};
    const auto last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string utf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring wide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                        result.data(), size);
    return result;
}

std::string download_server = kalwer::video_download::default_server;
bool startup_answered = false;
HWND startup_prompt_window = nullptr;
HWND launcher_notice_window = nullptr;
std::wstring launcher_notice_text;

std::filesystem::path local_data_directory() {
    PWSTR raw = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE,
                                       nullptr, &raw))) {
        result = raw;
        CoTaskMemFree(raw);
    }
    if (result.empty()) result = L".";
    result /= L"Kalwer";
    return result;
}

bool running_under_wine() {
    HMODULE module = GetModuleHandleW(L"ntdll.dll");
    return module && GetProcAddress(module, "wine_get_version");
}

std::filesystem::path executable_path() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(
        nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!length || length >= buffer.size()) return {};
    return std::filesystem::path(std::wstring(buffer.data(), length));
}

bool version_is_newer(const std::wstring& candidate, const std::wstring& current) {
    return kalwer::updates::newer(utf8(candidate),utf8(current));
}

bool http_get(const std::wstring& url, std::vector<std::uint8_t>* body,
              std::wstring* effective_url = nullptr, int receive_timeout = 30000,
              std::size_t body_limit = 64u * 1024u * 1024u) {
    URL_COMPONENTSW components{};
    components.dwStructSize = sizeof(components);
    wchar_t host[512]{};
    wchar_t path[4096]{};
    wchar_t extra[4096]{};
    components.lpszHostName = host;
    components.dwHostNameLength = static_cast<DWORD>(std::size(host));
    components.lpszUrlPath = path;
    components.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    components.lpszExtraInfo = extra;
    components.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &components)) {
        return false;
    }
    const std::wstring request_path =
        std::wstring(path, components.dwUrlPathLength) +
        std::wstring(extra, components.dwExtraInfoLength);
    HINTERNET session = WinHttpOpen(
        L"Kalwer/0.3 automatic updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 4000, 4000, 4000, receive_timeout);
    HINTERNET connection = WinHttpConnect(
        session, std::wstring(host, components.dwHostNameLength).c_str(),
        components.nPort, 0);
    if (!connection) {
        WinHttpCloseHandle(session);
        return false;
    }
    const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS
        ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(
        connection, L"GET", request_path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    bool okay = request &&
        WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr);
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    if (okay) {
        okay = WinHttpQueryHeaders(
            request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
            WINHTTP_NO_HEADER_INDEX) && status >= 200 && status < 300;
    }
    if (okay && effective_url) {
        DWORD bytes = 0;
        WinHttpQueryOption(request, WINHTTP_OPTION_URL, nullptr, &bytes);
        std::vector<wchar_t> resolved(bytes / sizeof(wchar_t) + 1);
        if (bytes && WinHttpQueryOption(request, WINHTTP_OPTION_URL,
                                        resolved.data(), &bytes)) {
            *effective_url = resolved.data();
        }
    }
    if (okay && body) {
        body->clear();
        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                okay = false;
                break;
            }
            if (!available) break;
            const std::size_t offset = body->size();
            if (offset + available > body_limit) {
                okay = false;
                break;
            }
            body->resize(offset + available);
            DWORD read = 0;
            if (!WinHttpReadData(request, body->data() + offset, available, &read)) {
                okay = false;
                break;
            }
            body->resize(offset + read);
        }
    }
    if (request) WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return okay;
}

std::string sha256_hex(const std::vector<std::uint8_t>& bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD object_size = 0;
    DWORD hash_size = 0;
    DWORD received = 0;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
                                    nullptr, 0) != 0 ||
        BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size),
                          &received, 0) != 0 ||
        BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                          reinterpret_cast<PUCHAR>(&hash_size), sizeof(hash_size),
                          &received, 0) != 0) {
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        return result;
    }
    std::vector<UCHAR> object(object_size);
    std::vector<UCHAR> digest(hash_size);
    if (BCryptCreateHash(algorithm, &hash, object.data(), object_size,
                         nullptr, 0, 0) == 0 &&
        BCryptHashData(hash, const_cast<PUCHAR>(bytes.data()),
                       static_cast<ULONG>(bytes.size()), 0) == 0 &&
        BCryptFinishHash(hash, digest.data(), hash_size, 0) == 0) {
        static constexpr char digits[] = "0123456789abcdef";
        result.reserve(digest.size() * 2);
        for (UCHAR byte : digest) {
            result.push_back(digits[byte >> 4]);
            result.push_back(digits[byte & 15]);
        }
    }
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result;
}

kalwer::UpdateStatus update_status;
kalwer::UpdateBanner update_banner;
bool updated_on_launch = false;
std::wstring elevated_command;
std::atomic<bool> update_failed_on_launch{false};
std::atomic<bool> update_ready{false};
std::atomic<bool> automatic_updates{true};
void announce_update(const std::string& message) { update_status.set(message); }

void check_for_update(bool include_prereleases=false) {
    if (update_failed_on_launch) { update_status.set("The update could not be applied. Run /updates to retry."); return; }
    if (running_under_wine()) { update_status.set("Automatic updates are disabled under Wine."); return; }
    const std::filesystem::path target = executable_path();
    if (target.empty()) return;
    std::filesystem::path pending = target;
    pending += L".update.exe";
    std::error_code error;
    std::string comparison_version=utf8(kKalwerVersion);
    const auto pending_version_path=std::filesystem::path(pending.wstring()+L".version");
    if (std::filesystem::exists(pending, error)) {
        if (updated_on_launch) { update_status.set("Update applied. Removing the completed installer…"); return; }
        update_ready = true;
        std::string saved;std::ifstream(pending_version_path)>>saved;
        if(!include_prereleases || !kalwer::updates::Version::parse(saved)){
            if(include_prereleases){
                const auto retry=local_data_directory()/L"check-prereleases-once";
                std::filesystem::create_directories(retry.parent_path(),error);std::ofstream(retry)<<"1";
            }
            announce_update(include_prereleases?"The pending update will apply when Kalwer is hidden; your prerelease check will continue after it restarts.":"An update is ready. It will apply automatically when commands finish and Kalwer is hidden.");return;
        }
        if(kalwer::updates::newer(saved,comparison_version))comparison_version=saved;
    }
    std::filesystem::path partial = pending;
    partial += L".partial";
    {
        std::ofstream probe(partial, std::ios::binary | std::ios::trunc);
        if (!probe) { update_status.set("This installation is not writable. Download the new version from GitHub to update it manually."); return; }
    }
    std::filesystem::remove(partial, error);

    std::wstring version;
    bool prerelease=false;
    if(include_prereleases){
        std::vector<std::uint8_t> bytes;
        if(!http_get(L"https://api.github.com/repos/aridlin/kalwer/releases?per_page=100",&bytes)){announce_update("Could not check GitHub releases, including prereleases. Run /updates to retry.");return;}
        auto releases=kalwer::updates::Reader(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size())).read();
        if(!releases){update_status.set("GitHub returned an invalid release list. Run /updates to retry.");return;}
        auto selected=kalwer::updates::select(*releases,comparison_version,"kalwer.exe",true);
        if(!selected){update_status.set("Kalwer v"+comparison_version+(comparison_version==utf8(kKalwerVersion)?" is up to date, including available prereleases.":" is ready to apply; no newer prerelease is available."));return;}
        version=wide(selected->tag.substr(1));prerelease=selected->prerelease;
    }else{
        std::wstring effective;
        if (!http_get(kLatestReleaseUrl, nullptr, &effective)) { announce_update("Could not check GitHub for updates. Your current version is unchanged."); return; }
        const std::wstring marker = L"/tag/v";
        const std::size_t marker_at = effective.rfind(marker);
        if (marker_at == std::wstring::npos) { update_status.set("GitHub returned an unrecognized release URL. Run /updates to retry."); return; }
        version = effective.substr(marker_at + marker.size());
        if (!version_is_newer(version, kKalwerVersion)) { update_status.set("Kalwer v" + utf8(kKalwerVersion) + " is up to date."); return; }
    }
    announce_update("Kalwer v" + utf8(version) + (prerelease?" prerelease is available. Downloading and verifying the update…":" is available. Downloading and verifying the update…"));
    kalwer::UpdateAttempt attempt(announce_update);
    const std::wstring asset =
        L"https://github.com/aridlin/kalwer/releases/download/v" + version +
        L"/kalwer.exe";
    std::vector<std::uint8_t> checksum_bytes;
    if (!http_get(asset + L".sha256", &checksum_bytes)) return;
    std::string expected_checksum(checksum_bytes.begin(), checksum_bytes.end());
    const std::size_t separator = expected_checksum.find_first_of(" \t\r\n");
    expected_checksum = expected_checksum.substr(0, separator);
    std::transform(expected_checksum.begin(), expected_checksum.end(),
                   expected_checksum.begin(), [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    if (expected_checksum.size() != 64 ||
        !std::all_of(expected_checksum.begin(), expected_checksum.end(), [](char character) {
            return std::isxdigit(static_cast<unsigned char>(character));
        })) return;
    std::vector<std::uint8_t> bytes;
    if (!http_get(asset, &bytes) || bytes.size() < 65536 ||
        bytes[0] != 'M' || bytes[1] != 'Z') return;
    const std::uint32_t pe_offset =
        static_cast<std::uint32_t>(bytes[0x3c]) |
        (static_cast<std::uint32_t>(bytes[0x3d]) << 8) |
        (static_cast<std::uint32_t>(bytes[0x3e]) << 16) |
        (static_cast<std::uint32_t>(bytes[0x3f]) << 24);
    if (static_cast<std::size_t>(pe_offset) + 6 >= bytes.size() || bytes[pe_offset] != 'P' ||
        bytes[pe_offset + 1] != 'E' || bytes[pe_offset + 2] != 0 ||
        bytes[pe_offset + 3] != 0 || bytes[pe_offset + 4] != 0x64 ||
        bytes[pe_offset + 5] != 0x86) return;
    if (sha256_hex(bytes) != expected_checksum) return;
    {
        std::ofstream output(partial, std::ios::binary | std::ios::trunc);
        if (!output) return;
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        if (!output) {
            output.close();
            std::filesystem::remove(partial, error);
            return;
        }
    }
    if (!include_prereleases && !automatic_updates.load()) {
        std::filesystem::remove(partial, error);
        attempt.complete("Automatic updates are off. Run /updates to check manually.");
        return;
    }
    if (!MoveFileExW(partial.c_str(), pending.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(partial, error);
    } else {
        std::ofstream(pending_version_path,std::ios::trunc)<<utf8(version);
        attempt.complete("Kalwer v" + utf8(version) + " is verified. It will apply automatically when commands finish and Kalwer is hidden.");
        update_ready = true;
    }
}

std::atomic<bool> manual_update_requested{false};
void request_update_check(bool include_prereleases=false) {
    if (!include_prereleases && !automatic_updates.load()) {
        update_status.set("Automatic updates are off. Run /updates to check manually.");
        return;
    }
    const auto retry=local_data_directory()/L"check-prereleases-once";
    std::error_code error;
    if(std::filesystem::remove(retry,error))include_prereleases=true;
    if(include_prereleases)manual_update_requested.store(true);
    if (!update_status.begin_check()) return;
    std::thread([] {
        do {
        bool manual=manual_update_requested.exchange(false);
        try { check_for_update(manual); }
        catch (...) { update_status.set("The update check failed. Run /updates to retry."); }
        }while(manual_update_requested.load());
        update_status.end_check();
        if(manual_update_requested.load())request_update_check(true);
    }).detach();
}

std::wstring quote_argument(const std::wstring& value) {
    std::wstring output = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t character : value) {
        if (character == L'\\') {
            ++backslashes;
        } else {
            if (character == L'\"') output.append(backslashes * 2 + 1, L'\\');
            else output.append(backslashes, L'\\');
            backslashes = 0;
            output.push_back(character);
        }
    }
    output.append(backslashes * 2, L'\\');
    output.push_back(L'\"');
    return output;
}

bool launch_process(std::wstring command) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const bool launched = CreateProcessW(
        nullptr, command.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &startup, &process) != FALSE;
    if (launched) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    return launched;
}

bool handle_update_bootstrap() {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::filesystem::path module = executable_path();
    if (!arguments || module.empty()) {
        if (arguments) LocalFree(arguments);
        return false;
    }
    if (count >= 4 && std::wcscmp(arguments[1], L"--apply-update") == 0) {
        const DWORD parent_id = static_cast<DWORD>(std::wcstoul(arguments[2], nullptr, 10));
        const std::filesystem::path target = arguments[3];
        if (HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parent_id)) {
            WaitForSingleObject(parent, 30000);
            CloseHandle(parent);
        }
        const bool copied = CopyFileW(module.c_str(), target.c_str(), FALSE) != FALSE;
        launch_process(quote_argument(target.wstring()) + (copied ? L" --updated" : L" --update-failed"));
        LocalFree(arguments);
        return true;
    }

    std::filesystem::path pending = module;
    pending += L".update.exe";
    if (count >= 2 && std::wcscmp(arguments[1], L"--update-failed") == 0) { update_failed_on_launch = true; LocalFree(arguments); return false; }
    if (count >= 2 && std::wcscmp(arguments[1], L"--updated") == 0) {
        updated_on_launch = true;
        std::thread([pending] {
            for (int attempt = 0; attempt < 40; ++attempt) {
                if (DeleteFileW(pending.c_str())) {DeleteFileW((pending.wstring()+L".version").c_str());return;}
                Sleep(100);
            }
            MoveFileExW(pending.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }).detach();
        LocalFree(arguments);
        return false;
    }
    LocalFree(arguments);
    std::error_code error;
    if (!std::filesystem::exists(pending, error)) return false;
    const std::wstring command = quote_argument(pending.wstring()) +
        L" --apply-update " + std::to_wstring(GetCurrentProcessId()) + L" " +
        quote_argument(module.wstring());
    return launch_process(command);
}

struct AppEntry {
    std::wstring title;
    std::wstring subtitle;
    std::filesystem::path link;
    std::wstring folded;
    std::vector<int> matches;
    std::wstring payload;
    std::wstring character_preview;
    std::wstring app_user_model_id;
    int score = 0;
    bool pinned = false;
};

struct TemporaryCommandFile {
    std::filesystem::path path;
    ~TemporaryCommandFile(){if(!path.empty()){std::error_code ec;std::filesystem::remove(path,ec);}}
};

struct CommandJob {
    TemporaryCommandFile script;
    std::uint64_t id = 0;
    std::wstring command;
    HPCON pseudo_console = nullptr;
    HANDLE input_write = nullptr;
    HANDLE output_read = nullptr;
    HANDLE process = nullptr;
    HANDLE process_thread = nullptr;
    std::thread reader;
    std::thread writer;
    std::mutex input_mutex;
    std::condition_variable input_wake;
    std::deque<std::string> pending_input;
    bool input_stopped=false;
    std::thread waiter;
    std::mutex output_mutex;
    std::string output;
    std::atomic<bool> running{true};
    std::atomic<bool> reaped{false};
    std::atomic<DWORD> exit_code{STILL_ACTIVE};
    bool background = false;
    bool interacted = false;
    bool escape = false;
    bool csi = false;
    bool osc = false;
    bool carriage_return = false;
    std::chrono::steady_clock::time_point finished_at{};
};

struct RenderDevice {
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11DeviceContext> d3d_context;
    ComPtr<IDXGISwapChain1> swap_chain;
    ComPtr<ID3D11Texture2D> ui_texture;
    ComPtr<ID3D11ShaderResourceView> ui_view;
    ComPtr<ID3D11RenderTargetView> back_view;
    ComPtr<ID3D11VertexShader> vertex_shader;
    ComPtr<ID3D11PixelShader> pixel_shader;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID2D1Factory1> d2d_factory;
    ComPtr<ID2D1Device> d2d_device;
    ComPtr<ID2D1DeviceContext> d2d_context;
    ComPtr<ID2D1Bitmap1> ui_target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1Bitmap> meme_background;
    ComPtr<IDWriteFactory> write_factory;
    ComPtr<IDWriteTextFormat> title_format, signal_heading;
    ComPtr<IDWriteTextFormat> character_format;
    ComPtr<IDWriteTextFormat> subtitle_format;
    ComPtr<IDWriteTextFormat> input_format;
    ComPtr<IDWriteTextFormat> tiny_format;
    ComPtr<IDWriteTextFormat> terminal_format;
    ComPtr<IWICImagingFactory> wic_factory;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<IDCompositionTarget> composition_target;
    ComPtr<IDCompositionVisual> composition_visual;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap1>> icon_cache;
    UINT pixel_width = 0;
    UINT pixel_height = 0;
    float scale = 1.0f;
    bool direct_composition = true;

    void reset_size_resources() {
        if (d2d_context) d2d_context->SetTarget(nullptr);
        ui_target.Reset();
        ui_view.Reset();
        ui_texture.Reset();
        back_view.Reset();
        swap_chain.Reset();
        composition_visual.Reset();
        composition_target.Reset();
        composition.Reset();
        icon_cache.clear();
    }
};

struct State {
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
    HWND edit = nullptr;
    WNDPROC edit_proc = nullptr;
    HANDLE mutex = nullptr;
    RenderDevice render;
    std::vector<AppEntry> all_apps;
    std::shared_ptr<const std::vector<AppEntry>> app_snapshot;
    std::vector<AppEntry> results;
    std::vector<std::wstring> favorites;
    std::vector<std::unique_ptr<CommandJob>> jobs;
    std::shared_ptr<kalwer::winfred::Session> popup_fred;
    std::shared_ptr<kalwer::winfiles::Panel> popup_browser;
    CommandJob* popup_job = nullptr;
    std::optional<kalwer::PopupDocument> popup_document;
    size_t popup_document_scroll = 0;
    std::uint64_t next_job_id = 0;
    int selection = 0;
    int scroll_offset = 0;
    float selection_visual = 0.0f;
    float scroll_visual = 0.0f;
    bool visible = false;
    bool opening = false;
    bool closing = false;
    bool render_dirty = true;
    bool hotkey_registered = false;
    HWND settings_window = nullptr;
    bool search_pending = false;
    bool restore_search_selection = false;
    bool pending_activate = false, pending_elevated = false;
    std::chrono::steady_clock::time_point results_arrived{};
    bool popup_open = false;
    std::unique_ptr<kalwer::games::Game> popup_game;
    std::chrono::steady_clock::time_point game_last{};
    bool popup_closing = false;
    float popup_close_origin = 0;
    std::chrono::steady_clock::time_point popup_closed_at{};
    bool notification_icon_added = false;
    std::wstring graphics_stage;
    std::uint32_t prompt_retention_ms = 3000;
    std::uint32_t popup_line_ms = 220;
    std::uint32_t popup_expand_ms = 390;
    std::uint32_t output_close_ms = 2000;
    std::chrono::steady_clock::time_point opened_at{};
    std::chrono::steady_clock::time_point last_render_at{};
    std::chrono::steady_clock::time_point popup_opened_at{};
    std::chrono::steady_clock::time_point hidden_at{};
    std::chrono::steady_clock::time_point closing_at{};
    std::chrono::steady_clock::time_point last_input_at{};
    std::wstring restored_query;
    int restored_selection = 0;
    int restored_scroll = 0;
    bool search_selecting = false;
    DWORD search_selection_anchor = 0;
    bool popup_selecting = false;
    bool suppress_popup_launch_char = false;
    UINT32 popup_selection_anchor = 0;
    UINT32 popup_selection_end = 0;
    PopupButton popup_hover = PopupButton::none;
    PopupButton popup_pressed = PopupButton::none;
    bool icons_deferred = false;
};

State state;
bool detached_popup(){return state.popup_game || state.popup_browser || state.popup_fred;}
POINT browser_drag_origin{}; bool browser_drag_pending=false;
std::vector<std::filesystem::path> startup_shared_files;
kalwer_files::Index file_index;
unsigned long long file_request = 0, file_revision = 0;
std::wstring file_status = L"Indexing files…";

void fail_message(const wchar_t* text, HRESULT code = S_OK) {
    std::wostringstream stream;
    stream << text;
    if (FAILED(code)) stream << L"\nHRESULT 0x" << std::hex << static_cast<unsigned long>(code);
    MessageBoxW(nullptr, stream.str().c_str(), L"Kalwer", MB_OK | MB_ICONERROR);
}

std::wstring window_text(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length), L'\0');
    if (length) GetWindowTextW(control, text.data(), length + 1);
    return text;
}

void set_window_text_preserving_end(HWND control, const std::wstring& text) {
    SetWindowTextW(control, text.c_str());
    SendMessageW(control, EM_SETSEL, text.size(), text.size());
}

std::optional<std::pair<int, std::vector<int>>> fuzzy_match(const std::wstring& query,
                                                             const std::wstring& candidate) {
    if (query.empty()) return std::pair<int, std::vector<int>>{0, {}};
    std::vector<int> positions;
    size_t cursor = 0;
    int score = 0;
    int previous = -2;
    for (wchar_t wanted : query) {
        const size_t found = candidate.find(wanted, cursor);
        if (found == std::wstring::npos) return std::nullopt;
        const int position = static_cast<int>(found);
        positions.push_back(position);
        score += position == previous + 1 ? 18 : 4;
        if (position == 0 || candidate[static_cast<size_t>(position - 1)] == L' ' ||
            candidate[static_cast<size_t>(position - 1)] == L'-' ||
            candidate[static_cast<size_t>(position - 1)] == L'_') score += 15;
        score -= position;
        previous = position;
        cursor = found + 1;
    }
    score -= static_cast<int>(candidate.size() - query.size()) / 3;
    return std::pair<int, std::vector<int>>{score, std::move(positions)};
}

void enumerate_programs_at(const std::filesystem::path& root, std::vector<AppEntry>& output) {
    std::error_code error;
    if (!std::filesystem::exists(root, error)) return;
    for (std::filesystem::recursive_directory_iterator iterator(
             root, std::filesystem::directory_options::skip_permission_denied, error), end;
         iterator != end; iterator.increment(error)) {
        if (error) {
            error.clear();
            continue;
        }
        if (!iterator->is_regular_file(error)) continue;
        const std::filesystem::path path = iterator->path();
        if (lower_copy(path.extension().wstring()) != L".lnk") continue;
        AppEntry entry;
        entry.title = path.stem().wstring();
        entry.subtitle = path.parent_path().filename().wstring();
        entry.link = path;
        entry.folded = lower_copy(entry.title + L" " + entry.subtitle);
        output.push_back(std::move(entry));
    }
}

void enumerate_apps_folder(std::vector<AppEntry>& output) {
    ComPtr<IShellItem> folder;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr,
                                    IID_PPV_ARGS(folder.GetAddressOf())))) return;
    ComPtr<IEnumShellItems> items;
    if (FAILED(folder->BindToHandler(nullptr, BHID_EnumItems,
                                     IID_PPV_ARGS(items.GetAddressOf())))) return;
    for (;;) {
        ComPtr<IShellItem> item;
        ULONG fetched = 0;
        if (items->Next(1, item.GetAddressOf(), &fetched) != S_OK || !fetched) break;
        PWSTR name = nullptr;
        PWSTR parsing = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) || !name) continue;
        item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parsing);
        if (!parsing) {
            CoTaskMemFree(name);
            continue;
        }
        AppEntry entry;
        entry.title = name;
        entry.subtitle = L"APPLICATION";
        entry.link = parsing;
        ComPtr<IShellItem2> item2;
        if (SUCCEEDED(item.As(&item2))) {
            PWSTR app_id = nullptr;
            if (SUCCEEDED(item2->GetString(PKEY_AppUserModel_ID, &app_id)) && app_id) {
                entry.app_user_model_id = app_id;
                CoTaskMemFree(app_id);
            }
        }
        entry.folded = lower_copy(entry.title + L" " + entry.subtitle + L" " +
                                  entry.app_user_model_id);
        output.push_back(std::move(entry));
        CoTaskMemFree(name);
        CoTaskMemFree(parsing);
    }
}

void enumerate_app_paths(HKEY hive, REGSAM view, std::vector<AppEntry>& output) {
    HKEY root = nullptr;
    if (RegOpenKeyExW(hive, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths",
                      0, KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | view, &root) !=
        ERROR_SUCCESS) return;
    for (DWORD index = 0;; ++index) {
        wchar_t name[512]{};
        DWORD name_length = static_cast<DWORD>(std::size(name));
        const LONG enumeration = RegEnumKeyExW(root, index, name, &name_length, nullptr,
                                                nullptr, nullptr, nullptr);
        if (enumeration == ERROR_NO_MORE_ITEMS) break;
        if (enumeration != ERROR_SUCCESS) continue;
        HKEY app_key = nullptr;
        if (RegOpenKeyExW(root, name, 0, KEY_QUERY_VALUE | view, &app_key) != ERROR_SUCCESS) {
            continue;
        }
        DWORD type = 0;
        DWORD bytes = 0;
        if (RegQueryValueExW(app_key, nullptr, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
            std::vector<wchar_t> value(bytes / sizeof(wchar_t) + 2);
            if (RegQueryValueExW(app_key, nullptr, nullptr, &type,
                                 reinterpret_cast<BYTE*>(value.data()), &bytes) ==
                ERROR_SUCCESS) {
                std::wstring target = value.data();
                if (type == REG_EXPAND_SZ) {
                    std::vector<wchar_t> expanded(32768);
                    const DWORD count = ExpandEnvironmentStringsW(
                        target.c_str(), expanded.data(), static_cast<DWORD>(expanded.size()));
                    if (count && count < expanded.size()) target.assign(expanded.data());
                }
                target = trim_copy(target);
                if (target.size() >= 2 && target.front() == L'"' && target.back() == L'"') {
                    target = target.substr(1, target.size() - 2);
                }
                if (!target.empty()) {
                    AppEntry entry;
                    entry.title.assign(name, name_length);
                    if (lower_copy(std::filesystem::path(entry.title).extension().wstring()) ==
                        L".exe") entry.title = std::filesystem::path(entry.title).stem().wstring();
                    entry.subtitle = L"INSTALLED APPLICATION";
                    entry.link = target;
                    entry.folded = lower_copy(entry.title + L" " + entry.subtitle + L" " + target);
                    output.push_back(std::move(entry));
                }
            }
        }
        RegCloseKey(app_key);
    }
    RegCloseKey(root);
}

void load_apps() {
    std::vector<AppEntry> apps;
    auto enumerate_known_folder = [&](REFKNOWNFOLDERID id) {
        PWSTR raw = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw))) {
            enumerate_programs_at(raw, apps);
            CoTaskMemFree(raw);
        }
    };
    enumerate_known_folder(FOLDERID_Programs);
    enumerate_known_folder(FOLDERID_CommonPrograms);
    // Wine's virtual shell/registry enumerators can block indefinitely. Real
    // Windows exposes these quickly; together they cover packaged apps and
    // classic applications that do not install Start-menu shortcuts.
    if (!running_under_wine()) {
        enumerate_known_folder(FOLDERID_Desktop);
        enumerate_known_folder(FOLDERID_PublicDesktop);
        enumerate_apps_folder(apps);
        enumerate_app_paths(HKEY_CURRENT_USER, 0, apps);
        enumerate_app_paths(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, apps);
        enumerate_app_paths(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, apps);
    }
    std::sort(apps.begin(), apps.end(), [](const AppEntry& left, const AppEntry& right) {
        const std::wstring left_title = lower_copy(left.title);
        const std::wstring right_title = lower_copy(right.title);
        if (left_title != right_title) return left_title < right_title;
        return lower_copy(left.link.wstring()) < lower_copy(right.link.wstring());
    });
    apps.erase(std::unique(apps.begin(), apps.end(), [](const AppEntry& left,
                                                        const AppEntry& right) {
        return lower_copy(left.link.wstring()) == lower_copy(right.link.wstring());
    }), apps.end());
    state.all_apps = std::move(apps);
    state.app_snapshot=std::make_shared<const std::vector<AppEntry>>(state.all_apps);
}

void load_favorites() {
    std::ifstream input(local_data_directory() / L"favorites-v1.txt", std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty()) state.favorites.push_back(wide(line));
    }
}

void save_favorites() {
    const auto directory = local_data_directory();
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    std::ofstream output(directory / L"favorites-v1.txt", std::ios::binary | std::ios::trunc);
    for (const auto& favorite : state.favorites) output << utf8(favorite) << '\n';
}

std::uint32_t bounded_unsigned(const std::string& value, std::uint32_t fallback,
                               std::uint32_t minimum, std::uint32_t maximum) {
    try {
        const unsigned long parsed = std::stoul(value);
        return std::clamp(static_cast<std::uint32_t>(parsed), minimum, maximum);
    } catch (...) {
        return fallback;
    }
}

// Match the app preference, which can differ from the taskbar preference.
// DWM returns ARGB. GetSysColor returns COLORREF, with red in the low byte.
void refresh_windows_palette() {
    DWORD light=1, size=sizeof(light), argb=0;
    BOOL opaque=FALSE;
    if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                    L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size)!=ERROR_SUCCESS) light=1;
    if(FAILED(DwmGetColorizationColor(&argb,&opaque))) {
        const auto color=GetSysColor(COLOR_HIGHLIGHT);
        argb=(unsigned(GetRValue(color))<<16)|(unsigned(GetGValue(color))<<8)|GetBValue(color);
    }
    unsigned r=(argb>>16)&255, g=(argb>>8)&255, b=argb&255;
    // Keep an unusually pale or dark user accent legible against the panel.
    auto luminance=[&] {
        auto linear=[](unsigned n){double v=n/255.;return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
        return .2126*linear(r)+.7152*linear(g)+.0722*linear(b);
    };
    for(int i=0;i<24 && (light?luminance()>.15:luminance()<.32);++i) {
        auto shift=[&](unsigned c){return light?c*9/10:c+(255-c)/10;};
        r=shift(r);g=shift(g);b=shift(b);
    }
    kalwer::themes[kalwer::windows_theme]={"Windows",light?0xf3f3f3u:0x202020u,
                                           (r<<16)|(g<<8)|b,light?0x1a1a1au:0xf5f5f5u};
}

void load_settings() {
    kalwer::game_assets::hash=[](const std::vector<unsigned char>& bytes){return sha256_hex(bytes);};
    kalwer::game_assets::download=[](const std::string& url,const std::filesystem::path& target){
        std::vector<std::uint8_t> bytes;if(!http_get(wide(url),&bytes))return false;
        return kalwer::koom::write_bundle_file(target,bytes.data(),bytes.size());
    };
    kalwer::koom::install_bundle=[](const std::filesystem::path& dir){
        std::filesystem::create_directories(dir);
        if(!kalwer::game_assets::ensure(dir,kalwer::game_assets::freedoom) || !kalwer::game_assets::ensure(dir,kalwer::game_assets::soundfont))return false;
        for(int id:{202}) {
            auto path=dir/"kalwer-koom.exe";
            auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);if(!resource)return false;
            auto loaded=LoadResource(nullptr,resource);if(!loaded)return false;
            if(!kalwer::koom::write_bundle_file(path,LockResource(loaded),SizeofResource(nullptr,resource)))return false;
        }return true;
    };

    refresh_windows_palette();
    kalwer::appearance.theme=kalwer::windows_theme;
    kalwer::appearance.directory=local_data_directory();kalwer::appearance.load();
    kalwer::wallet.path=local_data_directory()/L"koins-v1";kalwer::wallet.load();
    std::ifstream input(local_data_directory() / L"settings-v1.ini", std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        const size_t separator = line.find('=');
        if (separator == std::string::npos) continue;
        const std::string key = line.substr(0, separator);
        const std::string value = line.substr(separator + 1);
        if (key == "download_server") {
            download_server = kalwer::video_download::endpoint(value).value_or(kalwer::video_download::default_server);
        } else if (key == "automatic_updates") {
            automatic_updates = value != "0";
        } else if (key == "startup_answered") {
            startup_answered = value == "1";
        } else if (key == "prompt_retention_ms") {
            state.prompt_retention_ms = bounded_unsigned(value, 3000, 0, 30000);
        } else if (key == "popup_line_ms") {
            state.popup_line_ms = bounded_unsigned(value, 220, 50, 2000);
        } else if (key == "popup_expand_ms") {
            state.popup_expand_ms = bounded_unsigned(value, 390, 50, 2500);
        } else if (key == "output_close_ms") {
            state.output_close_ms = bounded_unsigned(value, 2000, 0, 30000);
        }
    }
}

HRESULT refresh_text_formats();
void save_settings() {
    static int last_font_theme=-1;
    if (last_font_theme!=kalwer::appearance.theme && SUCCEEDED(refresh_text_formats())) last_font_theme=kalwer::appearance.theme;
    kalwer::appearance.save();
    const auto directory = local_data_directory();
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    std::ofstream output(directory / L"settings-v1.ini", std::ios::binary | std::ios::trunc);
    output << "prompt_retention_ms=" << state.prompt_retention_ms << '\n'
           << "popup_line_ms=" << state.popup_line_ms << '\n'
           << "popup_expand_ms=" << state.popup_expand_ms << '\n'
           << "output_close_ms=" << state.output_close_ms << '\n'
           << "download_server=" << download_server << '\n'
           << "automatic_updates=" << automatic_updates.load() << '\n'
           << "startup_answered=" << startup_answered << '\n';
}

bool autostart_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
    DWORD size = 0;
    const LONG result = RegQueryValueExW(
        key, L"Kalwer", nullptr, nullptr, nullptr, &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

bool set_autostart(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG result = ERROR_SUCCESS;
    if (enabled) {
        std::vector<wchar_t> path(32768);
        const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                                static_cast<DWORD>(path.size()));
        if (!length || length >= path.size()) {
            RegCloseKey(key);
            return false;
        }
        const std::wstring command = L"\"" + std::wstring(path.data(), length) + L"\"";
        result = RegSetValueExW(key, L"Kalwer", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        result = RegDeleteValueW(key, L"Kalwer");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

class ExpressionParser {
public:
    explicit ExpressionParser(const std::wstring& source) : source_(source) {
        // Both decimal conventions share the same grammar; repeated separators remain invalid.
        std::replace(source_.begin(), source_.end(), L',', L'.');
    }

    bool parse(double& value) {
        position_ = 0;
        valid_ = true;
        saw_operator_ = false;
        value = expression();
        whitespace();
        return valid_ && position_ == source_.size() && (saw_operator_ || source_.find(L'.') != std::wstring::npos) && std::isfinite(value);
    }

private:
    void whitespace() {
        while (position_ < source_.size() && std::iswspace(source_[position_])) ++position_;
    }
    bool take(wchar_t character) {
        whitespace();
        if (position_ >= source_.size() || source_[position_] != character) return false;
        ++position_;
        return true;
    }
    double expression() {
        double value = term();
        while (valid_) {
            if (take(L'+')) { saw_operator_ = true; value += term(); }
            else if (take(L'-')) { saw_operator_ = true; value -= term(); }
            else break;
        }
        return value;
    }
    double term() {
        double value = unary();
        while (valid_) {
            if (take(L'*')) { saw_operator_ = true; value *= unary(); }
            else if (take(L'/')) {
                saw_operator_ = true;
                const double divisor = unary();
                if (std::abs(divisor) < 1e-15) valid_ = false;
                else value /= divisor;
            } else if (take(L'%')) {
                saw_operator_ = true;
                value = (value / 100.0) * unary();
            } else break;
        }
        return value;
    }
    double unary() {
        if (take(L'+')) return unary();
        if (take(L'-')) return -unary();
        return power();
    }
    double power() {
        double value = primary();
        if (take(L'^')) { saw_operator_ = true; value = std::pow(value, unary()); }
        return value;
    }
    double primary() {
        whitespace();
        bool square_root = false;
        if (source_.compare(position_, 4, L"sqrt") == 0) {
            position_ += 4;
            square_root = true;
        } else if (position_ < source_.size() && source_[position_] == L'√') {
            ++position_;
            square_root = true;
        }
        if (square_root) {
            saw_operator_ = true;
            const bool parenthesized = take(L'(');
            const double value = parenthesized ? expression() : unary();
            if (parenthesized && !take(L')')) valid_ = false;
            if (value < 0.0) { valid_ = false; return 0.0; }
            return std::sqrt(value);
        }
        if (take(L'(')) {
            const double value = expression();
            if (!take(L')')) valid_ = false;
            return value;
        }
        whitespace();
        const wchar_t* start = source_.c_str() + position_;
        wchar_t* end = nullptr;
        // Keep decimal input independent of the user's numeric locale.
        const auto locale = _create_locale(LC_NUMERIC, "C");
        const double value = _wcstod_l(start, &end, locale);
        _free_locale(locale);
        if (!end || end == start) { valid_ = false; return 0.0; }
        position_ += static_cast<size_t>(end - start);
        return value;
    }

    std::wstring source_;
    size_t position_ = 0;
    bool valid_ = true;
    bool saw_operator_ = false;
};

std::wstring format_number(double value) { return wide(kalwer::calculator::number(value)); }

bool simple_integer_fraction(const std::wstring& source, long long& numerator,
                             long long& denominator) {
    const size_t slash = source.find(L'/');
    if (slash == std::wstring::npos || source.find(L'/', slash + 1) != std::wstring::npos) {
        return false;
    }
    const std::wstring left = trim_copy(source.substr(0, slash));
    const std::wstring right = trim_copy(source.substr(slash + 1));
    if (left.empty() || right.empty()) return false;
    wchar_t* left_end = nullptr;
    wchar_t* right_end = nullptr;
    numerator = std::wcstoll(left.c_str(), &left_end, 10);
    denominator = std::wcstoll(right.c_str(), &right_end, 10);
    return left_end && *left_end == L'\0' && right_end && *right_end == L'\0' &&
           denominator != 0;
}

bool approximate_fraction(double value, long long& numerator, long long& denominator) {
    constexpr long long maximum_denominator = 100000;
    const bool negative = value < 0.0;
    const double target = std::abs(value);
    double remaining = target;
    long long numerator_previous_two = 0;
    long long numerator_previous = 1;
    long long denominator_previous_two = 1;
    long long denominator_previous = 0;
    long long best_numerator = 0;
    long long best_denominator = 1;
    for (int iteration = 0; iteration < 32; ++iteration) {
        const double integral = std::floor(remaining);
        if (integral > static_cast<double>(std::numeric_limits<long long>::max() / 4)) break;
        const long long coefficient = static_cast<long long>(integral);
        if (numerator_previous != 0 && coefficient >
            (std::numeric_limits<long long>::max() - numerator_previous_two) /
                std::abs(numerator_previous)) break;
        if (denominator_previous != 0 && coefficient >
            (std::numeric_limits<long long>::max() - denominator_previous_two) /
                std::abs(denominator_previous)) break;
        const long long next_numerator = coefficient * numerator_previous +
                                         numerator_previous_two;
        const long long next_denominator = coefficient * denominator_previous +
                                           denominator_previous_two;
        if (next_denominator <= 0 || next_denominator > maximum_denominator) break;
        best_numerator = next_numerator;
        best_denominator = next_denominator;
        if (std::abs(static_cast<double>(best_numerator) / best_denominator - target) <
            1e-10) break;
        const double fractional = remaining - integral;
        if (fractional < 1e-14) break;
        remaining = 1.0 / fractional;
        numerator_previous_two = numerator_previous;
        numerator_previous = next_numerator;
        denominator_previous_two = denominator_previous;
        denominator_previous = next_denominator;
    }
    if (best_denominator <= 0) return false;
    numerator = negative ? -best_numerator : best_numerator;
    denominator = best_denominator;
    return true;
}

AppEntry calculator_entry(const std::wstring& value, const std::wstring& label) {
    AppEntry result;
    result.title = wide(kalwer::calculator::grouped(utf8(value)));
    result.subtitle = label + L" · ENTER TO COPY";
    result.link = L"::calculator";
    result.payload = value;
    result.folded = lower_copy(result.title);
    return result;
}

std::vector<AppEntry> calculator_results(const std::wstring& query) {
    double value = 0.0;
    ExpressionParser parser(query);
    if (!parser.parse(value)) return {};
    std::vector<AppEntry> results;
    if (std::abs(value - std::round(value)) > 1e-11) {
        long long numerator = 0;
        long long denominator = 0;
        long long source_numerator = 0;
        long long source_denominator = 0;
        if (simple_integer_fraction(query, source_numerator, source_denominator)) {
            const long long divisor = std::gcd(source_numerator, source_denominator);
            numerator = source_numerator / divisor;
            denominator = source_denominator / divisor;
            if (denominator < 0) {
                denominator = -denominator;
                numerator = -numerator;
            }
        } else {
            approximate_fraction(value, numerator, denominator);
        }
        results.push_back(calculator_entry(format_number(value), L"DECIMAL"));
        if (denominator > 0) {
            results.push_back(calculator_entry(
                std::to_wstring(numerator) + L"/" + std::to_wstring(denominator),
                L"REDUCED FRACTION"));
            if (std::llabs(numerator) > denominator) {
                const long long whole = numerator / denominator;
                const long long remainder = std::llabs(numerator % denominator);
                if (remainder) {
                    results.push_back(calculator_entry(
                        std::to_wstring(whole) + L" " + std::to_wstring(remainder) +
                            L"/" + std::to_wstring(denominator),
                        L"MIXED NUMBER"));
                }
            }
        }
        results.push_back(calculator_entry(format_number(value * 100.0) + L"%",
                                           L"PERCENT"));
    } else {
        results.push_back(calculator_entry(format_number(value), L"CALCULATED RESULT"));
    }
    if(auto scientific=kalwer::calculator::scientific(value); !scientific.empty()) results.push_back(calculator_entry(wide(scientific), L"SCIENTIFIC"));

    return results;
}

void update_results();
void add_background_results(std::vector<AppEntry>& output, const std::wstring& filter);

void adjust_setting(int direction) {
    if (!direction) return;
    auto adjust = [direction](std::uint32_t value, std::uint32_t step,
                              std::uint32_t minimum, std::uint32_t maximum) {
        const long long next = static_cast<long long>(value) +
                               static_cast<long long>(direction) * step;
        return static_cast<std::uint32_t>(std::clamp(
            next, static_cast<long long>(minimum), static_cast<long long>(maximum)));
    };
    switch (state.selection) {
        case 0:
            if (set_autostart(!autostart_enabled())) {
                startup_answered = true;
                save_settings();
            }
            break;
        case 1:
            state.prompt_retention_ms = adjust(
                state.prompt_retention_ms, 250, 0, 30000);
            break;
        case 2:
            state.popup_line_ms = adjust(state.popup_line_ms, 25, 50, 2000);
            break;
        case 3:
            state.popup_expand_ms = adjust(state.popup_expand_ms, 25, 50, 2500);
            break;
        case 4:
            state.output_close_ms = adjust(state.output_close_ms, 250, 0, 30000);
            break;
        case 5: kalwer::appearance.mode=(kalwer::appearance.mode+direction+6)%6;break;
        case 6: {
            constexpr int count = static_cast<int>(kalwer::themes.size());
            kalwer::appearance.theme = (kalwer::appearance.theme + direction + count) % count;
            break;
        }
        case 7: kalwer::appearance.opacity=std::clamp(kalwer::appearance.opacity+direction*5,30,95);break;
        case 9: kalwer::appearance.popup_mode=(kalwer::appearance.popup_mode+direction+6)%6;break;
        case 10: kalwer::appearance.bw=!kalwer::appearance.bw;break;
        case 11: kalwer::appearance.keep_halftone=!kalwer::appearance.keep_halftone;break;
        case 13: automatic_updates = !automatic_updates.load(); break;
        case 12: kalwer::appearance.popup_keep_halftone=!kalwer::appearance.popup_keep_halftone;break;
        case 8: kalwer::appearance.scale=std::clamp(kalwer::appearance.scale+direction,1,8);break;
        default:
            return;
    }
    save_settings();
    state.render_dirty = true;
}

struct AppSearchInput {
    std::wstring query;
    std::shared_ptr<const std::vector<AppEntry>> apps;
    std::vector<std::wstring> favorites;
};
kalwer::LatestWorker<AppSearchInput,std::vector<AppEntry>> app_search([](AppSearchInput input) {
    std::vector<AppEntry> filtered;
    if(!input.apps) return filtered;
    for (const auto& source : *input.apps) {
        auto match=fuzzy_match(input.query,source.folded);
        if(!match) continue;
        auto result=source;
        auto key=lower_copy(result.link.wstring());
        result.pinned=std::find(input.favorites.begin(),input.favorites.end(),key)!=input.favorites.end();
        result.score=match->first; result.matches=std::move(match->second);
        filtered.push_back(std::move(result));
    }
    std::stable_sort(filtered.begin(),filtered.end(),[](const AppEntry& a,const AppEntry& b) {
        if(a.pinned!=b.pinned) return a.pinned;
        if(!a.pinned && a.score!=b.score) return a.score>b.score;
        auto at=lower_copy(a.title),bt=lower_copy(b.title);
        return at!=bt?at<bt:lower_copy(a.link.wstring())<lower_copy(b.link.wstring());
    });
    return filtered;
});
void accept_results(std::vector<AppEntry> results) {
    state.results=std::move(results);
    state.selection=state.scroll_offset=0;
    state.selection_visual=state.scroll_visual=0;
    if(std::exchange(state.restore_search_selection,false)) {
        state.selection=std::clamp(state.restored_selection,0,std::max(0,int(state.results.size())-1));
        state.scroll_offset=std::clamp(state.restored_scroll,0,std::max(0,int(state.results.size())-kSelectableResults));
        state.selection_visual=float(state.selection);state.scroll_visual=float(state.scroll_offset);
    }
    state.results_arrived=std::chrono::steady_clock::now();
    state.search_pending=false; state.render_dirty=true;
}
void open_settings_popup();

std::vector<kalwer::wingroups::App> group_apps() {
  std::vector<kalwer::wingroups::App> apps;
  if (state.app_snapshot)
    for (auto &a : *state.app_snapshot)
      apps.push_back({a.link.wstring(), a.title, a.link.wstring()});
  for (auto &c : kalwer::commands)
    if (kalwer::games::is_command(std::string(c.name)))
      apps.push_back({L"kalwer:" + wide(std::string(c.name)),
                      L"Kalwer " + wide(std::string(c.name)), L"Games"});
  return apps;
}
void edit_groups() { kalwer::wingroups::edit(state.window, group_apps()); }

void update_results() {
    app_search.cancel();
    state.search_pending=false; state.pending_activate=false; state.restore_search_selection=false;
    const std::wstring raw_query = window_text(state.edit);
    const std::wstring query = lower_copy(trim_copy(raw_query));
    std::vector<AppEntry> filtered;

    const auto home=std::filesystem::path(_wgetenv(L"USERPROFILE")?_wgetenv(L"USERPROFILE"):L".");
    if(!raw_query.empty()&&raw_query.front()==L'&'){
        auto groups=kalwer::wingroups::load();auto end=query.find(L' ');auto name=query.substr(1,end==query.npos?query.npos:end-1);auto filter=end==query.npos?L"":trim_copy(query.substr(end+1));
        if(name==L"manage"){AppEntry r;r.title=L"Manage app groups";r.link=L"::groups";filtered.push_back(r);}
        else if(name==L"favorites"||name==L"favourites"){if(state.app_snapshot)for(auto app:*state.app_snapshot)if(std::find(state.favorites.begin(),state.favorites.end(),lower_copy(app.link.wstring()))!=state.favorites.end()&&lower_copy(app.title).find(filter)!=std::wstring::npos)filtered.push_back(app);}
        else {auto group=std::find_if(groups.begin(),groups.end(),[&](auto&g){return kalwer::winfiles::lower(g.name)==name;});if(group!=groups.end()){for(auto&a:kalwer::wingroups::members(*group,group_apps(),filter)){if(a.id.starts_with(L"kalwer:")){AppEntry r;r.title=a.name;r.link=L"::slash";r.payload=a.id.substr(7);filtered.push_back(r);}else if(state.app_snapshot){auto found=std::find_if(state.app_snapshot->begin(),state.app_snapshot->end(),[&](auto&app){return app.link.wstring()==a.id;});if(found!=state.app_snapshot->end())filtered.push_back(*found);}}}else{for(auto&g:groups)if(kalwer::winfiles::lower(g.name).starts_with(name)){AppEntry r;r.title=L"&"+g.name;r.subtitle=L"App group";r.link=L"::group";r.payload=g.name;filtered.push_back(r);}AppEntry r;r.title=L"Manage app groups";r.link=L"::groups";filtered.push_back(r);}}
    } else if(!raw_query.empty()&&raw_query.front()==L'*'){
        auto command=kalwer::notes::parse(utf8(raw_query));AppEntry r;r.title=command.save?L"Save note":command.name=="login"?L"Sign in to Notes":L"Notes";r.subtitle=wide(command.save?command.text:command.name);r.link=L"::notes";r.payload=raw_query;filtered.push_back(std::move(r));
    } else if (auto rows=kalwer::native::search(utf8(raw_query),home)) {
        for(const auto& row:*rows) {
            AppEntry r;r.title=wide(row.title);r.subtitle=wide(row.subtitle);r.payload=wide(row.payload);r.character_preview=wide(row.preview);
            r.link=row.action==kalwer::native::Action::Copy?L"::copy":row.action==kalwer::native::Action::Ssh?L"::ssh":L"::info";
            filtered.push_back(std::move(r));
        }
    } else if (!raw_query.empty() && raw_query.front() == L'/') {
        for (const auto* c : kalwer::matching_commands(utf8(raw_query))) {
            AppEntry r; r.title = wide(std::string(c->name)); r.subtitle = wide(std::string(c->description));
            r.link = L"::slash"; r.payload = r.title; filtered.push_back(std::move(r));
        }
    } else if (!raw_query.empty() && raw_query.front() == L':') {
        file_request = file_index.request(utf8(raw_query.substr(1)));
        file_status = L"Searching indexed files…";
    } else if (!query.empty() && query.front() == L'<') {
        add_background_results(filtered, raw_query.substr(1));
    } else if (std::vector<AppEntry> calculations = calculator_results(query);
               !calculations.empty()) {
        filtered = std::move(calculations);
    } else if (!query.empty() && query.front() == L'?') {
        AppEntry google;
        google.title = L"Search Google";
        google.subtitle = trim_copy(raw_query.substr(1));
        google.link = L"::google";
        filtered.push_back(std::move(google));
    } else if (!query.empty() && query.front() == L'>') {
        AppEntry command;
        command.title = L"Run in terminal";
        command.subtitle = trim_copy(raw_query.substr(1));
        command.link = L"::command";
        command.payload = command.subtitle;
        filtered.push_back(std::move(command));
    } else {
        app_search.submit({query,state.app_snapshot,state.favorites});
        state.search_pending=true;
        state.render_dirty=true;
        return;
    }
    accept_results(std::move(filtered));
}

void poll_files() {
    if (!state.edit || window_text(state.edit).substr(0, 1) != L":") return;
    const auto reply = file_index.poll(file_revision);
    if (reply.request != file_request || reply.revision == file_revision) return;
    file_revision = reply.revision;
    file_status = wide(reply.status);
    std::vector<AppEntry> results;
    for (const auto& e : reply.entries) {
        AppEntry r;
        r.title = wide(e.name); r.subtitle = wide(e.path);
        r.link = kalwer_files::from_utf8(e.path);
        results.push_back(std::move(r));
    }
    accept_results(std::move(results));
}

std::wstring suggested_completion() {
    if(state.search_pending) return {};
    const auto input = window_text(state.edit);
    if (input.empty()) return {};
    if (input.front() == L'/') {
        auto commands = kalwer::matching_commands(utf8(input));
        if (!commands.empty()) return wide(std::string(commands[std::clamp(state.selection, 0, static_cast<int>(commands.size()) - 1)]->name));
    }
    if (state.selection >= 0 && state.selection < static_cast<int>(state.results.size())) {
        const auto& r = state.results[state.selection];
        const auto candidate = input.front() == L':' ? L":" + (input.find_first_of(L"/\\") != std::wstring::npos ? r.link.wstring() : r.title) : r.title;
        if (lower_copy(candidate).starts_with(lower_copy(input))) return candidate;
    }
    return {};
}

void move_selection(int delta) {
    if (state.results.empty()) return;
    state.selection = std::clamp(state.selection + delta, 0,
                                 static_cast<int>(state.results.size()) - 1);
    if (state.selection < state.scroll_offset) state.scroll_offset = state.selection;
    if (state.selection >= state.scroll_offset + kSelectableResults) {
        state.scroll_offset = state.selection - kSelectableResults + 1;
    }
    const int maximum_offset = std::max(0, static_cast<int>(state.results.size()) -
                                           kSelectableResults);
    state.scroll_offset = std::clamp(state.scroll_offset, 0, maximum_offset);
    state.render_dirty = true;
}

std::wstring url_encode(const std::wstring& source) {
    const std::string bytes = utf8(source);
    std::ostringstream output;
    output << std::uppercase << std::hex;
    for (unsigned char byte : bytes) {
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
            byte == '.' || byte == '~') output << static_cast<char>(byte);
        else if (byte == ' ') output << '+';
        else output << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(byte);
    }
    return wide(output.str());
}

void hide_launcher();
HRESULT position_and_resize();

CommandJob* find_job(std::uint64_t id) {
    for (const auto& job : state.jobs) {
        if (job->id == id) return job.get();
    }
    return nullptr;
}

void append_job_output(CommandJob& job, const char* bytes, size_t length) {
    std::scoped_lock lock(job.output_mutex);
    for (size_t index = 0; index < length; ++index) {
        const unsigned char value = static_cast<unsigned char>(bytes[index]);
        if (job.carriage_return) {
            job.carriage_return = false;
            if (value == '\n') {
                job.output.push_back('\n');
                continue;
            }
            const size_t line = job.output.find_last_of('\n');
            job.output.resize(line == std::string::npos ? 0 : line + 1);
        }
        if (job.osc) {
            if (value == 7) job.osc = false;
            else if (value == 27) job.escape = true;
            else if (job.escape && value == '\\') {
                job.osc = false;
                job.escape = false;
            }
            continue;
        }
        if (job.csi) {
            if (value >= 0x40 && value <= 0x7e) job.csi = false;
            continue;
        }
        if (job.escape) {
            job.escape = false;
            if (value == '[') job.csi = true;
            else if (value == ']') job.osc = true;
            continue;
        }
        if (value == 27) {
            job.escape = true;
        } else if (value == '\r') {
            job.carriage_return = true;
        } else if (value == '\b') {
            const size_t line = job.output.find_last_of('\n');
            if (!job.output.empty() &&
                (line == std::string::npos || job.output.size() > line + 1)) {
                job.output.pop_back();
            }
        } else if (value == '\t') {
            job.output.append(4, ' ');
        } else if (value == '\n' || value >= 0x20) {
            job.output.push_back(static_cast<char>(value));
        }
    }
    constexpr size_t maximum_output = 512 * 1024;
    if (job.output.size() > maximum_output) {
        const size_t keep_from = job.output.size() - maximum_output;
        const size_t next_line = job.output.find('\n', keep_from);
        job.output.erase(0, next_line == std::string::npos ? keep_from : next_line + 1);
    }
}

void show_notification(const std::wstring& title, const std::wstring& body, bool failed = false) {
    NOTIFYICONDATAW notification{};
    notification.cbSize = sizeof(notification);
    notification.hWnd = state.window;
    notification.uID = 7;
    notification.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    notification.uCallbackMessage = WM_APP + 43;
    notification.hIcon = LoadIconW(state.instance, MAKEINTRESOURCEW(1));
    if (!notification.hIcon) {
        notification.hIcon = LoadIconW(nullptr, !failed ? IDI_INFORMATION : IDI_ERROR);
    }
    wcsncpy(notification.szTip, L"Kalwer",
            ARRAYSIZE(notification.szTip) - 1);
    if (!state.notification_icon_added) {
        state.notification_icon_added = Shell_NotifyIconW(NIM_ADD, &notification) != FALSE;
    }
    notification.uFlags = NIF_INFO;
    notification.dwInfoFlags = failed ? NIIF_ERROR : NIIF_INFO;
    wcsncpy(notification.szInfoTitle, title.c_str(), ARRAYSIZE(notification.szInfoTitle) - 1);
    wcsncpy(notification.szInfo, body.c_str(), ARRAYSIZE(notification.szInfo) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &notification);
}

void show_job_notification(const CommandJob& job) {
    const bool failed = job.exit_code.load() != 0;
    show_notification(failed ? L"Kalwer command failed" : L"Kalwer command finished",
                      job.command.substr(0, 180) + L"\nexit " + std::to_wstring(job.exit_code.load()), failed);
}

void read_job_output(CommandJob* job) {
    char buffer[4096];
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(job->output_read, buffer, sizeof(buffer), &read, nullptr) || !read) break;
        append_job_output(*job, buffer, read);
        PostMessageW(state.window, kCommandChangedMessage,
                     static_cast<WPARAM>(job->id), 0);
    }
}

void write_queued_job_input(CommandJob* job) {
    for(;;){
        std::string input;
        {std::unique_lock lock(job->input_mutex);job->input_wake.wait(lock,[&]{return job->input_stopped || !job->pending_input.empty();});if(job->input_stopped)return;input=std::move(job->pending_input.front());job->pending_input.pop_front();}
        size_t offset=0;
        while(offset<input.size()){
            DWORD written=0;
            if(!WriteFile(job->input_write,input.data()+offset,static_cast<DWORD>(std::min<size_t>(4096,input.size()-offset)),&written,nullptr) || written==0)return;
            offset+=written;
        }
    }
}

void wait_for_job(CommandJob* job) {
    WaitForSingleObject(job->process, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(job->process, &exit_code);
    job->exit_code.store(exit_code);
    job->finished_at = std::chrono::steady_clock::now();
    job->running.store(false);

    // ConPTY streams partial lines correctly through a blocking ReadFile, but
    // owns the output pipe until its HPCON is closed. Closing it after the
    // client exits provides EOF; joining the reader then guarantees the final
    // output is visible before the completion notification is posted.
    if (job->pseudo_console) {
        ClosePseudoConsole(job->pseudo_console);
        job->pseudo_console = nullptr;
    }
    {std::lock_guard lock(job->input_mutex);job->input_stopped=true;job->pending_input.clear();}
    job->input_wake.notify_one();
    if(job->writer.joinable())job->writer.join();
    if (job->reader.joinable()) job->reader.join();
    job->reaped.store(true);
    PostMessageW(state.window, kCommandChangedMessage,
                 static_cast<WPARAM>(job->id), 1);
}

std::unique_ptr<CommandJob> create_command_job(const std::wstring& command) {
    if (trim_copy(command).empty()) return {};
    auto job = std::make_unique<CommandJob>();
    job->id = ++state.next_job_id;
    job->command = command;
    std::wstring shell_command=command;
    if(command.find_first_of(L"\r\n")!=std::wstring::npos) {
        wchar_t folder[MAX_PATH+1]{},file[MAX_PATH+1]{};
        if(!GetTempPathW(MAX_PATH,folder) || !GetTempFileNameW(folder,L"klw",0,file))return {};
        job->script.path=file;
        auto batch=job->script.path;batch+=L".cmd";
        std::error_code ec;std::filesystem::rename(job->script.path,batch,ec);if(ec)return {};
        job->script.path=batch;
        std::ofstream out(batch,std::ios::binary);
        out<<"@echo off\r\nchcp 65001 >nul\r\n";
        auto body=utf8(command);for(size_t i=0;i<body.size();i++){if(body[i]=='\n' && (i==0 || body[i-1]!='\r'))out<<'\r';out<<body[i];}out<<"\r\n";out.close();if(!out)return {};
        shell_command=L"\"\""+batch.wstring()+L"\"\"";
    }

    HANDLE input_read = nullptr;
    HANDLE output_write = nullptr;
    if (!CreatePipe(&input_read, &job->input_write, nullptr, 0) ||
        !CreatePipe(&job->output_read, &output_write, nullptr, 0)) {
        if (input_read) CloseHandle(input_read);
        if (output_write) CloseHandle(output_write);
        if (job->input_write) CloseHandle(job->input_write);
        if (job->output_read) CloseHandle(job->output_read);
        return {};
    }
    HRESULT result = CreatePseudoConsole(COORD{72, 22}, input_read, output_write, 0,
                                         &job->pseudo_console);
    CloseHandle(input_read);
    CloseHandle(output_write);
    if (FAILED(result)) {
        CloseHandle(job->input_write);
        CloseHandle(job->output_read);
        return {};
    }

    SIZE_T attribute_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
    auto attributes = static_cast<PPROC_THREAD_ATTRIBUTE_LIST>(
        HeapAlloc(GetProcessHeap(), 0, attribute_size));
    if (!attributes || !InitializeProcThreadAttributeList(attributes, 1, 0,
                                                           &attribute_size) ||
        !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                   job->pseudo_console, sizeof(HPCON), nullptr, nullptr)) {
        if (attributes) HeapFree(GetProcessHeap(), 0, attributes);
        ClosePseudoConsole(job->pseudo_console);
        CloseHandle(job->input_write);
        CloseHandle(job->output_read);
        return {};
    }

    wchar_t command_processor[32768]{};
    ExpandEnvironmentStringsW(L"%ComSpec%", command_processor,
                              static_cast<DWORD>(std::size(command_processor)));
    // Run the command directly under the user's configured command processor.
    // A temporary wrapper combined with CREATE_NO_WINDOW prevented ConPTY from
    // attaching correctly on real Windows: the process lived forever while
    // neither output nor input reached Kalwer. The pseudoconsole is the window,
    // so it must be created with the same flags used by Microsoft's ConPTY path.
    std::wstring command_line = L"\"" + std::wstring(command_processor) +
        L"\" /d /q /c " + shell_command;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    // Explicit null standard handles let ConPTY establish its own streams.
    // Otherwise Windows can duplicate a parent's redirected console handles
    // even with bInheritHandles=FALSE (for example when launched from a shell).
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(nullptr, command_line.data(), nullptr, nullptr,
        FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
        nullptr, nullptr, &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    HeapFree(GetProcessHeap(), 0, attributes);
    if (!created) {
        ClosePseudoConsole(job->pseudo_console);
        CloseHandle(job->input_write);
        CloseHandle(job->output_read);
        return {};
    }
    job->process = process.hProcess;
    job->process_thread = process.hThread;
    job->writer = std::thread(write_queued_job_input,job.get());
    job->reader = std::thread(read_job_output, job.get());
    job->waiter = std::thread(wait_for_job, job.get());
    return job;
}

bool copy_text_to_clipboard(const std::wstring& text) {
    return kalwer::winfiles::copy_text_to_clipboard(state.window, text);
}

std::wstring clipboard_text() {
    std::wstring result;
    if (!OpenClipboard(state.window)) return result;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data));
        if (text) {
            result = text;
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return result;
}

void open_popup_shell() {
    state.popup_open = true;
    state.popup_closing = false;
    state.popup_opened_at = std::chrono::steady_clock::now();
    state.popup_selection_anchor = 0;
    state.popup_selection_end = 0;
    state.popup_selecting = false;
    state.popup_hover = PopupButton::none;
    state.popup_pressed = PopupButton::none;
    state.render_dirty = true;
    position_and_resize();
    SetFocus(state.edit);
}

void open_popup(const kalwer::PopupDocument& document) {
    state.popup_job = nullptr;
    state.popup_document = document;
    state.popup_document_scroll = 0;
    open_popup_shell();
}

void open_job_popup(CommandJob* job, bool reopened = false) {
    if (!job) return;
    state.popup_document.reset();
    state.popup_job = job;
    job->interacted = reopened;
    open_popup_shell();
}

void start_command_popup(const std::wstring& command) {
    std::unique_ptr<CommandJob> job = create_command_job(command);
    if (!job) return;
    CommandJob* pointer = job.get();
    state.jobs.push_back(std::move(job));
    open_job_popup(pointer);
    // WM_CHAR for the Enter that activated the result is queued after the
    // WM_KEYDOWN handler returns. Do not leak that launch keystroke into a
    // freshly created interactive process (it would instantly accept prompts
    // such as `pause`). All later input is forwarded normally.
    state.suppress_popup_launch_char = true;
}

void write_job_input(const char* data, DWORD size) {
    if (!state.popup_job || !state.popup_job->running.load() ||
        !state.popup_job->input_write) return;
    state.popup_job->interacted = true;
    {std::lock_guard lock(state.popup_job->input_mutex);if(state.popup_job->input_stopped)return;state.popup_job->pending_input.emplace_back(data,size);}
    state.popup_job->input_wake.notify_one();
}

void copy_job_output() {
    if (state.popup_document) { copy_text_to_clipboard(wide(state.popup_document->body)); return; }
    if (!state.popup_job) return;
    std::string output;
    {
        std::scoped_lock lock(state.popup_job->output_mutex);
        output = state.popup_job->output;
    }
    state.popup_job->interacted = true;
    copy_text_to_clipboard(wide(output));
}

float popup_elapsed_ms() {
    const auto now = std::chrono::steady_clock::now();
    if (state.popup_closing) return std::max(0.0f, state.popup_close_origin -
        std::chrono::duration<float, std::milli>(now - state.popup_closed_at).count());
    return std::chrono::duration<float, std::milli>(now - state.popup_opened_at).count();
}

void close_popup(bool background, bool terminate) {
    if (state.popup_closing || !state.popup_open) return;
    state.popup_close_origin = std::min(popup_elapsed_ms(),
        static_cast<float>(state.popup_line_ms + 170 + state.popup_expand_ms));
    state.popup_closed_at = std::chrono::steady_clock::now();
    state.popup_closing = true;
    if (state.popup_game) {state.popup_game->focus(false);}
    if(state.popup_browser)state.popup_browser->shutdown();
    if(state.popup_fred)state.popup_fred->focus(false);
    state.popup_selecting = false; state.popup_pressed = PopupButton::none;
    ReleaseCapture();
    CommandJob* job = state.popup_job;
    if (background && job) job->background = true;
    if (terminate && job && job->running.load() && job->process) TerminateProcess(job->process, 130);
    state.render_dirty = true;
}

void add_background_results(std::vector<AppEntry>& output, const std::wstring& filter) {
    const std::wstring lowered = lower_copy(trim_copy(filter));
    for (auto iterator = state.jobs.rbegin(); iterator != state.jobs.rend(); ++iterator) {
        const CommandJob& job = **iterator;
        if (!job.background) continue;
        if (!lowered.empty() && lower_copy(job.command).find(lowered) == std::wstring::npos) {
            continue;
        }
        AppEntry result;
        result.title = job.running.load()
            ? L"BACKGROUND · RUNNING"
            : L"BACKGROUND · EXIT " + std::to_wstring(job.exit_code.load());
        result.subtitle = job.command;
        result.link = L"::background";
        result.payload = std::to_wstring(job.id);
        output.push_back(std::move(result));
    }
}

bool launch_application(const AppEntry& result, bool elevated = false) {
    if (elevated) {
        SHELLEXECUTEINFOW execution{};
        execution.cbSize = sizeof(execution);
        execution.hwnd = state.window;
        execution.lpVerb = L"runas";
        execution.lpFile = result.link.c_str();
        execution.nShow = SW_SHOWNORMAL;
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName(result.link.c_str(), nullptr, &item, 0, nullptr)) && item) {
            execution.fMask = SEE_MASK_IDLIST | SEE_MASK_INVOKEIDLIST;
            execution.lpIDList = item;
        }
        const bool launched = ShellExecuteExW(&execution) != FALSE;
        const DWORD error = GetLastError();
        if (item) CoTaskMemFree(item);
        if (launched) return true;
        open_popup({"RUN AS ADMINISTRATOR", "Elevation was cancelled or this app does not support administrator activation. Error " + std::to_string(error)});
        return false;
    }
    if (!result.app_user_model_id.empty()) {
        ComPtr<IApplicationActivationManager> activation;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr,
                                       CLSCTX_LOCAL_SERVER,
                                       IID_PPV_ARGS(activation.GetAddressOf())))) {
            DWORD process_id = 0;
            if (SUCCEEDED(activation->ActivateApplication(
                    result.app_user_model_id.c_str(), nullptr, AO_NONE, &process_id))) return true;
        }
    }
    const std::wstring target = result.link.wstring();
    PIDLIST_ABSOLUTE item = nullptr;
    if (SUCCEEDED(SHParseDisplayName(target.c_str(), nullptr, &item, 0, nullptr)) && item) {
        SHELLEXECUTEINFOW execution{};
        execution.cbSize = sizeof(execution);
        execution.fMask = SEE_MASK_IDLIST | SEE_MASK_INVOKEIDLIST;
        execution.hwnd = state.window;
        execution.nShow = SW_SHOWNORMAL;
        execution.lpIDList = item;
        const bool launched = ShellExecuteExW(&execution) != FALSE;
        CoTaskMemFree(item);
        if (launched) return true;
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(state.window, L"open", target.c_str(),
                                                    nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void setup_everything() {
    // Let the browser and Windows handle the vendor's download and installation.
    // Kalwer does not embed, extract, or elevate a third-party executable.
    constexpr wchar_t url[] = L"https://www.voidtools.com/downloads/";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(state.window, L"open", url,
                                               nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
        open_popup({"EVERYTHING SETUP", "Could not open your browser. Visit https://www.voidtools.com/downloads/ to install Everything."}); return;
    }
    open_popup({"EVERYTHING SETUP", "The official Everything download page is open in your browser. Download and install Everything, keeping its service enabled. Then type :query in Kalwer. Existing installations are reused. Kalwer does not install third-party software itself."});
}

const wchar_t* settings_titles[] = {
    L"Start Kalwer at sign-in", L"Prompt retention", L"Popup line animation",
    L"Popup expansion animation", L"Command auto-close", L"Kalwer dither",
    L"Color theme", L"Surface opacity", L"Dither dot size", L"Popup dither",
    L"Black-and-white backdrop", L"Keep Kalwer halftone", L"Keep popup halftone",
    L"Automatic updates (stable releases)"
};
HFONT settings_font=nullptr;
void refresh_settings_controls() {
    if(!state.settings_window) return;
    for(int row=0;row<14;++row) {
        HWND control=GetDlgItem(state.settings_window,200+row);
        if(row==0 || row>=10) {
            bool value=row==0?autostart_enabled():row==10?kalwer::appearance.bw:row==11?kalwer::appearance.keep_halftone:row==12?kalwer::appearance.popup_keep_halftone:automatic_updates.load();
            SendMessageW(control,BM_SETCHECK,value?BST_CHECKED:BST_UNCHECKED,0);
        } else if(row==5 || row==6 || row==9) {
            SendMessageW(control,CB_SETCURSEL,row==5?kalwer::appearance.mode:row==6?kalwer::appearance.theme:kalwer::appearance.popup_mode,0);
        } else {
            unsigned value=row==1?state.prompt_retention_ms:row==2?state.popup_line_ms:row==3?state.popup_expand_ms:row==4?state.output_close_ms:row==7?kalwer::appearance.opacity:kalwer::appearance.scale;
            auto text=std::to_wstring(value)+(row<=4?L" ms":row==7?L"%":L" px");
            SetWindowTextW(control,text.c_str());
        }
    }
}
LRESULT CALLBACK settings_window_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    switch(message) {
        case WM_COMMAND: {
            int id=LOWORD(wparam),row=id%100;
            if(id==IDOK || id==IDCANCEL) { DestroyWindow(window); return 0; }
            if(row<14 && id>=200 && id<500) {
                if((row==5 || row==6 || row==9) && HIWORD(wparam)==CBN_SELCHANGE) {
                    int choice=static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lparam),CB_GETCURSEL,0,0));
                    const int count = static_cast<int>(row == 6 ? kalwer::themes.size() : kalwer::dithers.size());
                    if(choice >= 0 && choice < count) {
                        (row==5?kalwer::appearance.mode:row==6?kalwer::appearance.theme:kalwer::appearance.popup_mode)=choice;
                        save_settings(); state.render_dirty=true;
                    }
                } else if(HIWORD(wparam)==BN_CLICKED) {
                    int previous=state.selection; state.selection=row;
                    adjust_setting(id>=300 && id<400?-1:1); state.selection=previous;
                }
                refresh_settings_controls();
            }
            return 0;
        }
        case WM_CLOSE: DestroyWindow(window); return 0;
        case WM_DESTROY:
            state.settings_window=nullptr;
            if(settings_font) { DeleteObject(settings_font); settings_font=nullptr; }
            return 0;
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
void open_settings_popup() {
    if(state.settings_window) { SetForegroundWindow(state.settings_window); return; }
    WNDCLASSW cls{}; cls.lpfnWndProc=settings_window_proc; cls.hInstance=state.instance;
    cls.lpszClassName=L"KalwerSettingsPopup"; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    RegisterClassW(&cls);
    POINT cursor{}; GetCursorPos(&cursor); MONITORINFO monitor{}; monitor.cbSize=sizeof(monitor);
    GetMonitorInfoW(MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST),&monitor);
    float scale=std::min({state.render.scale,(monitor.rcWork.bottom-monitor.rcWork.top-70)/610.f,(monitor.rcWork.right-monitor.rcWork.left-32)/610.f});
    scale=std::max(.75f,scale);
    auto px=[scale](int value){return static_cast<int>(value*scale);};
    RECT rect{0,0,px(610),px(590)};
    constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU;
    AdjustWindowRectEx(&rect,style,FALSE,WS_EX_CONTROLPARENT|WS_EX_TOOLWINDOW);
    int width=rect.right-rect.left,height=rect.bottom-rect.top;
    state.settings_window=CreateWindowExW(WS_EX_CONTROLPARENT|WS_EX_TOOLWINDOW,cls.lpszClassName,L"Kalwer settings",style,
        monitor.rcWork.left+(monitor.rcWork.right-monitor.rcWork.left-width)/2,
        monitor.rcWork.top+(monitor.rcWork.bottom-monitor.rcWork.top-height)/2,width,height,nullptr,nullptr,state.instance,nullptr);
    if(!state.settings_window) return;
    settings_font=CreateFontW(-px(16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    auto add=[&](const wchar_t* type,const wchar_t* text,DWORD flags,int x,int y,int w,int h,int id) {
        HWND control=CreateWindowExW(0,type,text,WS_CHILD|WS_VISIBLE|flags,px(x),px(y),px(w),px(h),state.settings_window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),state.instance,nullptr);
        SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(settings_font),TRUE); return control;
    };
    add(L"STATIC",L"Changes are saved automatically.",0,22,16,560,26,0);
    for(int row=0;row<14;++row) {
        int y=48+row*35;
        if(row==0 || row>=10) {
            add(L"BUTTON",settings_titles[row],BS_AUTOCHECKBOX|WS_TABSTOP,22,y,555,30,200+row);
        } else {
            add(L"STATIC",settings_titles[row],SS_CENTERIMAGE,22,y,295,30,0);
            if(row==5 || row==6 || row==9) {
                HWND combo=add(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL,325,y,260,220,200+row);
                const auto count = row == 6 ? kalwer::themes.size() : kalwer::dithers.size();
                for (size_t i = 0; i < count; ++i) {
                    auto label = wide(row == 6 ? kalwer::themes[i].name : kalwer::dithers[i]);
                    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
                }
            } else {
                add(L"BUTTON",L"−",WS_TABSTOP,325,y,40,30,300+row);
                add(L"STATIC",L"",SS_CENTER|SS_CENTERIMAGE,370,y,160,30,200+row);
                add(L"BUTTON",L"+",WS_TABSTOP,540,y,40,30,400+row);
            }
        }
    }
    add(L"BUTTON",L"Done",WS_TABSTOP|BS_DEFPUSHBUTTON,475,548,110,30,IDOK);
    refresh_settings_controls();
    hide_launcher();
    ShowWindow(state.settings_window,SW_SHOW); SetForegroundWindow(state.settings_window);
    SetFocus(GetDlgItem(state.settings_window,200));
}

void open_file_popup(const std::string &service,
                     const std::wstring &path = {}) {
  open_popup({service.empty()      ? "Files"
              : service == "memes" ? "Memes"
              : service == "notes" ? "Notes"
                                   : "Binup",
              ""});
  auto p = std::make_shared<kalwer::winfiles::Panel>();
  p->owner = state.window;
  p->service = service;
  p->meme = service == "memes";
  p->load_places();
  p->close = [] { close_popup(false, false); };
  state.popup_browser = p;
  if (service.empty())
    p->browse(path);
  else
    p->fetch();
  state.opening = state.closing = false;
  position_and_resize();
}
void show_shared_files(const std::vector<std::filesystem::path> &paths) {
  if (paths.empty() || paths.size() > 16)
    return;
  if (state.popup_browser) {
    state.popup_browser->shutdown();
    state.popup_browser.reset();
  }
  open_popup({"Share", ""});
  auto p = std::make_shared<kalwer::winfiles::Panel>();
  p->owner = state.window;
  p->close = [] { close_popup(false, false); };
  p->load_places();
  state.popup_browser = p;
  position_and_resize();
  ++p->generation;
  p->incoming = true;
  p->shared_paths = paths;
  p->entries.clear();
  for (auto &path : paths) {
    kalwer::winfiles::Entry e;
    e.path = path;
    e.name = path.filename().wstring();
    p->entries.push_back(e);
  }
  p->filter();
  p->selected = paths.front();
  p->preview = p->review = false;
  state.visible = true;
  state.closing = state.opening = false;
  ShowWindow(state.window, SW_SHOW);
  SetForegroundWindow(state.window);
  SetFocus(state.edit);
  state.render_dirty = true;
}
void install_send_to() {
  PWSTR raw = nullptr;
  if (FAILED(
          SHGetKnownFolderPath(FOLDERID_SendTo, KF_FLAG_CREATE, nullptr, &raw)))
    return;
  auto path = std::filesystem::path(raw) / L"Kalwer.lnk";
  CoTaskMemFree(raw);
  if (std::filesystem::exists(path))
    return;
  ComPtr<IShellLinkW> link;
  ComPtr<IPersistFile> file;
  if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(link.GetAddressOf())))) {
    link->SetPath(executable_path().c_str());
    link->SetArguments(L"--share");
    link->SetIconLocation(executable_path().c_str(), 0);
    if (SUCCEEDED(link.As(&file)))
      file->Save(path.c_str(), TRUE);
  }
}

void open_notes_command(const std::wstring &input) {
  auto command = kalwer::notes::parse(utf8(input));
  if (command.name == "help") {
    open_popup({"NOTES", kalwer::notes::help});
    return;
  }
  if (command.name == "web") {
    ShellExecuteW(state.window, L"open", L"https://notes.aridlin.pl", nullptr,
                  nullptr, SW_SHOWNORMAL);
    return;
  }
  open_popup({"Notes", ""});
  auto p = std::make_shared<kalwer::winfiles::Panel>();
  p->owner = state.window;
  p->service = "notes";
  p->note_saved = [] { SetWindowTextW(state.edit, L"*read"); };
  p->close = [] { close_popup(false, false); };
  state.popup_browser = p;
  position_and_resize();
  if (command.name == "login")
    p->notes_login();
  else
    p->notes_fetch(command);
}

struct DownloadCheck {
    std::string endpoint;
    std::string link;
    bool available = false;
};

kalwer::LatestWorker<DownloadCheck, DownloadCheck> download_worker([](DownloadCheck check) {
    std::vector<std::uint8_t> body;
    check.available = http_get(wide(check.endpoint + "health"), &body, nullptr, 4000, 128)
        && std::string(body.begin(), body.end()) == kalwer::video_download::health_response;
    return check;
});

void show_launcher_notice(const char* text);
void schedule_delayed_input(bool paste);

void open_video_download(bool configure) {
    const auto input = utf8(window_text(state.edit));
    const auto argument = kalwer::video_download::argument(input);
    if (configure) {
        if (auto endpoint = kalwer::video_download::endpoint(argument)) {
            download_server = std::move(*endpoint);
            save_settings();
            show_launcher_notice("Download server saved.");
            return;
        }
        show_launcher_notice(kalwer::video_download::setup);
        return;
    }
    download_worker.submit({download_server,
        std::string(argument)});
}

void activate_selection(bool elevated = false) {
    if(state.search_pending) { state.pending_activate=true; state.pending_elevated=elevated; return; }
    if (state.results.empty()) return;
    const AppEntry& result = state.results[static_cast<size_t>(state.selection)];
    if(result.link==L"::groups"){edit_groups();update_results();return;}
    if(result.link==L"::group"){SetWindowTextW(state.edit,(L"&"+result.payload+L" ").c_str());SendMessageW(state.edit,EM_SETSEL,-1,-1);return;}
    if(result.link==L"::notes"){open_notes_command(result.payload);return;}
    if (result.link == L"::slash") {
        const auto name = utf8(result.payload);
        if (name == kalwer::video_download::command || name == kalwer::video_download::server_command) {
            open_video_download(name == kalwer::video_download::server_command);
        } else if (name == "/delaypress" || name == "/manualpaste") {
            schedule_delayed_input(name == "/manualpaste");
        } else if(name=="/file"||name=="/memes"||name=="/binup"){
            auto input=window_text(state.edit);auto path=name=="/file"?trim_copy(input.substr(std::min<size_t>(5,input.size()))):L"";
            if(path.size()>1&&path.front()==L'"'&&path.back()==L'"')path=path.substr(1,path.size()-2);
            open_file_popup(name=="/file"?"":name.substr(1),path);
        }
        else if (kalwer::games::is_command(name)) {
            state.popup_game = std::make_unique<kalwer::games::Game>(kalwer::games::command_kind(name));
            state.popup_game->focus(GetForegroundWindow() == state.window);
            state.game_last = std::chrono::steady_clock::now();
            state.opening = state.closing = false;
            open_popup({kalwer::games::name(state.popup_game->kind), ""});
        }
        else if(name=="/fred") {open_popup({"Fred",""});state.popup_fred=std::make_shared<kalwer::winfred::Session>();state.popup_fred->focus(GetForegroundWindow()==state.window);position_and_resize();}
        else if(name=="/kar-import") {
            auto query=window_text(state.edit);auto path=trim_copy(query.substr(std::min<size_t>(11,query.size())));
            if(path.size()>1 && path.front()==L'"' && path.back()==L'"')path=path.substr(1,path.size()-2);
            open_popup({"KAR ARTWORK",path.empty()?"Use /kar-import <path to art.karp>":kalwer::games::kar_pixels::import_art(std::filesystem::path(path),kalwer::wallet.path.parent_path()/"kar")});
        }
        else if(name=="/wad-import") {
            auto query=window_text(state.edit);auto path=trim_copy(query.substr(std::min<size_t>(11,query.size())));
            if(path.size()>1 && path.front()==L'"' && path.back()==L'"')path=path.substr(1,path.size()-2);
            open_popup({"WAD IMPORT",path.empty()?"Use /wad-import <path to .wad>":kalwer::koom::import_wad(std::filesystem::path(path))});
        }
        else if (name == "/unlockall") {open_popup({"GAMES",kalwer::wallet.unlock_games()?"All games are unlocked.":"Could not save unlocks. Nothing changed."});}
        else if (name == "/koins") open_popup({"KOINS",std::to_string(kalwer::wallet.balance)+" koins\n"+std::to_string(kalwer::wallet.wins)+" wins\n\nUse /shop for permanent minigame boards, variants and cosmetics. Base games and retries are free."});
        else if(name=="/categories"){edit_groups();update_results();}
        else if(name=="/malcip"){auto module=local_data_directory()/L"malcip"/L"malcip.exe";if(std::filesystem::is_regular_file(module))ShellExecuteW(state.window,L"open",module.c_str(),L"toggle",nullptr,SW_SHOWNORMAL);else open_popup({"MALCIP","Install the Windows MALCIP companion in your Kalwer data folder first."});}
        else if (name == "/config-save") open_popup({"CONFIG",kalwer::appearance.save("preset.ini")?"Appearance preset saved.":"Could not save preset."});
        else if (name == "/config-load") {bool ok=kalwer::appearance.load("preset.ini");if(ok)save_settings();open_popup({"CONFIG",ok?"Preset restored.":"No readable preset found."});}
        else if (name == "/config") open_settings_popup();
        else if (name == "/help") {auto help=kalwer::help();help.body+="\nNOTES\n";help.body+=kalwer::notes::help;open_popup(help);}
        else if (name == "/updates") { update_failed_on_launch = false; request_update_check(true); open_popup({"KALWER UPDATES", "Running v" + utf8(kKalwerVersion) + "\n\n" + update_status.get()}); }
        else if (name == "/index") open_popup({"SYSTEM FILE SEARCH", file_index.status() + "\n\nEverything supplies the system-wide index. NTFS/ReFS volumes update live. Use Everything's folder-indexing options for other filesystems or network shares.\n\n/index-setup: official Everything download page\n/reindex: ask Everything to rebuild"});
        else if (name == "/index-setup") setup_everything();
        else if (name == "/about") open_popup(kalwer::about());
        else if (name == "/exit") DestroyWindow(state.window);
        else if (name == "/settings") { open_settings_popup(); } else if (name == "/reindex") {
            file_index.refresh();
            open_popup({"FILE INDEX", "Everything was asked to rebuild its index.\n\nUse :query when it is ready. If Everything is missing, run /index-setup.\n"});
        } else for (const auto& c : kalwer::commands) if (c.name == name) {
            const auto replacement = wide(std::string(c.replacement));
            SetWindowTextW(state.edit, replacement.c_str());
            SendMessageW(state.edit, EM_SETSEL, replacement.size(), replacement.size());
            break;
        }
        return;
    }
    if (result.link == L"::exit") {
        DestroyWindow(state.window);
        return;
    }
    if (result.link == L"::settings") { open_settings_popup(); return; }
    if (result.link == L"::info") return;
    if (result.link == L"::ssh") {
        if(kalwer::ssh::safe_alias(utf8(result.payload))) start_command_popup(L"ssh " + result.payload);
        return;
    }
    if (result.link == L"::copy") {
        if(!copy_text_to_clipboard(result.payload))return;
    } else if (result.link == L"::calculator") {
        if(copy_text_to_clipboard(result.payload.empty() ? result.title : result.payload))kalwer::calculator_completed(utf8(window_text(state.edit)));
    } else if (result.link == L"::google") {
        const std::wstring url = L"https://www.google.com/search?q=" +
                                 url_encode(result.subtitle);
        ShellExecuteW(state.window, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (result.link == L"::command") {
        const auto command = result.payload.empty() ? result.subtitle : result.payload;
        if (elevated) {
            const auto module = executable_path();
            const auto parameters = L"--admin-command " + quote_argument(command);
            SHELLEXECUTEINFOW execution{};
            execution.cbSize = sizeof(execution); execution.hwnd = state.window;
            execution.lpVerb = L"runas"; execution.lpFile = module.c_str();
            execution.lpParameters = parameters.c_str(); execution.nShow = SW_SHOWNORMAL;
            if (ShellExecuteExW(&execution)) hide_launcher();
            else open_popup({"RUN AS ADMINISTRATOR", "Elevation was cancelled or the command could not be started. Error " + std::to_string(GetLastError())});
        } else start_command_popup(command);
        return;
    } else if (result.link == L"::background") {
        try {
            open_job_popup(find_job(std::stoull(result.payload)), true);
        } catch (...) {
        }
        return;
    } else {
        if (!launch_application(result, elevated)) return;
        kalwer::wallet.credit(window_text(state.edit).starts_with(L":")?1:2,false);
    }
    hide_launcher();
}

void toggle_favorite() {
    if(state.search_pending) return;
    if (state.results.empty() || window_text(state.edit).substr(0, 1) == L":") return;
    const AppEntry& result = state.results[static_cast<size_t>(state.selection)];
    if (result.link.wstring().rfind(L"::", 0) == 0) return;
    const std::wstring key = lower_copy(result.link.wstring());
    const auto found = std::find(state.favorites.begin(), state.favorites.end(), key);
    if (found == state.favorites.end()) state.favorites.push_back(key);
    else state.favorites.erase(found);
    save_favorites();
    const std::wstring query = window_text(state.edit);
    update_results();
    set_window_text_preserving_end(state.edit, query);
}

HRESULT compile_shader(const char* source, const char* entry, const char* target,
                       ID3DBlob** output) {
    ComPtr<ID3DBlob> errors;
    const HRESULT result = D3DCompile(source, std::strlen(source), "kalwer-mask", nullptr,
                                     nullptr, entry, target,
                                     D3DCOMPILE_ENABLE_STRICTNESS |
                                         D3DCOMPILE_OPTIMIZATION_LEVEL3,
                                     0, output, errors.GetAddressOf());
    if (FAILED(result) && errors) {
        OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
    }
    return result;
}

const char* kVertexShader = R"hlsl(
struct Output { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
Output main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    Output output;
    output.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    output.uv = uv;
    return output;
})hlsl";

constexpr UINT kShaderParameterBytes = 64;

const char* kPixelShader = R"hlsl(
Texture2D ui_texture : register(t0);
Texture2D backdrop_texture : register(t1);
SamplerState ui_sampler : register(s0);
cbuffer Parameters : register(b0) {
    float2 logical_size;
    float opening;
    float selection_y;
    int has_results;
    int closing;
    float2 padding;
    float4 theme_accent;
    float4 signal_cream;
};

static const float bayer[64] = {
     0,48,12,60, 3,51,15,63, 32,16,44,28,35,19,47,31,
     8,56, 4,52,11,59, 7,55, 40,24,36,20,43,27,39,23,
     2,50,14,62, 1,49,13,61, 34,18,46,30,33,17,45,29,
    10,58, 6,54, 9,57, 5,53, 42,26,38,22,41,25,37,21
};

float ease_out_cubic(float value) {
    float inverse = 1.0 - saturate(value);
    return 1.0 - inverse * inverse * inverse;
}

float rounded_box(float2 value, float2 center, float2 half_size, float radius) {
    float2 q = abs(value - center) - half_size + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float4 ui = ui_texture.SampleLevel(ui_sampler, uv, 0);
    if(padding.x>.5){
        uint w,h;backdrop_texture.GetDimensions(w,h);float2 p=uv*float2(w,h);
        float3 value=backdrop_texture.Load(int3(min(int2(p),int2(w,h)-1),0)).rgb;
        float3 dark=padding.x>=10 || (int(padding.x)%10)==5?float3(0,0,0):theme_accent.rgb*.09;float d=length(frac(p)-.5);
        float3 dots=lerp(dark,lerp(dark,value,.5),1.-smoothstep(.36,.49,d));
        float panel_mask=smoothstep(0.0,0.1,ui.a);
        ui+=float4(dots*.8,.8)*(1.-ui.a)*panel_mask;
    }
    float2 pixel_position = uv * logical_size;

    if (has_results != 0 && signal_cream.a < -1.5) {
        float2 centerWin = float2(325.,selection_y+29.);
        float sd = rounded_box(pixel_position,centerWin,float2(300.,29.),6.);
        float mark = rounded_box(pixel_position,centerWin-float2(298.,0.),float2(2.,14.),2.);
        float weight = max(.13*(1.-smoothstep(-.5,.5,sd)),1.-smoothstep(-.5,.5,mark));
        ui=lerp(ui,float4(theme_accent.rgb,1.),weight);
    } else if (has_results != 0 && signal_cream.a < -.5) {
        float2 q = pixel_position - float2(25.,selection_y);
        float2 d = min(q,float2(600.,58.)-q);
        float edge = min(min(d.x,d.y), (min(q.x+58.-q.y,600.-q.x+q.y)-10.)*.707);
        if (edge >= 0.) ui=lerp(ui,float4(theme_accent.rgb,1.),edge<1.6 || q.x<5. ? 1. : .065);
    } else if (has_results != 0 && signal_cream.a > .5) {
        float x = pixel_position.x - 25.0;
        float y = pixel_position.y - selection_y;
        float inside = step(0.0, x) * (1.0 - step(600.0, x))
                     * step(0.0, y) * (1.0 - step(58.0, y));
        float rail = max(1.0 - step(3.0, x), step(55.0, y)) * inside;
        float marker = step(592.0, x) * (1.0 - step(597.0, x))
                     * step(25.0, y) * (1.0 - step(32.0, y)) * inside;
        float alpha = max(max(marker, rail), .10 * inside);
        ui = float4(lerp(theme_accent.rgb, signal_cream.rgb, marker) * alpha, alpha)
           + ui * (1.0 - alpha);
    } else if (has_results != 0) {
        float2 selection_center = float2(325.0, selection_y + 29.0);
        float box_distance = rounded_box(pixel_position, selection_center,
                                         float2(301.5, 30.5), 11.5);
        float inside = 1.0 - smoothstep(-0.2, 1.0, box_distance);
        float outline = 1.0 - smoothstep(0.75, 1.65, abs(box_distance));
        float4 fill = float4(0.31, 0.68, 0.47, 0.07 * inside);
        fill.rgb *= fill.a;
        ui = fill + ui * (1.0 - fill.a);
        float4 border = float4(theme_accent.rgb, 0.94 * outline);
        border.rgb *= border.a;
        ui = border + ui * (1.0 - border.a);
    }
    const float pitch = 8.0;
    float row = floor(pixel_position.y / pitch);
    float offset = fmod(row, 2.0) * pitch * 0.5;
    float column = floor((pixel_position.x - offset) / pitch);
    float2 center = float2((column + 0.5) * pitch + offset, (row + 0.5) * pitch);

    const float curve_origin = 286.0;
    const float halftone_start = 418.0;
    float depth = saturate((pixel_position.y - curve_origin) /
                           (logical_size.y - curve_origin));
    float tapered_depth = smoothstep(0.0, 1.0, depth);
    float radius = lerp(5.80, 0.42, pow(tapered_depth, 0.92));
    float density_depth = smoothstep(0.28, 1.0, depth);
    float density = 1.0 - 0.16 * pow(density_depth, 1.65);
    int bx = ((int)column % 8 + 8) % 8;
    int by = ((int)row % 8 + 8) % 8;
    float threshold = (bayer[by * 8 + bx] + 0.5) / 64.0;
    float site_visibility = density >= 0.999
        ? 1.0
        : 1.0 - smoothstep(density - 0.035, density + 0.035, threshold);
    float site_radius = radius * sqrt(max(site_visibility, 0.0));
    float2 delta = abs(pixel_position - center);
    float distance_to_site = signal_cream.a > .5 ? max(delta.x, delta.y) : length(delta);
    float antialias = max(fwidth(distance_to_site), 0.65);
    float dot = site_visibility < 0.01
        ? 0.0
        : 1.0 - smoothstep(site_radius - antialias, site_radius + antialias,
                           distance_to_site);
    float coverage = pixel_position.y < halftone_start ? 1.0 : dot;
    float reveal_front = closing != 0
        ? ease_out_cubic(opening) * (logical_size.y + 10.0)
        : 172.0 + ease_out_cubic(opening) * (logical_size.y - 170.0);
    float reveal = closing == 0 && pixel_position.y < 88.0
        ? 1.0
        : 1.0 - smoothstep(reveal_front - 2.0, reveal_front + 2.0, pixel_position.y);
    if(padding.x>0.5 && theme_accent.a<.5) coverage=1;
    if(padding.y>0) coverage=1;
    if (signal_cream.a < -1.5) {
        // Windows uses a short smooth fade below the selectable rows.
        // The red channel carries the bottom edge including multiline and banner offsets.
        float edge = signal_cream.r;
        coverage = has_results != 0 && pixel_position.x < 650.
            ? 1. - smoothstep(edge, edge + 17., pixel_position.y) : 1.;
    }
    return ui * (coverage * reveal);
})hlsl";

HRESULT create_device_independent_resources() {
    auto& render = state.render;
    D2D1_FACTORY_OPTIONS options{};
#ifdef _DEBUG
    options.debugLevel = D2D1_DEBUG_LEVEL_INFORMATION;
#endif
    HRESULT result = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                       __uuidof(ID2D1Factory1), &options,
                                       reinterpret_cast<void**>(render.d2d_factory.GetAddressOf()));
    if (FAILED(result)) return result;
    result = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(render.write_factory.GetAddressOf()));
    if (FAILED(result)) return result;
    result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(render.wic_factory.GetAddressOf()));
    if (FAILED(result)) return result;

    result = render.write_factory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 28.0f, L"en-US", render.character_format.GetAddressOf());
    if (FAILED(result)) return result;
    render.character_format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    render.character_format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    render.character_format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    result = render.write_factory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"en-US", render.signal_heading.GetAddressOf());
    if (FAILED(result)) return result;
    return refresh_text_formats();
}

HRESULT refresh_text_formats() {
    auto& render=state.render;
    if (!render.write_factory) return E_FAIL;
    HRESULT result;
    const wchar_t* family = kalwer::appearance.windows() ? L"Segoe UI" :
                            kalwer::appearance.press() ? L"IBM Plex Mono" : L"JetBrainsMono Nerd Font";
    result = render.write_factory->CreateTextFormat(
        family, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 20.0f, L"en-US", render.input_format.ReleaseAndGetAddressOf());
    if (FAILED(result)) return result;
    result = render.write_factory->CreateTextFormat(
        family, nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 15.33f, L"en-US", render.title_format.ReleaseAndGetAddressOf());
    if (FAILED(result)) return result;
    result = render.write_factory->CreateTextFormat(
        family, nullptr, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 10.67f, L"en-US", render.subtitle_format.ReleaseAndGetAddressOf());
    if (FAILED(result)) return result;
    result = render.write_factory->CreateTextFormat(
        family, nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 10.0f, L"en-US", render.tiny_format.ReleaseAndGetAddressOf());
    if (FAILED(result)) return result;
    result = render.write_factory->CreateTextFormat(
        kalwer::appearance.windows()?L"Consolas":family, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-US", render.terminal_format.ReleaseAndGetAddressOf());
    if (SUCCEEDED(result)) {
        render.terminal_format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return result;
}

HRESULT create_graphics_device() {
    auto& render = state.render;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    D3D_FEATURE_LEVEL actual_level{};
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0,
    };
    HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                       levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                                       render.d3d.GetAddressOf(), &actual_level,
                                       render.d3d_context.GetAddressOf());
    if (result == E_INVALIDARG) {
        result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels + 1, ARRAYSIZE(levels) - 1, D3D11_SDK_VERSION,
                                   render.d3d.GetAddressOf(), &actual_level,
                                   render.d3d_context.GetAddressOf());
    }
    if(FAILED(result)){
        render.d3d.Reset();render.d3d_context.Reset();
        result=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,flags,levels+1,ARRAYSIZE(levels)-1,D3D11_SDK_VERSION,render.d3d.GetAddressOf(),&actual_level,render.d3d_context.GetAddressOf());
    }
    if (FAILED(result)) return result;

    ComPtr<IDXGIDevice> dxgi_device;
    result = render.d3d.As(&dxgi_device);
    if (FAILED(result)) return result;
    result = render.d2d_factory->CreateDevice(dxgi_device.Get(), render.d2d_device.GetAddressOf());
    if (FAILED(result)) return result;
    result = render.d2d_device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                                     render.d2d_context.GetAddressOf());
    if (FAILED(result)) return result;
    render.d2d_context->SetUnitMode(D2D1_UNIT_MODE_DIPS);
    render.d2d_context->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    result = render.d2d_context->CreateSolidColorBrush(color(1, 1, 1),
                                                       render.brush.GetAddressOf());
    if (FAILED(result)) return result;

    ComPtr<ID3DBlob> vertex_blob;
    result = compile_shader(kVertexShader, "main", "vs_4_0", vertex_blob.GetAddressOf());
    if (FAILED(result)) return result;
    result = render.d3d->CreateVertexShader(vertex_blob->GetBufferPointer(),
                                             vertex_blob->GetBufferSize(), nullptr,
                                             render.vertex_shader.GetAddressOf());
    if (FAILED(result)) return result;
    ComPtr<ID3DBlob> pixel_blob;
    result = compile_shader(kPixelShader, "main", "ps_4_0", pixel_blob.GetAddressOf());
    if (FAILED(result)) return result;
    result = render.d3d->CreatePixelShader(pixel_blob->GetBufferPointer(),
                                            pixel_blob->GetBufferSize(), nullptr,
                                            render.pixel_shader.GetAddressOf());
    if (FAILED(result)) return result;

    D3D11_BUFFER_DESC constant_description{};
    constant_description.ByteWidth = kShaderParameterBytes;
    constant_description.Usage = D3D11_USAGE_DYNAMIC;
    constant_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constant_description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    result = render.d3d->CreateBuffer(&constant_description, nullptr,
                                      render.constants.GetAddressOf());
    if (FAILED(result)) return result;
    D3D11_SAMPLER_DESC sampler_description{};
    sampler_description.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.MaxLOD = D3D11_FLOAT32_MAX;
    return render.d3d->CreateSamplerState(&sampler_description,
                                           render.sampler.GetAddressOf());
}

HRESULT create_size_resources(UINT pixel_width, UINT pixel_height, float scale) {
    auto& render = state.render;
    render.reset_size_resources();
    render.pixel_width = pixel_width;
    render.pixel_height = pixel_height;
    render.scale = scale;

    ComPtr<IDXGIDevice> dxgi_device;
    HRESULT result = render.d3d.As(&dxgi_device);
    if (FAILED(result)) { state.graphics_stage = L"Query IDXGI device"; return result; }
    ComPtr<IDXGIAdapter> adapter;
    result = dxgi_device->GetAdapter(adapter.GetAddressOf());
    if (FAILED(result)) { state.graphics_stage = L"Get DXGI adapter"; return result; }
    ComPtr<IDXGIFactory2> factory;
    result = adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) { state.graphics_stage = L"Get DXGI factory"; return result; }

    DXGI_SWAP_CHAIN_DESC1 swap_description{};
    swap_description.Width = pixel_width;
    swap_description.Height = pixel_height;
    swap_description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    swap_description.SampleDesc.Count = 1;
    swap_description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_description.BufferCount = 2;
    swap_description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    swap_description.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    result = factory->CreateSwapChainForComposition(render.d3d.Get(), &swap_description,
                                                     nullptr, render.swap_chain.GetAddressOf());
    render.direct_composition = SUCCEEDED(result);
    if (FAILED(result) && result == E_NOTIMPL) {
        // Wine and some remote/legacy sessions do not expose DirectComposition.
        // Keep the real Windows path GPU-composited and use an opaque HWND swap
        // chain only as a compatibility/test fallback.
        swap_description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        result = factory->CreateSwapChainForHwnd(render.d3d.Get(), state.window,
                                                  &swap_description, nullptr, nullptr,
                                                  render.swap_chain.GetAddressOf());
    }
    if (FAILED(result)) { state.graphics_stage = L"Create composition swap chain"; return result; }

    ComPtr<ID3D11Texture2D> back_buffer;
    result = render.swap_chain->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf()));
    if (FAILED(result)) { state.graphics_stage = L"Get swap-chain buffer"; return result; }
    result = render.d3d->CreateRenderTargetView(back_buffer.Get(), nullptr,
                                                render.back_view.GetAddressOf());
    if (FAILED(result)) { state.graphics_stage = L"Create back-buffer view"; return result; }

    D3D11_TEXTURE2D_DESC ui_description{};
    ui_description.Width = pixel_width;
    ui_description.Height = pixel_height;
    ui_description.MipLevels = 1;
    ui_description.ArraySize = 1;
    ui_description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    ui_description.SampleDesc.Count = 1;
    ui_description.Usage = D3D11_USAGE_DEFAULT;
    ui_description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    result = render.d3d->CreateTexture2D(&ui_description, nullptr,
                                         render.ui_texture.GetAddressOf());
    if (FAILED(result)) { state.graphics_stage = L"Create finished-UI texture"; return result; }
    result = render.d3d->CreateShaderResourceView(render.ui_texture.Get(), nullptr,
                                                  render.ui_view.GetAddressOf());
    if (FAILED(result)) { state.graphics_stage = L"Create finished-UI shader view"; return result; }

    ComPtr<IDXGISurface> ui_surface;
    result = render.ui_texture.As(&ui_surface);
    if (FAILED(result)) { state.graphics_stage = L"Query finished-UI DXGI surface"; return result; }
    const D2D1_BITMAP_PROPERTIES1 bitmap_properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    result = render.d2d_context->CreateBitmapFromDxgiSurface(
        ui_surface.Get(), &bitmap_properties, render.ui_target.GetAddressOf());
    if (FAILED(result)) { state.graphics_stage = L"Bind Direct2D finished-UI target"; return result; }

    if (render.direct_composition) {
        result = DCompositionCreateDevice(dxgi_device.Get(), __uuidof(IDCompositionDevice),
                                          reinterpret_cast<void**>(render.composition.GetAddressOf()));
        if (FAILED(result)) { state.graphics_stage = L"Create DirectComposition device"; return result; }
        result = render.composition->CreateTargetForHwnd(state.window, TRUE,
                                                          render.composition_target.GetAddressOf());
        if (FAILED(result)) { state.graphics_stage = L"Create DirectComposition window target"; return result; }
        result = render.composition->CreateVisual(render.composition_visual.GetAddressOf());
        if (FAILED(result)) { state.graphics_stage = L"Create DirectComposition visual"; return result; }
        result = render.composition_visual->SetContent(render.swap_chain.Get());
        if (FAILED(result)) { state.graphics_stage = L"Attach swap chain to visual"; return result; }
        result = render.composition_target->SetRoot(render.composition_visual.Get());
        if (FAILED(result)) { state.graphics_stage = L"Attach visual to window"; return result; }
        result = render.composition->Commit();
        if (FAILED(result)) state.graphics_stage = L"Commit DirectComposition tree";
    }
    return result;
}

void set_brush(D2D1_COLOR_F value) {
    unsigned c=kalwer::appearance.tint((unsigned(value.r*255)<<16)|(unsigned(value.g*255)<<8)|unsigned(value.b*255));
    value.r=((c>>16)&255)/255.f;value.g=((c>>8)&255)/255.f;value.b=(c&255)/255.f;
    if(!state.popup_game && kalwer::appearance.mode && std::max({value.r,value.g,value.b})<.3f)value.a*=kalwer::appearance.opacity/100.f;
    state.render.brush->SetColor(value);
}

void fill_round(float left, float top, float right, float bottom, float radius,
                D2D1_COLOR_F value) {
    set_brush(value);
    state.render.d2d_context->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), radius, radius),
        state.render.brush.Get());
}

void stroke_round(float left, float top, float right, float bottom, float radius,
                  float width, D2D1_COLOR_F value) {
    set_brush(value);
    state.render.d2d_context->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), radius, radius),
        state.render.brush.Get(), width);
}

void draw_text(const std::wstring& text, IDWriteTextFormat* format,
               float left, float top, float right, float bottom, D2D1_COLOR_F value) {
    set_brush(value);
    state.render.d2d_context->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()),
                                        format, D2D1::RectF(left, top, right, bottom),
                                        state.render.brush.Get(),
                                        D2D1_DRAW_TEXT_OPTIONS_CLIP,
                                        DWRITE_MEASURING_MODE_NATURAL);
}

struct IconPixels { std::wstring key; UINT width=0,height=0; std::vector<BYTE> pixels; };

void trim_icon_padding(IconPixels& icon) {
    if (icon.pixels.empty()) return;
    UINT left = icon.width, top = icon.height, right = 0, bottom = 0;
    for (UINT y = 0; y < icon.height; ++y) {
        for (UINT x = 0; x < icon.width; ++x) {
            if (icon.pixels[(y * icon.width + x) * 4 + 3] < 16) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x + 1);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (left >= right || top >= bottom) return;
    const UINT width = right - left, height = bottom - top;
    if (width == icon.width && height == icon.height) return;
    std::vector<BYTE> cropped(width * height * 4);
    for (UINT y = 0; y < height; ++y)
        std::memcpy(cropped.data() + y * width * 4,
                    icon.pixels.data() + ((top + y) * icon.width + left) * 4, width * 4);
    icon.width = width;
    icon.height = height;
    icon.pixels = std::move(cropped);
}

void copy_icon_pixels(IWICImagingFactory* factory, IWICBitmap* bitmap, IconPixels& result) {
    if (!bitmap) return;
    ComPtr<IWICFormatConverter> converted;
    factory->CreateFormatConverter(converted.GetAddressOf());
    if (!converted || FAILED(converted->Initialize(bitmap, GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converted->GetSize(&result.width, &result.height)) ||
        result.width > 256 || result.height > 256) return;

    result.pixels.resize(result.width * result.height * 4);
    if (FAILED(converted->CopyPixels(nullptr, result.width * 4,
            static_cast<UINT>(result.pixels.size()), result.pixels.data()))) {
        result.pixels.clear();
        return;
    }
    for (size_t alpha = 3; alpha < result.pixels.size(); alpha += 4) {
        if (result.pixels[alpha]) return;
    }
    result.pixels.clear();
}

void copy_icon_handle(IWICImagingFactory* factory, HICON icon, IconPixels& result) {
    if (!icon) return;
    ComPtr<IWICBitmap> bitmap;
    factory->CreateBitmapFromHICON(icon, bitmap.GetAddressOf());
    DestroyIcon(icon);
    copy_icon_pixels(factory, bitmap.Get(), result);
}

void copy_shell_item_icon(IWICImagingFactory* factory, IShellItem* item, IconPixels& result) {
    ComPtr<IShellItemImageFactory> images;
    if (FAILED(item->QueryInterface(IID_PPV_ARGS(images.GetAddressOf())))) return;
    HBITMAP image = nullptr;
    if (FAILED(images->GetImage(SIZE{96,96},
            static_cast<SIIGBF>(SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY), &image)) || !image)
        return;
    ComPtr<IWICBitmap> bitmap;
    factory->CreateBitmapFromHBITMAP(image, nullptr, WICBitmapUsePremultipliedAlpha, bitmap.GetAddressOf());
    DeleteObject(image);
    copy_icon_pixels(factory, bitmap.Get(), result);
}

void copy_resource_icon(IWICImagingFactory* factory, const wchar_t* location, int index, IconPixels& result) {
    wchar_t expanded[32768]{};
    const DWORD length = ExpandEnvironmentStringsW(location, expanded, ARRAYSIZE(expanded));
    if (!length || length > ARRAYSIZE(expanded)) return;
    HICON icon = nullptr;
    if (SHDefExtractIconW(expanded, index, 0, &icon, nullptr, 64) != S_OK || !icon)
        ExtractIconExW(expanded, index, &icon, nullptr, 1);
    copy_icon_handle(factory, icon, result);
}

void copy_shortcut_icon(IWICImagingFactory* factory, IconPixels& result) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persisted;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(link.GetAddressOf()))) || FAILED(link.As(&persisted)) ||
        FAILED(persisted->Load(result.key.c_str(), STGM_READ))) return;

    wchar_t location[MAX_PATH]{};
    int index = 0;
    if (SUCCEEDED(link->GetIconLocation(location, ARRAYSIZE(location), &index)) && location[0])
        copy_resource_icon(factory, location, index, result);
    if (!result.pixels.empty()) return;
    wchar_t target[MAX_PATH]{};
    if (SUCCEEDED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) && target[0])
        copy_resource_icon(factory, target, 0, result);
    if (!result.pixels.empty()) return;

    PIDLIST_ABSOLUTE target_id = nullptr;
    if (SUCCEEDED(link->GetIDList(&target_id)) && target_id) {
        ComPtr<IShellItem> target_item;
        if (SUCCEEDED(SHCreateItemFromIDList(target_id, IID_PPV_ARGS(target_item.GetAddressOf()))))
            copy_shell_item_icon(factory, target_item.Get(), result);
        CoTaskMemFree(target_id);
    }
}

kalwer::LatestWorker<std::vector<std::wstring>,std::vector<IconPixels>> icon_worker([](std::vector<std::wstring> keys) {
    std::vector<IconPixels> output;
    const HRESULT initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    {
        ComPtr<IWICImagingFactory> factory;
        CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.GetAddressOf()));
        for(auto& key:keys) {
            IconPixels result; result.key=std::move(key);
            if (factory) {
                if (lower_copy(std::filesystem::path(result.key).extension().wstring()) == L".lnk") {
                    copy_shortcut_icon(factory.Get(), result);
                } else {
                    ComPtr<IShellItem> item;
                    if (SUCCEEDED(SHCreateItemFromParsingName(result.key.c_str(), nullptr,
                            IID_PPV_ARGS(item.GetAddressOf()))))
                        copy_shell_item_icon(factory.Get(), item.Get(), result);
                    if (result.pixels.empty()) {
                        SHFILEINFOW info{};
                        if (SHGetFileInfoW(result.key.c_str(), 0, &info, sizeof(info),
                                          SHGFI_ICON | SHGFI_LARGEICON))
                            copy_icon_handle(factory.Get(), info.hIcon, result);
                    }
                }
                trim_icon_padding(result);
            }
            output.push_back(std::move(result));
        }
    }
    if(SUCCEEDED(initialized)) CoUninitialize();
    return output;
});
bool icon_busy=false;
std::vector<std::wstring> icon_waiting;
void poll_icons() {
    if(auto reply=icon_worker.poll()) {
        icon_busy=false;
        for(auto& image:reply->value) {
            ComPtr<ID2D1Bitmap1> bitmap;
            if(!image.pixels.empty() && state.render.d2d_context) {
                const auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
                state.render.d2d_context->CreateBitmap(D2D1::SizeU(image.width,image.height),image.pixels.data(),image.width*4,&properties,bitmap.GetAddressOf());
            }
            state.render.icon_cache[image.key]=bitmap;
        }
        state.render_dirty=true;
    }
    if(!icon_busy && !icon_waiting.empty()) {
        icon_busy=true; icon_worker.submit(std::exchange(icon_waiting,{}));
    }
}
ComPtr<ID2D1Bitmap1> icon_for(const AppEntry& entry) {
    auto key=entry.link.wstring();
    auto found=state.render.icon_cache.find(key);
    if(found!=state.render.icon_cache.end()) return found->second;
    // Empty cache entries also mark pending/failed requests, so every frame cannot requeue them.
    if(icon_waiting.size()<32) { state.render.icon_cache.emplace(key,nullptr); icon_waiting.push_back(std::move(key)); }
    return {};
}

void draw_special_icon(const AppEntry& result, float x, float y) {
    if (!result.character_preview.empty()) {
        set_brush(color(0.70f, 0.94f, 0.78f, 1.0f));
        state.render.d2d_context->DrawTextW(result.character_preview.c_str(),
            static_cast<UINT32>(result.character_preview.size()), state.render.character_format.Get(),
            D2D1::RectF(x, y, x + 38, y + 38), state.render.brush.Get(),
            D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        return;
    }
    auto& context = state.render.d2d_context;
    const D2D1_COLOR_F bright = color(0.62f, 0.91f, 0.70f, 0.96f);
    fill_round(x + 2, y + 2, x + 36, y + 36, 16.0f, color(0.09f, 0.25f, 0.15f, 0.59f));
    set_brush(bright);
    if (result.link == L"::calculator") {
        stroke_round(x + 8, y + 5, x + 30, y + 33, 2.0f, 1.5f, bright);
        context->DrawLine(D2D1::Point2F(x + 11, y + 13),
                          D2D1::Point2F(x + 27, y + 13), state.render.brush.Get(), 1.4f);
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                context->FillRectangle(D2D1::RectF(x + 11 + column * 6.0f,
                    y + 18 + row * 4.8f, x + 13.5f + column * 6.0f,
                    y + 20.4f + row * 4.8f), state.render.brush.Get());
            }
        }
    } else if (result.link == L"::settings") {
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + 19, y + 19), 10, 10),
                             state.render.brush.Get(), 2.0f);
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + 19, y + 19), 3.2f, 3.2f),
                             state.render.brush.Get(), 2.0f);
        for (int index = 0; index < 8; ++index) {
            const float angle = static_cast<float>(index) * 3.14159265f / 4.0f;
            context->DrawLine(D2D1::Point2F(x + 19 + std::cos(angle) * 11.0f,
                                             y + 19 + std::sin(angle) * 11.0f),
                              D2D1::Point2F(x + 19 + std::cos(angle) * 15.0f,
                                             y + 19 + std::sin(angle) * 15.0f),
                              state.render.brush.Get(), 2.2f);
        }
    } else if (result.link == L"::exit") {
        context->DrawLine(D2D1::Point2F(x + 19, y + 7),
                          D2D1::Point2F(x + 19, y + 20), state.render.brush.Get(), 2.3f);
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + 19, y + 20), 11, 11),
                             state.render.brush.Get(), 2.0f);
        fill_round(x + 14, y + 5, x + 24, y + 14, 1.0f,
                   color(0.0f, 0.13f, 0.072f, 1.0f));
        set_brush(bright);
        context->DrawLine(D2D1::Point2F(x + 19, y + 6),
                          D2D1::Point2F(x + 19, y + 19), state.render.brush.Get(), 2.4f);
    } else if (result.link == L"::google") {
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + 17, y + 17), 8.5f, 8.5f),
                             state.render.brush.Get(), 2.0f);
        context->DrawLine(D2D1::Point2F(x + 23, y + 23),
                          D2D1::Point2F(x + 31, y + 31), state.render.brush.Get(), 2.2f);
    } else {
        stroke_round(x + 6, y + 8, x + 32, y + 30, 1.0f, 1.5f, bright);
        context->DrawLine(D2D1::Point2F(x + 10, y + 14),
                          D2D1::Point2F(x + 15, y + 18), state.render.brush.Get(), 1.7f);
        context->DrawLine(D2D1::Point2F(x + 15, y + 18),
                          D2D1::Point2F(x + 10, y + 22), state.render.brush.Get(), 1.7f);
        context->DrawLine(D2D1::Point2F(x + 18, y + 23),
                          D2D1::Point2F(x + 27, y + 23), state.render.brush.Get(), 1.7f);
    }
}

void layout_inline_input();
HBRUSH inline_input_brush(HDC dc) {
    const auto& theme=kalwer::themes[kalwer::appearance.theme];
    auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
    SetTextColor(dc,rgb(theme.text));SetBkColor(dc,rgb(theme.background));
    static HBRUSH brush=nullptr;static unsigned previous=~0u;
    if(previous!=theme.background){if(brush)DeleteObject(brush);brush=CreateSolidBrush(rgb(theme.background));previous=theme.background;}
    return brush;
}
DWORD search_text_index_at(float logical_x, float logical_y) {
    const std::wstring query = window_text(state.edit);
    if (query.empty()) return 0;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(state.render.write_factory->CreateTextLayout(
            query.c_str(), static_cast<UINT32>(query.size()),
            state.render.input_format.Get(), 548.0f, 31.0f,
            layout.GetAddressOf())) || !layout) return 0;
    BOOL trailing = FALSE;
    BOOL inside = FALSE;
    DWRITE_HIT_TEST_METRICS metrics{};
    layout->HitTestPoint(logical_x - 67.0f, logical_y - 31.0f,
                         &trailing, &inside, &metrics);
    return static_cast<DWORD>(std::min<UINT32>(
        static_cast<UINT32>(query.size()), metrics.textPosition + (trailing ? 1u : 0u)));
}

constexpr D2D1_COLOR_F signal_color(unsigned rgb, float opacity = 1) {
    return color((rgb >> 16) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, opacity);
}

struct SignalPaint {
    RenderDevice& render;
    void operator()(float x, float y, float w, float h, unsigned rgb, float opacity = 1) const {
        render.brush->SetColor(signal_color(rgb, opacity));
        render.d2d_context->FillRectangle(D2D1::RectF(x, y, x + w, y + h), render.brush.Get());
    }
};

// Cut the trailing corner and print the screen in the right gutter.
void press_panel(RenderDevice& render, float x, float y, float w, float h, bool mast) {
    const SignalPaint paint{render};
    const auto edge = mast ? 0x86ee76u : 0x216c41u;
    const float opacity = kalwer::appearance.mode ? kalwer::appearance.opacity / 100.f : 1.f;
    paint(x,y+10,w,h-20,0x092c1a,opacity);
    for(int i=0;i<10;++i) {
        paint(x,y+i,w-10+i,1,0x092c1a,opacity);
        paint(x+10-i,y+h-1-i,w-10+i,1,0x092c1a,opacity);
        paint(x+w-11+i,y+i,2,1,edge);
        paint(x+9-i,y+h-1-i,2,1,edge);
    }
    paint(x,y,w-10,1,edge); paint(x,y,1,h-10,edge);
    paint(x+10,y+h-1,w-10,1,edge); paint(x+w-1,y+10,1,h-10,edge);
    render.brush->SetColor(signal_color(edge));
    const int extent = mast ? 192 : 82;
    for(int i=0;i<extent;i+=4) {
        const float u=x+w-12-i, v=y+(mast?1: h-14);
        render.d2d_context->DrawLine(D2D1::Point2F(u,v), D2D1::Point2F(u-12,v+12),
                                     render.brush.Get(), i<extent/3 ? 2.f : 1.f);
    }
    if (mast) for(int i=0;i<3;i++) {
        const float u=x+10+i*9;
        render.d2d_context->DrawLine(D2D1::Point2F(u,y+43),D2D1::Point2F(u+10,y+21),render.brush.Get(),6.f);
    }
}

void draw_search() {
    auto& render = state.render;
    namespace sg = kalwer::signal_geometry;
    const bool signal = kalwer::appearance.uses_signal_geometry();
    if (kalwer::appearance.windows()) {
        const auto& palette=kalwer::themes[kalwer::windows_theme];
        const SignalPaint paint{render};
        const auto card=palette.background==0xf3f3f3 ? 0xffffffu : 0x303030u;
        render.brush->SetColor(signal_color(card));
        render.d2d_context->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(kSearchX,kSearchY,kSearchX+kSearchWidth,kSearchY+search_height()),8,8),render.brush.Get());
        paint(kSearchX+6,kSearchY+search_height()-2,kSearchWidth-12,2,palette.accent);
        render.brush->SetColor(signal_color(palette.text));
        render.d2d_context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(39,43),8,8),render.brush.Get(),1.7f);
        render.d2d_context->DrawLine(D2D1::Point2F(45,49),D2D1::Point2F(52,56),render.brush.Get(),1.7f);
        draw_text(L"Kalwer",render.tiny_format.Get(),67,17,260,30,color(.46f,.67f,.52f));
    } else if (kalwer::appearance.press()) {
        press_panel(render,kSearchX,kSearchY,kSearchWidth,search_height(),true);
        draw_text(L"KALWER",render.tiny_format.Get(),67,17,260,30,color(.30f,.68f,.47f));
    } else if (signal) {
        const SignalPaint paint{render};
        sg::search(paint, kSearchX, kSearchY, kSearchWidth, search_height(), .98f);
        const float cx = kSearchX + sg::search_icon_width / 2;
        const float cy = kSearchY + sg::search_icon_height / 2;
        paint(cx - 16, cy - .5f, 7, 1, sg::rule);
        paint(cx - .5f, cy - 16, 1, 7, sg::rule);
        paint(cx - .5f, cy + 9, 1, 7, sg::rule);
        render.brush->SetColor(signal_color(sg::red));
        render.d2d_context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9, 9),
                                        render.brush.Get(), 1.5f);
        paint(cx + 8, cy - 2.5f, 3, 5, sg::coal);
        paint(cx + 9, cy - .5f, 7, 1, sg::red);
        paint(cx - 2, cy - 2, 4, 4, sg::cream);
        draw_text(L"KALWER", render.tiny_format.Get(), 74, 16, 133, 28,
                  signal_color(sg::ink));
    } else {
        const float right = kSearchX + kSearchWidth;
        fill_round(kSearchX, kSearchY, right, kSearchY + search_height(),
                   12.0f, color(0.0f, 0.075f, 0.043f, 0.975f));
        stroke_round(kSearchX, kSearchY, right, kSearchY + search_height(),
                     12.0f, 2.0f, color(0.31f, 0.68f, 0.47f, 0.86f));
        set_brush(color(0.46f, 0.82f, 0.57f, 0.96f));
        render.d2d_context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(40, 44), 9, 9),
                                        render.brush.Get(), 2.0f);
        render.d2d_context->DrawLine(D2D1::Point2F(46.5f, 50.5f),
                                     D2D1::Point2F(53.5f, 57.5f), render.brush.Get(), 2.0f);
        draw_text(L"KALWER", render.tiny_format.Get(), 67, 17, 260, 30, color(0.30f, 0.68f, 0.47f));
    }
    const wchar_t* help = L"> PTY   < JOBS   ? GOOGLE   ↑↓ SCROLL   ↵ GO";
    draw_text(help, render.tiny_format.Get(), 350.0f,
              58+input_extra_height, 625, 72+input_extra_height,
              signal ? color(.85f, .70f, .72f) : color(.46f, .67f, .52f));

    const std::wstring query = window_text(state.edit);
    if(input_extra_height>0)return; // Native multiline edit owns text, selection and IME.
    const std::wstring display = query.empty() ? (kalwer::appearance.windows() ? L"Search apps and commands" : L"SEARCH THE VAULT") : query;
    const D2D1_COLOR_F input_color = signal
        ? signal_color(query.empty() ? sg::muted : sg::paper)
        : query.empty() ? color(.46f, .67f, .52f) : color(.81f, .89f, .82f);
    ComPtr<IDWriteTextLayout> layout;
    render.write_factory->CreateTextLayout(display.c_str(), static_cast<UINT32>(display.size()),
                                            render.input_format.Get(), 548.0f, 31.0f,
                                            layout.GetAddressOf());
    if (!layout) return;
    constexpr float text_x = 67.0f;
    constexpr float text_y = 31.0f;
    if (!query.empty()) {
        DWORD start = 0, end = 0;
        SendMessageW(state.edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                     reinterpret_cast<LPARAM>(&end));
        if (end > start) {
            UINT32 count = 0;
            layout->HitTestTextRange(start, end - start, text_x, text_y, nullptr, 0, &count);
            std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
            if (count) {
                layout->HitTestTextRange(start, end - start, text_x, text_y,
                                         metrics.data(), count, &count);
                if (signal) render.brush->SetColor(signal_color(sg::red_fill));
                else set_brush(color(0.16f, 0.48f, 0.29f, 0.92f));
                for (const auto& metric : metrics) {
                    render.d2d_context->FillRectangle(
                        D2D1::RectF(metric.left, metric.top, metric.left + metric.width,
                                    metric.top + metric.height), render.brush.Get());
                }
            }
        }
    }
    DWORD ghost_start = 0, ghost_end = 0;
    SendMessageW(state.edit, EM_GETSEL, reinterpret_cast<WPARAM>(&ghost_start), reinterpret_cast<LPARAM>(&ghost_end));
    const auto suggestion = suggested_completion();
    if (!query.empty() && ghost_start == query.size() && ghost_end == ghost_start && suggestion.size() > query.size()) {
        DWRITE_TEXT_METRICS metrics{}; layout->GetMetrics(&metrics);
        draw_text(suggestion.substr(query.size()), render.input_format.Get(), text_x + metrics.widthIncludingTrailingWhitespace,
                  text_y, 615, 62, color(0.40f, 0.46f, 0.43f));
    }
    if (signal) render.brush->SetColor(input_color);
    else set_brush(input_color);
    render.d2d_context->DrawTextLayout(D2D1::Point2F(text_x + (signal && query.empty() ? 3.f : 0.f), text_y),
                                        layout.Get(), render.brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    if (signal ? (GetFocus() == state.edit && ghost_start == ghost_end) : !query.empty()) {
        DWORD caret = 0;
        SendMessageW(state.edit, EM_GETSEL, reinterpret_cast<WPARAM>(&caret), 0);
        float caret_x = 0.0f, caret_y = 0.0f;
        DWRITE_HIT_TEST_METRICS metrics{};
        if (FAILED(layout->HitTestTextPosition(caret, FALSE, &caret_x, &caret_y, &metrics))) return;
        float top = text_y + caret_y;
        float bottom = top + metrics.height;
        if (signal) {
            DWRITE_LINE_METRICS line{};
            UINT32 count = 0;
            if (SUCCEEDED(layout->GetLineMetrics(&line, 1, &count)) && count == 1) {
                bottom = text_y + line.baseline;
                top = bottom - render.input_format->GetFontSize() * .72f;
            }
            render.brush->SetColor(signal_color(sg::cream));
        } else {
            set_brush(color(0.62f, 0.91f, 0.70f, 0.92f));
        }
        render.d2d_context->FillRectangle(
            D2D1::RectF(text_x + caret_x, top, text_x + caret_x + 1.8f, bottom),
            render.brush.Get());
    }
}

float result_slide() {
    float t=std::clamp(std::chrono::duration<float>(std::chrono::steady_clock::now()-state.results_arrived).count()/.16f,0.f,1.f);
    return 8.f*(1.f-t)*(1.f-t)*(1.f-t);
}

void draw_results() {
    auto& render = state.render;
    const bool signal = kalwer::appearance.uses_signal_geometry();
    fill_round(kSearchX, results_y() - 6, kSearchX + kSearchWidth,
               kLogicalHeight - 4.0f, (signal || kalwer::appearance.press()) ? 0.f : 12.f, color(0.0f, 0.075f, 0.043f, 0.88f));
    const int first_drawn = std::max(0, static_cast<int>(std::floor(state.scroll_visual)));
    const int visible_end = std::min(static_cast<int>(state.results.size()),
                                     static_cast<int>(std::ceil(state.scroll_visual)) +
                                         kVisibleResults + 1);
    render.d2d_context->PushAxisAlignedClip(
        D2D1::RectF(kSearchX, results_y() - 2.0f, kSearchX + kSearchWidth,
                    kLogicalHeight - 4.0f), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (int index = first_drawn; index < visible_end; ++index) {
        const AppEntry& result = state.results[static_cast<size_t>(index)];
        const float display_row = static_cast<float>(index) - state.scroll_visual;
        const float y = results_y() + display_row * kRowPitch + result_slide();
        if (kalwer::appearance.windows()) {
            fill_round(kResultX,y,kResultX+kResultWidth,y+kRowHeight,6.f,color(.07f,.15f,.10f,1.f));
        } else if (kalwer::appearance.press()) {
            press_panel(render,kResultX,y,kResultWidth,kRowHeight,false);
        } else if (signal) {
            kalwer::signal_geometry::row(SignalPaint{render}, kResultX, y, kResultWidth, kRowHeight);
        } else {
            fill_round(kResultX, y, kResultX + kResultWidth, y + kRowHeight, 11.0f,
                       color(0.07f, 0.15f, 0.10f, 0.63f));
            if (index + 1 < visible_end) {
                fill_round(kResultX + 61, y + kRowHeight + 3, kResultX + kResultWidth - 14,
                           y + kRowHeight + 4, .5f, color(0.39f, 0.64f, 0.46f, .15f));
            }
        }

        if (!result.link.native().starts_with(L"::")) {
            if (ComPtr<ID2D1Bitmap1> icon = icon_for(result)) {
                const auto size = icon->GetPixelSize();
                const float scale = 34.f / std::max(size.width, size.height);
                const float half_width = size.width * scale / 2.f;
                const float half_height = size.height * scale / 2.f;
                render.d2d_context->DrawBitmap(icon.Get(),
                    D2D1::RectF(kResultX + 31 - half_width, y + 29 - half_height,
                                kResultX + 31 + half_width, y + 29 + half_height),
                    1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            } else {
                const auto tint = color(.44f, .69f, .52f, .34f);
                stroke_round(kResultX + 21, y + 20, kResultX + 41, y + 38, 4.f, 1.f, tint);
                fill_round(kResultX + 24, y + 24, kResultX + 38, y + 25, .5f, tint);
            }
        } else {
            draw_special_icon(result, kResultX + 12, y + 10);
        }
        draw_text(result.title, signal ? render.signal_heading.Get() : render.title_format.Get(),
                  kResultX + 62, y + 9,
                  kResultX + 530, y + 31, color(0.81f, 0.89f, 0.82f));
        draw_text(result.subtitle, render.subtitle_format.Get(), kResultX + 62, y + 32,
                  kResultX + 530, y + 52, signal ? color(.85f, .70f, .72f) : color(.46f, .67f, .52f));
        if (result.pinned) {
            draw_text(L"★", render.subtitle_format.Get(), kResultX + 548, y + 20,
                      kResultX + 567, y + 40, color(0.62f, 0.91f, 0.70f));
        }
    }
    render.d2d_context->PopAxisAlignedClip();
    if (state.results.empty()) {
        draw_text(window_text(state.edit).substr(0, 1) == L":" ? file_status : L"NO RESULTS", render.title_format.Get(), 42, results_y() + 16,
                  400, results_y() + 44, color(0.30f, 0.68f, 0.47f));
    } else if (state.results.size() > kSelectableResults) {
        const float track_y = results_y() + 5.0f;
        const float track_height = kVisibleResults * kRowPitch - 14.0f;
        const float fraction = static_cast<float>(kSelectableResults) / state.results.size();
        const float thumb_height = std::max(26.0f, track_height * fraction);
        const int maximum_offset = static_cast<int>(state.results.size()) - kSelectableResults;
        const float thumb_y = track_y + (track_height - thumb_height) *
            (maximum_offset > 0 ? state.scroll_visual / maximum_offset : 0.0f);
        fill_round(kSearchX + kSearchWidth - 7, track_y,
                   kSearchX + kSearchWidth - 4.5f, track_y + track_height, 1.25f,
                   color(0.30f, 0.68f, 0.47f, 0.18f));
        fill_round(kSearchX + kSearchWidth - 7, thumb_y,
                   kSearchX + kSearchWidth - 4.5f, thumb_y + thumb_height, 1.25f,
                   color(0.46f, 0.82f, 0.57f, 0.80f));
    }
}

std::wstring popup_output_text() {
    std::string output;
    if (state.popup_document) {
        std::vector<std::wstring> rows;
        std::wistringstream stream(wide(state.popup_document->body));
        std::wstring line;
        while (std::getline(stream, line)) {
            while (line.size() > 58) {
                size_t split = line.rfind(L' ', 58);
                if (split == std::wstring::npos || split == 0) split = 58;
                if (split && line[split - 1] >= 0xd800 && line[split - 1] <= 0xdbff) --split;
                rows.push_back(line.substr(0, split));
                line.erase(0, split);
                if (!line.empty() && line.front() == L' ') line.erase(0, 1);
            }
            rows.push_back(line);
        }
        state.popup_document_scroll = std::min(state.popup_document_scroll, rows.empty() ? size_t(0) : rows.size() - 1);
        std::wstring visible;
        for (size_t i = state.popup_document_scroll; i < std::min(rows.size(), state.popup_document_scroll + 22); ++i) {
            if (!visible.empty()) visible += L'\n';
            visible += rows[i];
        }
        return visible;
    }
    if (state.popup_job) {
        std::scoped_lock lock(state.popup_job->output_mutex);
        output = state.popup_job->output;
    }
    std::vector<std::string> lines;
    std::istringstream stream(output);
    std::string line;
    while (std::getline(stream, line)) lines.push_back(std::move(line));
    constexpr size_t maximum_lines = 22;
    const size_t first = lines.size() > maximum_lines ? lines.size() - maximum_lines : 0;
    std::string visible;
    for (size_t index = first; index < std::min(lines.size(), first + maximum_lines); ++index) {
        if (index != first) visible.push_back('\n');
        visible += lines[index];
    }
    return wide(visible);
}

UINT32 popup_text_index_at(float logical_x, float logical_y) {
    if (!state.popup_open) return 0;
    const std::wstring output = popup_output_text();
    if (output.empty()) return 0;
    constexpr float panel_left = kLogicalWidth + 28.0f;
    constexpr float panel_right = kExpandedLogicalWidth - 10.0f;
    constexpr float text_top = 94.0f;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(state.render.write_factory->CreateTextLayout(
            output.c_str(), static_cast<UINT32>(output.size()),
            state.render.terminal_format.Get(), panel_right - panel_left - 24.0f,
            366.0f, layout.GetAddressOf())) || !layout) return 0;
    BOOL trailing = FALSE;
    BOOL inside = FALSE;
    DWRITE_HIT_TEST_METRICS metrics{};
    layout->HitTestPoint(logical_x - panel_left - 12.0f, logical_y - text_top,
                         &trailing, &inside, &metrics);
    return std::min<UINT32>(static_cast<UINT32>(output.size()),
                            metrics.textPosition + (trailing ? 1u : 0u));
}

void copy_popup_selection() {
    if (!state.popup_open) return;
    const std::wstring output = popup_output_text();
    const UINT32 first = std::min(state.popup_selection_anchor,
                                  state.popup_selection_end);
    const UINT32 last = std::min<UINT32>(
        static_cast<UINT32>(output.size()),
        std::max(state.popup_selection_anchor, state.popup_selection_end));
    if (last > first) copy_text_to_clipboard(output.substr(first, last - first));
}

PopupButton popup_button_at(float x, float y) {
    constexpr float panel_right = kExpandedLogicalWidth - 10.0f;
    constexpr float top = 50.0f;
    if (y < top || y > top + 25.0f) return PopupButton::none;
    if (!state.popup_game && !state.popup_fred && x >= panel_right - 142 && x <= panel_right - 92) return PopupButton::copy;
    if (elevated_command.empty() && state.popup_job && x >= panel_right - 86 && x <= panel_right - 49) return PopupButton::background;
    if (x >= panel_right - 43 && x <= panel_right - 10) return PopupButton::close;
    return PopupButton::none;
}

void draw_popup_button(const wchar_t* label, PopupButton button,
                       float left, float right, float top) {
    const bool hovered = state.popup_hover == button;
    const bool pressed = state.popup_pressed == button;
    const float inset = pressed ? 1.0f : 0.0f;
    left += inset;
    right -= inset;
    top += inset;
    if (kalwer::appearance.uses_signal_geometry()) {
        namespace sg = kalwer::signal_geometry;
        const SignalPaint paint{state.render};
        const bool active = hovered || pressed;
        paint(left, top, right - left, 25.f - inset, active ? 0x3a1c23 : sg::coal);
        paint(left, top + 24.f - inset, right - left, 1, active ? sg::red : sg::rule);
        paint(right - 9, top, 9, 1, active ? sg::cream : sg::red);
        draw_text(label, state.render.tiny_format.Get(), left + 7, top + 6,
                  right - 3, top + 22, signal_color(sg::cream));
        return;
    }
    fill_round(left, top, right, top + 25.0f - inset, 3.0f,
               pressed ? color(0.12f, 0.42f, 0.245f, 0.99f)
                       : hovered ? color(0.055f, 0.28f, 0.15f, 0.99f)
                                 : color(0.0f, 0.18f, 0.094f, 0.98f));
    stroke_round(left, top, right, top + 25.0f, 3.0f, 1.0f,
                 hovered || pressed ? color(0.62f, 0.91f, 0.70f, 1.0f)
                                    : color(0.46f, 0.82f, 0.57f, 0.92f));
    draw_text(label, state.render.tiny_format.Get(), left + 7.0f, top + 6.0f,
              right - 3.0f, top + 22.0f,
              pressed ? color(0.91f, 1.0f, 0.93f) : color(0.62f, 0.91f, 0.70f));
}

float popup_animation_progress() {
    if (!state.popup_open) return 0.0f;
    const float elapsed = popup_elapsed_ms();
    const float unfold_start = state.popup_line_ms + 170.0f;
    const float value = (elapsed - unfold_start) / std::max(1.0f,
        static_cast<float>(state.popup_expand_ms));
    const float clamped = std::clamp(value, 0.0f, 1.0f);
    const float inverse = 1.0f - clamped;
    return 1.0f - inverse * inverse * inverse;
}

struct GamePainter {
    void image(double x,double y,double w,double h,const uint32_t* pixels,int width,int height) {
        static ComPtr<ID2D1Bitmap1> bitmap;static ID2D1DeviceContext* owner=nullptr;
        if(owner!=state.render.d2d_context.Get()){bitmap.Reset();owner=state.render.d2d_context.Get();}
        const auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
        if(bitmap && (bitmap->GetPixelSize().width!=UINT32(width) || bitmap->GetPixelSize().height!=UINT32(height)))bitmap.Reset();
        if(!bitmap)state.render.d2d_context->CreateBitmap(D2D1::SizeU(width,height),pixels,width*4,&properties,bitmap.GetAddressOf());
        else bitmap->CopyFromMemory(nullptr,pixels,width*4);
        if(bitmap)state.render.d2d_context->DrawBitmap(bitmap.Get(),D2D1::RectF(x,y,x+w,y+h),1,D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }

    void tint(unsigned c) { set_brush(color(((c>>16)&255)/255.f,((c>>8)&255)/255.f,(c&255)/255.f)); }
    void rect(double x,double y,double w,double h,unsigned c) {
        if(c==0x081a18)return;
        tint(c);auto& render=state.render;
        bool surface=c==0x112e29 || c==0x2b5145 || c==0x183b32;
        float alpha=surface?kalwer::appearance.opacity/100.f*(c==0x112e29?.9f:1.f):1.f;
        if(surface && (!kalwer::appearance.popup_mode || kalwer::appearance.popup_keep_halftone)){
            static ID2D1DeviceContext* owner=nullptr;static std::map<unsigned,ComPtr<ID2D1BitmapBrush>> patterns;
            unsigned tint=kalwer::appearance.tint(c),key=tint|(unsigned(alpha*255)<<24);
            if(owner!=render.d2d_context.Get() || patterns.size()>32){patterns.clear();owner=render.d2d_context.Get();}
            auto& brush=patterns[key];
            if(!brush){
                unsigned pixels[49];for(int y=0;y<7;y++)for(int x=0;x<7;x++){
                    float distance=std::hypot(x-3.f,y-3.f),coverage=std::clamp((3.f-distance)/.7f,0.f,1.f);unsigned a=unsigned(alpha*(.75f+.25f*coverage)*255);
                    pixels[y*7+x]=(a<<24)|((((tint>>16)&255)*a/255)<<16)|((((tint>>8)&255)*a/255)<<8)|((tint&255)*a/255);
                }
                ComPtr<ID2D1Bitmap> bitmap;auto properties=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
                if(SUCCEEDED(render.d2d_context->CreateBitmap(D2D1::SizeU(7,7),pixels,28,properties,&bitmap)))render.d2d_context->CreateBitmapBrush(bitmap.Get(),D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP,D2D1_EXTEND_MODE_WRAP,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR),D2D1::BrushProperties(),&brush);
            }
            if(brush){render.d2d_context->FillRectangle(D2D1::RectF(float(x),float(y),float(x+w),float(y+h)),brush.Get());return;}
        }
        render.brush->SetOpacity(alpha);render.d2d_context->FillRectangle(D2D1::RectF(float(x),float(y),float(x+w),float(y+h)),render.brush.Get());render.brush->SetOpacity(1);
    }
    void circle(double x,double y,double r,unsigned c) { tint(c); state.render.d2d_context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(float(x),float(y)),float(r),float(r)),state.render.brush.Get()); }
    void line(double x,double y,double a,double b,unsigned c,double width) { tint(c); state.render.d2d_context->DrawLine(D2D1::Point2F(float(x),float(y)),D2D1::Point2F(float(a),float(b)),state.render.brush.Get(),float(width)); }
    void text(double x,double y,double size,const std::string& text,unsigned c) {
        static std::map<int,ComPtr<IDWriteTextFormat>> formats;
        auto& format=formats[int(size*10)];
        if(!format)state.render.write_factory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"",format.GetAddressOf());
        if(format) draw_text(wide(text),format.Get(),float(x),float(y-size),420,float(y+5),color(((c>>16)&255)/255.f,((c>>8)&255)/255.f,(c&255)/255.f));
    }
};

void draw_file_panel(float left, float top) {
  auto p = state.popup_browser.get();
  if (!p)
    return;
  auto &r = state.render;
  if (p->meme && !p->choosing) {
    using namespace kalwer::dither_press;
    if (!r.meme_background) {
      auto properties = D2D1::BitmapProperties(
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
      r.d2d_context->CreateBitmap(D2D1::SizeU(width, height), background.data(),
                                 width * sizeof(background[0]), properties,
                                 r.meme_background.GetAddressOf());
    }
    if (r.meme_background)
      r.d2d_context->DrawBitmap(r.meme_background.Get(),
          D2D1::RectF(left - 8, top - 4, left + 454, top + 502),
          1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
  }
  p->hits.clear();
  p->animating = false;
  auto text = [&](const std::wstring &s, float x, float y,
                  float width = 440.f) {
    draw_text(s, r.tiny_format.Get(), left + x, top + y, left + x + width,
              top + y + 36, color(.72f, .94f, .79f));
  };
  auto button = [&](const wchar_t *label, float x, float y, float width,
                    std::function<void()> action) {
    int index = int(p->hits.size());
    float target = p->hovered == index ? 1.f : 0.f;
    auto &amount = p->hover_amount[index];
    amount += (target - amount) * .25f;
    if (std::abs(target - amount) > .01f)
      p->animating = true;
    fill_round(left + x, top + y, left + x + width, top + y + 30, 5,
               color(.03f + amount * .045f, .16f + amount * .10f,
                     .10f + amount * .05f, .92f));
    text(label, x + 6, y + 5, width - 8);
    p->hits.push_back({x, y, width, 30, std::move(action)});
  };
  if (p->service == "video-download") {
    button(L"Close", 0, 0, 70, [p] { p->close(); });
    if (!p->busy) {
      button(L"Set link…", 82, 0, 106, [p] { p->edit_video(); });
      if (!p->video_link.empty())
        button(L"Check again", 200, 0, 114, [p] { p->check_video(); });
    }
    text(p->video_link.empty() ? L"Paste a video link to get started." : wide(p->video_link),
         0, 44);
    text(wide(p->message), 0, 83);
    text(wide(p->video_options.title), 0, 127);
    if (p->busy) return;
    if (p->video_options.audio)
      button(L"Save MP3…", 0, 171, 130, [p] { p->save_video(0); });
    int row = 0;
    for (const int height : p->video_options.heights) {
      const auto label = L"Save MP4 · " + std::to_wstring(height) + L"p";
      button(label.c_str(), float(row % 2)*212, 215.f+float(row/2)*38, 200,
             [p,height] { p->save_video(height); });
      if (++row == 12) break;
    }
    return;
  }
  auto image = [&](const std::shared_ptr<kalwer::winfiles::Bitmap> &bitmap,
                   float x, float y, float w, float h) {
    if (!bitmap || !bitmap->handle)
      return;
    using Cached =
        std::pair<std::weak_ptr<kalwer::winfiles::Bitmap>, ComPtr<ID2D1Bitmap>>;
    static std::map<const kalwer::winfiles::Bitmap *, Cached> cache;
    static ID2D1DeviceContext *previous = nullptr;
    if (previous != r.d2d_context.Get()) {
      cache.clear();
      previous = r.d2d_context.Get();
    }
    for (auto it = cache.begin(); it != cache.end();)
      if (it->second.first.expired())
        it = cache.erase(it);
      else
        ++it;
    auto &cached = cache[bitmap.get()];
    if (!cached.second) {
      BITMAP info{};
      if (!GetObjectW(bitmap->handle, sizeof(info), &info) ||
          info.bmWidth <= 0 || info.bmHeight <= 0 ||
          std::uint64_t(info.bmWidth) * info.bmHeight > 16000000)
        return;
      BITMAPINFO format{};
      format.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      format.bmiHeader.biWidth = info.bmWidth;
      format.bmiHeader.biHeight = -info.bmHeight;
      format.bmiHeader.biPlanes = 1;
      format.bmiHeader.biBitCount = 32;
      format.bmiHeader.biCompression = BI_RGB;
      std::vector<unsigned char> bytes(size_t(info.bmWidth) * info.bmHeight *
                                       4);
      auto dc = CreateCompatibleDC(nullptr);
      auto copied = GetDIBits(dc, bitmap->handle, 0, info.bmHeight,
                              bytes.data(), &format, DIB_RGB_COLORS);
      DeleteDC(dc);
      if (copied != UINT(info.bmHeight))
        return;
      bool alpha = false;
      for (size_t i = 3; i < bytes.size(); i += 4)
        if (bytes[i]) {
          alpha = true;
          break;
        }
      auto properties = D2D1::BitmapProperties(D2D1::PixelFormat(
          DXGI_FORMAT_B8G8R8A8_UNORM,
          alpha ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE));
      if (FAILED(r.d2d_context->CreateBitmap(
              D2D1::SizeU(info.bmWidth, info.bmHeight), bytes.data(),
              info.bmWidth * 4, &properties, cached.second.GetAddressOf())))
        return;
      cached.first = bitmap;
    }
    auto pixels = cached.second;
    auto size = pixels->GetSize();
    float scale = std::min(w / size.width, h / size.height);
    r.d2d_context->DrawBitmap(
        pixels.Get(), D2D1::RectF(left + x + (w - size.width * scale) / 2,
                                  top + y + (h - size.height * scale) / 2,
                                  left + x + (w + size.width * scale) / 2,
                                  top + y + (h + size.height * scale) / 2));
  };
  if (p->clipboard) {
    const auto &clip = *p->clipboard;
    for (size_t i = 0; i < clip.files.size(); ++i) {
      auto y = top + 4.f + 24.f * float(i);
      draw_text(clip.files[i].filename().wstring(), r.terminal_format.Get(),
                left, y, left + 440, y + 22, color(.72f, .94f, .79f));
    }
    if (!clip.excerpt.empty())
      draw_text(clip.excerpt, r.subtitle_format.Get(), left, top + 44, left + 440,
                top + 404, color(.72f, .94f, .79f));
    image(clip.preview, 0, 44, 440, 360);
    if (!p->busy)
      button(L"Upload", 0, 424, 120, [p] { p->upload(); });
    button(L"Cancel", 130, 424, 120, [p] { p->back(); });
    text(wide(p->message), 0, 478);
    return;
  }
  button(L"Back", 0, 0, 58, [p] { p->back(); });
  button(L"Find", 64, 0, 58, [p] { p->change_query(); });
  if (p->incoming) {
    button(L"Binup", 128, 0, 100, [p] {
      if (p->busy)
        return;
      p->incoming = false;
      p->service = "binup";
      p->meme = false;
      p->review = true;
    });
    button(L"Memes", 234, 0, 100, [p] {
      if (p->busy)
        return;
      p->incoming = false;
      p->service = "memes";
      p->meme = true;
      p->review = true;
      p->run(
          [](kalwer::winservices::Http &h) {
            return kalwer::winservices::memes(h, "", "all", 0)
                .at("categories")
                .get<std::vector<std::string>>();
          },
          [](kalwer::winfiles::Panel &panel,
             std::vector<std::string> categories) {
            panel.categories = std::move(categories);
          });
    });
  } else if (p->service.empty() || p->choosing) {
    button(L"Path", 128, 0, 58, [p] {
      auto value =
          kalwer::winfiles::prompt(p->owner, L"Folder", p->directory.wstring());
      if (value)
        p->browse(*value);
    });
    button(L"Bookmark", 192, 0, 90, [p] {
      auto it =
          std::find(p->bookmarks.begin(), p->bookmarks.end(), p->directory);
      if (it == p->bookmarks.end())
        p->bookmarks.push_back(p->directory);
      else
        p->bookmarks.erase(it);
      p->save_places();
    });
    button(L"Refresh", 288, 0, 76, [p] { p->browse(p->directory); });
  } else if (p->service == "notes") {
    button(L"Login", 128, 0, 65, [p] { p->notes_login(); });
    button(L"New", 199, 0, 55, [p] {
      auto value =
          kalwer::winfiles::prompt(p->owner, L"New note", {}, false, true);
      if (value && !value->empty()) {
        SetWindowTextW(state.edit, (L"*note " + *value).c_str());
        p->notes_fetch(
            {"note", kalwer::winservices::utf8(*value), false, true});
      }
    });
    button(L"Logout", 260, 0, 75, [p] { p->notes_fetch({"logout", ""}); });
    button(L"Refresh", 341, 0, 85, [p] { p->notes_fetch(); });
  } else {
    button(L"Upload", 128, 0, 70, [p] {
      if (!p->busy) {
        p->shared_paths.clear();
        p->service_query = p->query;
        p->choosing = true;
        p->browse({});
      }
    });
    button(L"Text", 204, 0, 54, [p] {
      if (p->busy)
        return;
      auto value = kalwer::winfiles::prompt(p->owner, L"Text", {}, false, true);
      if (!value || value->empty())
        return;
      p->shared_paths.clear();
      auto path = kalwer::winservices::data() / L"service-media" / L"text.txt";
      kalwer::winservices::atomic_save(path, kalwer::winservices::utf8(*value));
      p->selected = path;
      p->choosing = p->review = true;
    });
    if (p->meme)
      button(L"Key", 264, 0, 48, [p] { p->key(); });
    else if (!p->preview && !p->review)
      button(L"Clipboard", 264, 0, 88, [p] { p->paste_bin(); });
    button(L"Refresh", p->meme ? 318 : 358, 0, 76, [p] { p->fetch(); });
  }
  if (!p->service.empty() && !p->choosing && p->meme) {
    button(wide(p->cat == "all" ? "All categories" : p->cat).c_str(), 0, 36,
           230, [p] { p->category_menu(); });
  } else if ((p->service.empty() || p->choosing) && !p->incoming) {
    button(L"Bookmarks", 0, 36, 130, [p] { p->places_menu(); });
    button(L"Home", 136, 36, 75,
           [p] { p->browse(kalwer::winfiles::known(FOLDERID_Profile)); });
    button(L"Downloads", 217, 36, 100,
           [p] { p->browse(kalwer::winfiles::known(FOLDERID_Downloads)); });
    if (p->service == "binup" && !p->review && !p->preview)
      button(L"Clipboard", 323, 36, 88, [p] { p->paste_bin(); });
  }
  text(p->service.empty() || p->choosing ? p->directory.wstring()
                                         : wide(p->query),
       0, 74);
  if (p->review) {
    text(p->selected.filename().wstring(), 0, 120);
    if (p->meme) {
      button(L"Key", 220, 160, 75, [p] { p->key(); });
      button(
          wide(p->cat == "all"
                   ? (p->categories.empty() ? "image" : p->categories.front())
                   : p->cat)
              .c_str(),
          0, 160, 200, [p] { p->category_menu(); });
    }
    button(L"Upload", 0, 210, 120, [p] { p->upload(); });
    button(L"Cancel", 130, 210, 120, [p] { p->back(); });
  } else if (p->preview) {
    if (p->preview_text.empty())
      image(p->bitmaps[p->selected], 0, 110, 440, 280);
    else {
      ComPtr<IDWriteTextLayout> layout;
      if (SUCCEEDED(r.write_factory->CreateTextLayout(
              p->preview_text.c_str(), UINT32(p->preview_text.size()),
              r.terminal_format.Get(), 440, 1000000, layout.GetAddressOf()))) {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        p->text_lines = int(metrics.height / 16) + 1;
        r.d2d_context->PushAxisAlignedClip(
            D2D1::RectF(left, top + 110, left + 440, top + 390),
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        set_brush(color(.72f, .94f, .79f));
        r.d2d_context->DrawTextLayout(
            D2D1::Point2F(left, top + 110 - p->text_scroll * 16), layout.Get(),
            r.brush.Get());
        r.d2d_context->PopAxisAlignedClip();
      }
    }
    button(L"Copy", 0, 436, 90, [p] { p->copy_selected(); });
    auto meme = p->selected_meme();
    if (meme) {
      button(L"Share", 190, 436, 65, [p] { p->share_meme_link(); });
      if (meme->kind == "image")
        button(L"Copy image", 260, 436, 110, [p] { p->copy_meme_image(); });
    }
    float playback_x = meme ? 375 : 200;
    float playback_width = meme ? 65 : 90;
    if (p->animation && !p->animation->data->limited)
      button(p->animation->data->paused ? L"Play" : L"Pause", playback_x, 436, playback_width,
             [p] { p->animation->data->paused = !p->animation->data->paused; });
    if (p->video) {
      auto scale = state.render.scale;
      p->video->place(int((left - kLogicalWidth) * scale),
                      int((top + 110) * scale), int(440 * scale),
                      int(280 * scale));
      button(p->video->state->wanted ? L"Pause" : L"Play", playback_x, 436, playback_width,
             [p] { p->video->toggle(); });
      if (p->video->state->failed)
        p->message = "Preview unavailable. Use Open.";
    }
    button(L"Open", 100, 436, 90, [p] {
      ShellExecuteW(p->owner, L"open",
                    p->service == "notes" ? L"https://notes.aridlin.pl"
                                          : p->selected.c_str(),
                    nullptr, nullptr, SW_SHOWNORMAL);
    });
    text(p->selected.filename().wstring(), 0, 400);
  } else
    for (int index = p->scroll;
         index < std::min<int>(p->scroll + 12, p->visible.size()); index++) {
      auto &e = p->entries[p->visible[index]];
      float x = float((index - p->scroll) % 4) * 110,
            y = 112 + float((index - p->scroll) / 4) * 108;
      if (index == p->selection)
        fill_round(left + x, top + y, left + x + 106, top + y + 104, 4,
                   color(.07f, .31f, .18f, .9f));
      p->get_image(e);
      if (p->bitmaps.contains(e.path) && p->bitmaps[e.path])
        image(p->bitmaps[e.path], x + 4, y + 3, 98, 70);
      else {
        if (e.folder) {
          fill_round(left + x + 28, top + y + 22, left + x + 58, top + y + 32,
                     2, color(.2f, .6f, .37f));
          fill_round(left + x + 28, top + y + 28, left + x + 78, top + y + 60,
                     3, color(.2f, .6f, .37f));
        } else {
          fill_round(left + x + 36, top + y + 17, left + x + 70, top + y + 62,
                     2, color(.16f, .34f, .24f));
          for (int line = 0; line < 3; line++)
            fill_round(left + x + 42, top + y + 28 + line * 8, left + x + 64,
                       top + y + 30 + line * 8, 1, color(.48f, .79f, .6f));
        }
      }
      text(e.name, x + 4, y + 74, 100);
    }
  text(wide(p->message), 0, 478);
}

void draw_command_popup() {
    if (!state.popup_open) return;
    auto& render = state.render;
    constexpr float line_origin = kSearchX + kSearchWidth;
    constexpr float panel_left = kLogicalWidth + 28.0f;
    constexpr float panel_right = kExpandedLogicalWidth - 10.0f;
    constexpr float panel_top = 44.0f;
    const float panel_bottom = detached_popup() ? 612.0f : 472.0f;
    const float elapsed = popup_elapsed_ms();
    auto eased = [](float value) {
        value = std::clamp(value, 0.0f, 1.0f);
        const float inverse = 1.0f - value;
        return 1.0f - inverse * inverse * inverse;
    };
    const float line = eased(elapsed / std::max(1.0f,
        static_cast<float>(state.popup_line_ms)));
    const float detach = eased((elapsed - state.popup_line_ms - 25.0f) / 120.0f);
    const float unfold = popup_animation_progress();
    const float line_start = line_origin + (panel_left - line_origin) * detach;
    const float line_end = line_origin + (panel_right - line_origin) * line;

    set_brush(color(0.46f, 0.82f, 0.57f, 0.98f));
    render.d2d_context->DrawLine(D2D1::Point2F(line_start, panel_top),
                                  D2D1::Point2F(std::max(line_start, line_end), panel_top),
                                  render.brush.Get(), 2.0f);
    if (unfold <= 0.0f) return;

    const float current_bottom = panel_top + (panel_bottom - panel_top) * unfold;
    set_brush(color(0.0f, 0.075f, 0.043f, detached_popup()?.08f:.985f));
    render.d2d_context->FillRectangle(
        D2D1::RectF(panel_left, panel_top, panel_right, current_bottom), render.brush.Get());
    if(state.popup_game){
        set_brush(color(0.0f,0.075f,0.043f,.88f));
        render.d2d_context->FillRectangle(D2D1::RectF(panel_left,panel_top,panel_right,std::min(current_bottom,panel_top+50)),render.brush.Get());
    }
    const bool signal = kalwer::appearance.uses_signal_geometry();
    if (kalwer::appearance.press()) {
        const SignalPaint paint{render};
        paint(panel_left,panel_top,panel_right-panel_left,2,0x86ee76);
        paint(panel_left,panel_top,2,current_bottom-panel_top,0x86ee76);
        paint(panel_right-1,panel_top,1,current_bottom-panel_top,0x216c41);
        paint(panel_left,current_bottom-1,panel_right-panel_left,1,0x216c41);
    } else if (signal) {
        kalwer::signal_geometry::popup(SignalPaint{render}, panel_left, panel_top,
                                       panel_right - panel_left, current_bottom - panel_top);
    } else {
        set_brush(color(0.46f, 0.82f, 0.57f, 0.98f));
        render.d2d_context->DrawRectangle(
            D2D1::RectF(panel_left, panel_top, panel_right, current_bottom),
            render.brush.Get(), 1.5f);
    }

    D2D1_MATRIX_3X2_F transform{};
    render.d2d_context->GetTransform(&transform);
    render.d2d_context->PushAxisAlignedClip(
        D2D1::RectF(panel_left + 2, panel_top + 2, panel_right - 2, current_bottom - 2),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    render.d2d_context->SetTransform(
        D2D1::Matrix3x2F::Scale(1.0f, unfold,
                              D2D1::Point2F(0.0f, panel_top)) * transform);
    std::wstring title = state.popup_game ? wide(state.popup_game->title()) : state.popup_document ? wide(state.popup_document->title) : L"> " + state.popup_job->command;
    if (title.size() > 34) title = title.substr(0, 33) + L"…";
    draw_text(title, signal ? render.signal_heading.Get() : render.tiny_format.Get(),
              panel_left + 12, panel_top + 10,
              panel_left + 245, panel_top + 30, color(0.81f, 0.89f, 0.82f));
    const std::wstring status = state.popup_game ? std::to_wstring(kalwer::wallet.balance)+L" koins" : state.popup_browser||state.popup_fred?L"":state.popup_document ? L"TEXT" : state.popup_job->running.load() ? L"RUNNING" : L"EXIT " + std::to_wstring(state.popup_job->exit_code.load());
    draw_text(status, render.tiny_format.Get(), panel_left + 246, panel_top + 10,
              state.popup_game?panel_right-50:panel_left+315, panel_top + 30, color(0.46f, 0.82f, 0.57f));
    if (!state.popup_game && !state.popup_fred &&
        (!state.popup_browser || state.popup_browser->service != "video-download"))
        draw_popup_button(L"COPY", PopupButton::copy,
                      panel_right - 142, panel_right - 92, panel_top + 6);
    if (elevated_command.empty() && state.popup_job) draw_popup_button(L"BG", PopupButton::background,
                      panel_right - 86, panel_right - 49, panel_top + 6);
    draw_popup_button(L"×", PopupButton::close,
                      panel_right - 43, panel_right - 10, panel_top + 6);
    set_brush(color(0.31f, 0.68f, 0.47f, 0.28f));
    render.d2d_context->DrawLine(D2D1::Point2F(panel_left + 10, panel_top + 39),
                                  D2D1::Point2F(panel_right - 10, panel_top + 39),
                                  render.brush.Get(), 1.0f);
    if(state.popup_fred){
        auto p=state.popup_fred;
        if(p->game){ComPtr<ID2D1Bitmap> image;auto properties=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));if(SUCCEEDED(render.d2d_context->CreateBitmap(D2D1::SizeU(256,192),p->api->pixels(p->game),256*4,&properties,image.GetAddressOf())))render.d2d_context->DrawBitmap(image.Get(),D2D1::RectF(panel_left+12,124,panel_right-12,460),1,D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);}
        else draw_text(wide(p->error),render.tiny_format.Get(),panel_left+14,100,panel_right-14,420,color(.8f,.93f,.83f));
        render.d2d_context->SetTransform(transform);render.d2d_context->PopAxisAlignedClip();return;
    }
    if(state.popup_browser){draw_file_panel(panel_left+12,94);render.d2d_context->SetTransform(transform);render.d2d_context->PopAxisAlignedClip();return;}
    if (state.popup_game) {
        auto game_transform = D2D1::Matrix3x2F::Translation(0,-38) *
            D2D1::Matrix3x2F::Scale(448.f/420,506.f/452) *
            D2D1::Matrix3x2F::Translation(panel_left+12,94) *
            D2D1::Matrix3x2F::Scale(1,unfold,D2D1::Point2F(0,panel_top)) * transform;
        render.d2d_context->SetTransform(game_transform);
        GamePainter painter; state.popup_game->draw(painter,true);
        render.d2d_context->SetTransform(transform); render.d2d_context->PopAxisAlignedClip(); return;
    }
    const std::wstring output = popup_output_text();
    const std::wstring displayed = output.empty() && state.popup_job ? L"STARTING COMMAND…" : output;
    ComPtr<IDWriteTextLayout> output_layout;
    render.write_factory->CreateTextLayout(
        displayed.c_str(), static_cast<UINT32>(displayed.size()),
        render.terminal_format.Get(), panel_right - panel_left - 24.0f,
        panel_bottom - panel_top - 62.0f, output_layout.GetAddressOf());
    if (output_layout) {
        if (!output.empty() && state.popup_selection_anchor != state.popup_selection_end) {
            const UINT32 first = std::min(state.popup_selection_anchor,
                                          state.popup_selection_end);
            const UINT32 last = std::min<UINT32>(
                static_cast<UINT32>(output.size()),
                std::max(state.popup_selection_anchor, state.popup_selection_end));
            UINT32 count = 0;
            output_layout->HitTestTextRange(first, last - first,
                panel_left + 12, panel_top + 50, nullptr, 0, &count);
            std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
            if (count) {
                output_layout->HitTestTextRange(first, last - first,
                    panel_left + 12, panel_top + 50, metrics.data(), count, &count);
                set_brush(color(0.16f, 0.48f, 0.29f, 0.92f));
                for (const auto& metric : metrics) {
                    render.d2d_context->FillRectangle(
                        D2D1::RectF(metric.left, metric.top,
                                    metric.left + metric.width,
                                    metric.top + metric.height), render.brush.Get());
                }
            }
        }
        set_brush(color(0.81f, 0.89f, 0.82f));
        render.d2d_context->DrawTextLayout(
            D2D1::Point2F(panel_left + 12, panel_top + 50), output_layout.Get(),
            render.brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    render.d2d_context->SetTransform(transform);
    render.d2d_context->PopAxisAlignedClip();
}

HRESULT render_frame() {
    auto& render = state.render;
    if (!render.swap_chain || !render.ui_target) return E_FAIL;
    const auto now = std::chrono::steady_clock::now();
    float opening = 1.0f;
    if (state.opening) {
        const float elapsed = std::chrono::duration<float>(now - state.opened_at).count();
        opening = std::clamp(elapsed / 0.145f, 0.0f, 1.0f);
        if (opening >= 1.0f) state.opening = false;
    }
    if (state.closing) {
        const float elapsed = std::chrono::duration<float, std::milli>(
            now - state.closing_at).count();
        opening = 1.0f - std::clamp(elapsed / kCloseDurationMs, 0.0f, 1.0f);
    }
    const float target_selection = static_cast<float>(state.selection);
    const float target_scroll = static_cast<float>(state.scroll_offset);
    float elapsed_ms = state.last_render_at.time_since_epoch().count()
        ? std::chrono::duration<float, std::milli>(now - state.last_render_at).count()
        : 16.0f;
    // An idle launcher can go seconds without a frame. Never feed that idle gap
    // into the interpolator: it used to make the first arrow press snap directly
    // to its destination while subsequent presses animated normally.
    elapsed_ms = std::clamp(elapsed_ms, 1.0f, 24.0f);
    state.last_render_at = now;
    const float response = 1.0f - std::exp(-elapsed_ms / 92.0f);
    state.selection_visual += (target_selection - state.selection_visual) * response;
    state.scroll_visual += (target_scroll - state.scroll_visual) * response;

    render.d2d_context->SetTarget(render.ui_target.Get());
    // The composition surface is sized in physical pixels while every Kalwer
    // layout constant is expressed in logical DIPs. Apply the monitor scale to
    // the finished UI just as the mask shader maps its normalized coordinates
    // back to the logical 650x632 canvas. Keeping these transforms paired is
    // essential: otherwise the rows render at 100% while the GPU outline and
    // halftone render at 125/150%, visibly detaching from the interface.
    render.d2d_context->SetTransform(
        D2D1::Matrix3x2F::Scale(render.scale, render.scale));
    render.d2d_context->BeginDraw();
    render.d2d_context->Clear(color(0, 0, 0, 0));
    render.d2d_context->SetTransform(D2D1::Matrix3x2F::Translation(0, static_cast<float>(update_banner.offset())) *
                                     D2D1::Matrix3x2F::Scale(render.scale, render.scale));
    if (detached_popup()) {
        render.d2d_context->SetTransform(D2D1::Matrix3x2F::Translation(-kLogicalWidth,0)*D2D1::Matrix3x2F::Scale(render.scale,render.scale));
    } else { draw_search(); draw_results(); }
    draw_command_popup();
    render.d2d_context->SetTransform(D2D1::Matrix3x2F::Scale(render.scale, render.scale));
    if (update_banner.visible() && !detached_popup()) {
        fill_round(15, 5, 635, 33, 6, color(0.04f, 0.22f, 0.12f, 0.98f));
        draw_text(std::wstring(L"Updated to v") + kKalwerVersion, render.title_format.Get(),
                  29, 9, 620, 31, color(0.68f, 0.94f, 0.76f));
    }
    HRESULT result = render.d2d_context->EndDraw();
    render.d2d_context->SetTarget(nullptr);
    if (FAILED(result)) return result;

    render.d3d_context->OMSetRenderTargets(1, render.back_view.GetAddressOf(), nullptr);
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(render.pixel_width);
    viewport.Height = static_cast<float>(render.pixel_height);
    viewport.MaxDepth = 1.0f;
    render.d3d_context->RSSetViewports(1, &viewport);
    render.d3d_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    render.d3d_context->VSSetShader(render.vertex_shader.Get(), nullptr, 0);
    render.d3d_context->PSSetShader(render.pixel_shader.Get(), nullptr, 0);
    static kalwer::WindowsDither dither;
    auto backdrop=kalwer::live_backdrop.copy();
    bool backdrop_ready=!state.opening && !state.closing && now-state.opened_at>=std::chrono::milliseconds(950);
    bool has_backdrop=backdrop_ready && dither.update(render.d3d.Get(),render.d3d_context.Get(),backdrop,detached_popup()?kalwer::appearance.popup_mode:kalwer::appearance.mode);
    ID3D11ShaderResourceView* backdrop_view=has_backdrop?dither.view.Get():nullptr;
    render.d3d_context->PSSetShaderResources(1,1,&backdrop_view);
    ID3D11ShaderResourceView* view = render.ui_view.Get();
    render.d3d_context->PSSetShaderResources(0, 1, &view);
    ID3D11SamplerState* sampler = render.sampler.Get();
    render.d3d_context->PSSetSamplers(0, 1, &sampler);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    result = render.d3d_context->Map(render.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD,
                                     0, &mapped);
    if (FAILED(result)) return result;
    struct alignas(16) ShaderParameters {
        float logical_width;
        float logical_height;
        float opening;
        float selection_y;
        std::int32_t has_results;
        std::int32_t closing;
        float padding[2];
        float theme_accent[4];
        float signal_cream[4];
    };
    static_assert(sizeof(ShaderParameters) == kShaderParameterBytes);
    constexpr auto cream = signal_color(kalwer::signal_geometry::cream);
    ShaderParameters parameters{
        static_cast<float>(detached_popup() ? kPopupLogicalWidth : state.popup_open ? kExpandedLogicalWidth : kLogicalWidth),
        static_cast<float>(kLogicalHeight),
        opening,
        results_y() + result_slide() + update_banner.offset() + (state.selection_visual - state.scroll_visual) * kRowPitch,
        state.results.empty() || detached_popup() ? 0 : 1,
        state.closing ? 1 : 0,
        {has_backdrop?float(detached_popup()?kalwer::appearance.popup_mode:kalwer::appearance.mode)+(kalwer::appearance.bw?10.f:0.f):0.f,detached_popup()?kalwer::appearance.opacity/100.f:0.f},
        {((kalwer::themes[kalwer::appearance.theme].accent>>16)&255)/255.f,((kalwer::themes[kalwer::appearance.theme].accent>>8)&255)/255.f,(kalwer::themes[kalwer::appearance.theme].accent&255)/255.f,(detached_popup()?kalwer::appearance.popup_keep_halftone:kalwer::appearance.keep_halftone)?1.f:0.f},
        {kalwer::appearance.windows() ? results_y() + update_banner.offset() + kSelectableResults * kRowPitch : cream.r,
         cream.g, cream.b, kalwer::appearance.uses_signal_geometry() ? 1.f : kalwer::appearance.press() ? -1.f : kalwer::appearance.windows() ? -2.f : 0.f},
    };
    std::memcpy(mapped.pData, &parameters, sizeof(parameters));
    render.d3d_context->Unmap(render.constants.Get(), 0);
    ID3D11Buffer* constants = render.constants.Get();
    render.d3d_context->PSSetConstantBuffers(0, 1, &constants);
    render.d3d_context->Draw(3, 0);
    ID3D11ShaderResourceView* null_view = nullptr;
    render.d3d_context->PSSetShaderResources(0, 1, &null_view);
    render.d3d_context->PSSetShaderResources(1, 1, &null_view);
    result = render.swap_chain->Present(1, 0);
    const bool popup_animating = state.popup_closing || (state.popup_open && popup_animation_progress() < 0.999f);
    state.render_dirty = state.opening || state.closing || popup_animating || (state.popup_browser&&state.popup_browser->animating) ||
                         (!state.popup_open && now-state.results_arrived<std::chrono::milliseconds(160)) ||
                         std::abs(target_selection - state.selection_visual) > 0.01f ||
                         std::abs(target_scroll - state.scroll_visual) > 0.01f;
    return result;
}

float monitor_scale(HMONITOR monitor) {
    UINT dpi_x = 96, dpi_y = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y);
    return std::clamp(dpi_x / 96.0f, 1.0f, 3.0f);
}

HRESULT position_and_resize() {
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO information{};
    information.cbSize = sizeof(information);
    GetMonitorInfoW(monitor, &information);
    const float scale = monitor_scale(monitor);
    const int logical_width = detached_popup() ? kPopupLogicalWidth : state.popup_open ? kExpandedLogicalWidth : kLogicalWidth;
    const int width = static_cast<int>(std::lround(logical_width * scale));
    const int height = static_cast<int>(std::lround(kLogicalHeight * scale));
    const int launcher_width = static_cast<int>(std::lround(kLogicalWidth * scale));
    const int centered = information.rcWork.left +
        ((information.rcWork.right - information.rcWork.left) - launcher_width) / 2;
    const int work_left = static_cast<int>(information.rcWork.left);
    const int work_right = static_cast<int>(information.rcWork.right);
    const int x = std::max(work_left + 8,
        std::min(centered, work_right - width - 8));
    const int y = information.rcWork.top +
                  ((information.rcWork.bottom - information.rcWork.top) - height) / 3;
    SetWindowPos(state.window, HWND_TOPMOST, detached_popup() ? work_right-width-8 : x, detached_popup() ? information.rcWork.top+8 : y, width, height,
                 SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    if (state.render.pixel_width != static_cast<UINT>(width) ||
        state.render.pixel_height != static_cast<UINT>(height)) {
        return create_size_resources(static_cast<UINT>(width), static_cast<UINT>(height), scale);
    }
    return S_OK;
}

constexpr int kStartupYes = 301;
constexpr int kStartupNo = 302;

LRESULT CALLBACK top_card_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    const bool passive = window == launcher_notice_window;

    switch (message) {
    case WM_NCHITTEST:
        if (passive) return HTTRANSPARENT;
        break;
    case WM_TIMER:
        if (passive) { DestroyWindow(window); return 0; }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT bounds{};
        GetClientRect(window, &bounds);
        HBRUSH background = CreateSolidBrush(RGB(9, 29, 19));
        FillRect(dc, &bounds, background);
        DeleteObject(background);
        HBRUSH border = CreateSolidBrush(RGB(93, 177, 123));
        FrameRect(dc, &bounds, border);
        DeleteObject(border);
        bounds.left += MulDiv(14, GetDpiForWindow(window), 96);
        bounds.right -= MulDiv(14, GetDpiForWindow(window), 96);
        if (!passive) {
            bounds.top += MulDiv(6, GetDpiForWindow(window), 96);
            bounds.bottom = bounds.top + MulDiv(20, GetDpiForWindow(window), 96);
        }
        SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(210, 238, 219));
        const wchar_t* text = passive ? launcher_notice_text.c_str() : L"Start Kalwer when you sign in?";
        DrawTextW(dc, text, -1, &bounds, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DRAWITEM: {
        auto* button = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
        if (!button || button->CtlType != ODT_BUTTON) break;
        const bool primary = button->CtlID == kStartupYes;
        const bool pressed = (button->itemState & ODS_SELECTED) != 0;
        const bool focused = (button->itemState & ODS_FOCUS) != 0;
        HBRUSH fill = CreateSolidBrush(primary ? RGB(pressed ? 117 : 154, 216, 172)
                                               : RGB(pressed ? 27 : 20, 54, 35));
        FillRect(button->hDC, &button->rcItem, fill);
        DeleteObject(fill);
        SetTextColor(button->hDC, primary ? RGB(10, 32, 19) : RGB(210, 238, 219));
        SetBkMode(button->hDC, TRANSPARENT);
        RECT rect = button->rcItem;
        DrawTextW(button->hDC, primary ? L"Yes" : L"No", -1, &rect,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (focused) { InflateRect(&rect, -2, -2); DrawFocusRect(button->hDC, &rect); }
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wparam) == IDCANCEL) { DestroyWindow(window); return 0; }
        if (LOWORD(wparam) == kStartupYes || LOWORD(wparam) == kStartupNo) {
            if (LOWORD(wparam) == kStartupYes && !set_autostart(true)) {
                MessageBoxW(window, L"Could not enable startup.", L"Kalwer", MB_OK | MB_ICONERROR);
                return 0;
            }
            startup_answered = true;
            save_settings();
            DestroyWindow(window);
            return 0;
        }
        break;
    case WM_DESTROY:
        if (passive) launcher_notice_window = nullptr;
        else if (window == startup_prompt_window) startup_prompt_window = nullptr;
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

HWND create_top_card(const wchar_t* title, int width, int height, DWORD flags, HWND owner) {
    constexpr wchar_t name[] = L"Kalwer.TopCard";
    WNDCLASSW type{};
    type.lpfnWndProc = top_card_proc;
    type.hInstance = state.instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = name;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;

    RECT launcher{};
    GetWindowRect(state.window, &launcher);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(state.window, MONITOR_DEFAULTTONEAREST), &monitor);
    const int dpi = GetDpiForWindow(state.window);
    const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
    const int y = std::max(int(monitor.rcWork.top), int(launcher.top) + px(kSearchY - height - 4));
    return CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | flags, name, title,
        WS_POPUP, launcher.left + px(kSearchX), y, px(width), px(height),
        owner, nullptr, state.instance, nullptr);
}

void show_launcher_notice(const char* text) {
    if (launcher_notice_window) DestroyWindow(launcher_notice_window);
    launcher_notice_text = wide(text);
    launcher_notice_window = create_top_card(L"Kalwer notification", 460, 42,
                                             WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, nullptr);
    if (!launcher_notice_window) return;
    ShowWindow(launcher_notice_window, SW_SHOWNOACTIVATE);
    SetTimer(launcher_notice_window, 1, 5500, nullptr);
}

struct DelayedInput {
    std::vector<INPUT> events;
    std::chrono::steady_clock::time_point deadline;
    std::string label;
    int displayed_seconds = 0;
} delayed_input;

INPUT key_event(WORD key, WORD unit = 0) {
    INPUT event{};
    event.type = INPUT_KEYBOARD;
    event.ki.wVk = key;
    event.ki.wScan = unit;
    if (unit) event.ki.dwFlags = KEYEVENTF_UNICODE;
    else if ((MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX) & 0xFF00) == 0xE000)
        event.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    return event;
}

void append_key(std::vector<INPUT>& events, WORD key, WORD unit = 0) {
    auto event = key_event(key, unit);
    events.push_back(event);
    event.ki.dwFlags |= KEYEVENTF_KEYUP;
    events.push_back(event);
}

std::vector<INPUT> clipboard_keystrokes() {
    std::wstring text;
    if (!OpenClipboard(state.window)) return {};
    if (const auto handle = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* data = static_cast<const wchar_t*>(GlobalLock(handle))) {
            const size_t limit = std::min<size_t>(32769, GlobalSize(handle)/sizeof(*data));
            const auto* end = std::find(data, data + limit, L'\0');
            if (end != data + limit) text.assign(data, end);
            GlobalUnlock(handle);
        }
    }
    CloseClipboard();
    std::vector<INPUT> events;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'\r' && i + 1 < text.size() && text[i+1] == L'\n') continue;
        if (c == L'\r' || c == L'\n') append_key(events, VK_RETURN);
        else if (c == L'\t') append_key(events, VK_TAB);
        else if (c >= L' ') append_key(events, 0, c);
        else return {};
    }
    return events;
}

std::vector<INPUT> delayed_keystroke(std::string input) {
    const auto character = wide(input);
    for (auto& ch : input) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    static constexpr struct { std::string_view name; WORD key; } keys[] = {
        {"enter", VK_RETURN}, {"return", VK_RETURN}, {"tab", VK_TAB}, {"space", VK_SPACE},
        {"backspace", VK_BACK}, {"left", VK_LEFT}, {"right", VK_RIGHT}, {"up", VK_UP},
        {"down", VK_DOWN}, {"home", VK_HOME}, {"end", VK_END}, {"esc", VK_ESCAPE},
        {"escape", VK_ESCAPE}, {"delete", VK_DELETE}, {"insert", VK_INSERT},
        {"page_up", VK_PRIOR}, {"page_down", VK_NEXT}, {"ctrl", VK_LCONTROL},
        {"shift", VK_LSHIFT}, {"alt", VK_LMENU}, {"super", VK_LWIN},
    };
    std::vector<INPUT> events;
    for (const auto& key : keys) {
        if (key.name == input) {
            append_key(events, key.key);
            return events;
        }
    }
    if (input.size() == 6 && input.starts_with("mouse") && input[5] >= '1' && input[5] <= '5') {
        constexpr DWORD flags[][2] = {
            {MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP}, {MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP},
            {MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_MIDDLEUP}, {MOUSEEVENTF_XDOWN, MOUSEEVENTF_XUP},
            {MOUSEEVENTF_XDOWN, MOUSEEVENTF_XUP},
        };
        const int index = input[5] - '1';
        for (const DWORD flag : flags[index]) {
            INPUT event{};
            event.type = INPUT_MOUSE;
            event.mi.dwFlags = flag;
            event.mi.mouseData = index < 3 ? 0 : (index == 3 ? XBUTTON1 : XBUTTON2);
            events.push_back(event);
        }
        return events;
    }
    if (input.starts_with('f')) {
        const int function = kalwer::delaypress::parse_seconds(input.substr(1));
        if (function >= 1 && function <= 24 && input.back() >= '0' && input.back() <= '9') {
            append_key(events, WORD(VK_F1 + function - 1));
            return events;
        }
    }
    if (character.size() != 1) return {};
    const SHORT key = VkKeyScanW(character.front());
    if (key == -1) {
        append_key(events, 0, character.front());
        return events;
    }
    const BYTE modifiers = HIBYTE(key);
    constexpr WORD keys_by_bit[] = {VK_LSHIFT, VK_LCONTROL, VK_LMENU};
    for (int bit = 0; bit < 3; ++bit)
        if (modifiers & (1 << bit)) events.push_back(key_event(keys_by_bit[bit]));
    append_key(events, LOBYTE(key));
    for (int bit = 2; bit >= 0; --bit) {
        if (modifiers & (1 << bit)) {
            auto up = key_event(keys_by_bit[bit]);
            up.ki.dwFlags |= KEYEVENTF_KEYUP;
            events.push_back(up);
        }
    }
    return events;
}

void cancel_delayed_input() {
    if (delayed_input.events.empty()) return;
    UnregisterHotKey(state.window, kCancelInputHotkey);
    delayed_input = {};
    if (launcher_notice_window) DestroyWindow(launcher_notice_window);
}

void poll_delayed_input() {
    if (delayed_input.events.empty()) return;
    const auto remaining = delayed_input.deadline - std::chrono::steady_clock::now();
    if (remaining > std::chrono::steady_clock::duration::zero()) {
        const int seconds = int(std::chrono::ceil<std::chrono::seconds>(remaining).count());
        if (seconds != delayed_input.displayed_seconds) {
            delayed_input.displayed_seconds = seconds;
            const auto label = delayed_input.label + " in " + std::to_string(seconds) + "s  ·  Esc cancels";
            show_launcher_notice(label.c_str());
        }
        return;
    }
    const auto foreground = GetForegroundWindow();
    auto events = std::move(delayed_input.events);
    UnregisterHotKey(state.window, kCancelInputHotkey);
    delayed_input = {};
    if (launcher_notice_window) DestroyWindow(launcher_notice_window);
    if (!foreground || foreground == state.window || foreground == state.settings_window ||
        foreground == startup_prompt_window) {
        show_launcher_notice("Delayed input canceled. Focus another app before the timer ends.");
    } else if (SendInput(static_cast<UINT>(events.size()), events.data(),
                         sizeof(INPUT)) != events.size()) {
        show_launcher_notice("Windows could not send the input to the focused app.");
    }
}

void schedule_delayed_input(bool paste) {
    const auto command = paste ? std::optional(kalwer::delaypress::Command{"Clipboard", 3})
                               : kalwer::delaypress::parse_command(utf8(window_text(state.edit)));
    if (!command) {
        show_launcher_notice("Use /delaypress enter 20s or /delaypress mouse1 20s.");
        return;
    }
    auto events = paste ? clipboard_keystrokes() : delayed_keystroke(command->input);
    if (events.empty()) {
        show_launcher_notice(paste ? "Clipboard needs compatible plain text (up to 32,768 characters)."
                                   : "That key or mouse button is unavailable.");
        return;
    }
    if (!delayed_input.events.empty()) cancel_delayed_input();
    if (!RegisterHotKey(state.window, kCancelInputHotkey, MOD_NOREPEAT, VK_ESCAPE)) {
        show_launcher_notice("Could not register Esc to cancel delayed input.");
        return;
    }
    delayed_input = {std::move(events),
        std::chrono::steady_clock::now() + std::chrono::seconds(command->seconds), command->input};
    hide_launcher();
    poll_delayed_input();
}

void show_startup_prompt() {
    if (startup_answered || startup_prompt_window || autostart_enabled() || !elevated_command.empty()) return;
    startup_prompt_window = create_top_card(L"Kalwer startup", 330, 66, WS_EX_CONTROLPARENT, state.window);
    if (!startup_prompt_window) return;
    const int dpi = GetDpiForWindow(startup_prompt_window);
    const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
    HWND no_button = nullptr;
    for (int id : {kStartupYes, kStartupNo}) {
        const bool yes = id == kStartupYes;
        auto button = CreateWindowExW(0, L"BUTTON", yes ? L"Yes" : L"No",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, px(yes ? 160 : 242), px(31),
            px(72), px(25), startup_prompt_window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            state.instance, nullptr);
        SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        if (!yes) no_button = button;
    }
    ShowWindow(startup_prompt_window, SW_SHOW);
    if (no_button) SetFocus(no_button);
}

void show_launcher() {
    update_banner.opened();
    const auto now = std::chrono::steady_clock::now();
    const bool restore = !state.restored_query.empty() &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - state.hidden_at).count() <=
            state.prompt_retention_ms;
    if (!restore) {
        state.restored_query.clear();
        set_window_text_preserving_end(state.edit, L"");
        update_results();
    } else {
        set_window_text_preserving_end(state.edit, state.restored_query);
        update_results();
        state.restore_search_selection=state.search_pending;
        state.selection = std::clamp(state.restored_selection, 0,
                                     std::max(0, static_cast<int>(state.results.size()) - 1));
        state.scroll_offset = std::clamp(state.restored_scroll, 0,
            std::max(0, static_cast<int>(state.results.size()) - kSelectableResults));
    }
    const HRESULT resize_result = position_and_resize();
    if (FAILED(resize_result)) {
        const std::wstring message = L"Could not create the transparent GPU surface.\nStage: " +
                                     state.graphics_stage;
        fail_message(message.c_str(), resize_result);
        return;
    }
    state.visible = true;
    state.opening = true;
    state.closing = false;
    state.opened_at = now;
    kalwer::live_backdrop.configure(false,0,0,1);
    state.last_render_at = now;
    state.selection_visual = static_cast<float>(state.selection);
    state.scroll_visual = static_cast<float>(state.scroll_offset);
    state.render_dirty = true;
    ShowWindow(state.window, SW_SHOWNORMAL);
    SetForegroundWindow(state.window);
    SetFocus(state.edit);
    layout_inline_input();
    render_frame();
    show_startup_prompt();
}

void finish_hide_launcher() {
    if (!elevated_command.empty()) { DestroyWindow(state.window); return; }
    ShowWindow(state.window, SW_HIDE);
    state.visible = false;
    state.closing = false;
    state.render_dirty = false;
}

void hide_launcher() {
    state.pending_activate=false;
    if (!state.visible || state.popup_open || state.closing) return;
    if (startup_prompt_window) DestroyWindow(startup_prompt_window);
    if (launcher_notice_window) DestroyWindow(launcher_notice_window);
    state.restored_query = window_text(state.edit);
    state.restored_selection = state.selection;
    state.restored_scroll = state.scroll_offset;
    state.hidden_at = std::chrono::steady_clock::now();
    state.closing = true;
    layout_inline_input();
    state.opening = false;
    state.closing_at = state.hidden_at;
    state.render_dirty = true;
}

void cleanup_jobs() {
    for (const auto& job : state.jobs) {
        if (job->running.load() && job->process) TerminateProcess(job->process, 130);
        if (job->input_write) {
            CloseHandle(job->input_write);
            job->input_write = nullptr;
        }
        if (job->waiter.joinable()) job->waiter.join();
        if (job->pseudo_console) ClosePseudoConsole(job->pseudo_console);
        if (job->reader.joinable()) {
            job->reader.join();
        }
        if (job->output_read) CloseHandle(job->output_read);
        if (job->process_thread) CloseHandle(job->process_thread);
        if (job->process) CloseHandle(job->process);
    }
    state.jobs.clear();
    if (state.notification_icon_added) {
        NOTIFYICONDATAW notification{};
        notification.cbSize = sizeof(notification);
        notification.hWnd = state.window;
        notification.uID = 7;
        Shell_NotifyIconW(NIM_DELETE, &notification);
        state.notification_icon_added = false;
    }
}

void layout_inline_input() {
    if(!state.edit)return;
    const auto text=window_text(state.edit);
    bool multiline=text.find_first_of(L"\r\n")!=std::wstring::npos;
    const float scale=std::max(.5f,state.render.scale);
    static HFONT font=nullptr;static int font_height=0;
    int height=static_cast<int>(std::lround(20*scale));
    if(height!=font_height){
        HFONT next=CreateFontW(-height,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
        SendMessageW(state.edit,WM_SETFONT,reinterpret_cast<WPARAM>(next),FALSE);
        if(font)DeleteObject(font);
        font=next;font_height=height;
    }
    const int width=static_cast<int>(548*scale);
    // Native wrapping and scrolling use the actual visible input width, even offscreen.
    RECT old{};GetClientRect(state.edit,&old);
    if(old.right!=width)SetWindowPos(state.edit,nullptr,-2000,-2000,width,200,SWP_NOZORDER|SWP_NOACTIVATE);
    const int lines=multiline?std::clamp(static_cast<int>(SendMessageW(state.edit,EM_GETLINECOUNT,0,0)),2,8):1;
    input_extra_height=multiline?(lines-1)*25.f:0;
    const bool visible=multiline && !state.popup_open && !state.closing && !state.opening;
    const int x=visible?static_cast<int>(67*scale):-2000;
    const int y=visible?static_cast<int>((31+update_banner.offset())*scale):-2000;
    RECT bounds{};GetWindowRect(state.edit,&bounds);POINT origin{bounds.left,bounds.top};ScreenToClient(state.window,&origin);
    int wanted_height=static_cast<int>(25*lines*scale);
    if(origin.x!=x || origin.y!=y || bounds.right-bounds.left!=width || bounds.bottom-bounds.top!=wanted_height)
        SetWindowPos(state.edit,HWND_TOP,x,y,width,wanted_height,SWP_NOACTIVATE);
}
HWND multiline_window=nullptr,multiline_edit=nullptr;
WNDPROC multiline_edit_proc=nullptr;
std::uint64_t multiline_job_id=0,terminal_draft_job_id=0;
std::wstring terminal_multiline_draft;
void finish_multiline(bool submit,bool elevated=false) {
    if(!multiline_window)return;
    auto text=window_text(multiline_edit);bool terminal=multiline_job_id!=0;
    if(terminal){
        terminal_draft_job_id=multiline_job_id;terminal_multiline_draft=text;
        if(submit && state.popup_job && state.popup_job->id==multiline_job_id && state.popup_job->running.load()){
            auto source=utf8(text);std::string input;
            for(size_t i=0;i<source.size();i++){if(source[i]=='\n'){if(i==0 || source[i-1]!='\r')input+='\r';}else input+=source[i];}
            input+='\r';write_job_input(input.data(),static_cast<DWORD>(input.size()));terminal_multiline_draft.clear();
        }
    }else{SetWindowTextW(state.edit,text.c_str());SendMessageW(state.edit,EM_SETSEL,text.size(),text.size());}
    DestroyWindow(multiline_window);multiline_job_id=0;
    if(submit && !terminal)activate_selection(elevated);
    else if(terminal && state.popup_open){SetForegroundWindow(state.window);SetFocus(state.edit);}
}
LRESULT CALLBACK multiline_input_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    if(message==WM_KEYDOWN && wparam==VK_ESCAPE){finish_multiline(false);return 0;}
    if(message==WM_KEYDOWN && wparam==VK_RETURN && !(GetKeyState(VK_SHIFT)&0x8000)){finish_multiline(true,(GetKeyState(VK_CONTROL)&0x8000)!=0);return 0;}
    return CallWindowProcW(multiline_edit_proc,window,message,wparam,lparam);
}
LRESULT CALLBACK multiline_window_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    if(message==WM_CLOSE){finish_multiline(false);return 0;}
    if(message==WM_DESTROY){multiline_window=multiline_edit=nullptr;return 0;}
    if(message==WM_CTLCOLOREDIT)return reinterpret_cast<LRESULT>(inline_input_brush(reinterpret_cast<HDC>(wparam)));
    if(message==WM_SIZE && multiline_edit){MoveWindow(multiline_edit,12,40,LOWORD(lparam)-24,HIWORD(lparam)-52,TRUE);return 0;}
    return DefWindowProcW(window,message,wparam,lparam);
}
void open_multiline_editor(bool terminal=false) {
    if(!terminal){SendMessageW(state.edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\r\n"));layout_inline_input();state.render_dirty=true;return;}
    if(multiline_window){SetFocus(multiline_edit);return;}
    WNDCLASSW cls{};cls.hInstance=state.instance;cls.lpfnWndProc=multiline_window_proc;cls.lpszClassName=L"KalwerMultilineInput";cls.hCursor=LoadCursorW(nullptr,IDC_IBEAM);cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);RegisterClassW(&cls);
    multiline_job_id=terminal && state.popup_job?state.popup_job->id:0;
    auto text=terminal?(multiline_job_id==terminal_draft_job_id?terminal_multiline_draft:L""):window_text(state.edit);DWORD begin=0,end=0;
    if(!terminal){SendMessageW(state.edit,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));text.replace(begin,end-begin,L"\r\n");begin+=2;}else begin=static_cast<DWORD>(text.size());
    const float scale=state.render.scale;
    multiline_window=CreateWindowExW(0,cls.lpszClassName,L"Kalwer multiline input",WS_CHILD|WS_CLIPCHILDREN,
        static_cast<int>((kLogicalWidth+40)*scale),static_cast<int>(420*scale),static_cast<int>(448*scale),static_cast<int>(175*scale),state.window,nullptr,state.instance,nullptr);
    if(!multiline_window)return;
    HWND label=CreateWindowExW(0,L"STATIC",L"Enter: submit   Shift+Enter: newline   Escape: keep draft",WS_CHILD|WS_VISIBLE,12,10,620,24,multiline_window,nullptr,state.instance,nullptr);
    multiline_edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",text.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,12,40,620,285,multiline_window,nullptr,state.instance,nullptr);
    SendMessageW(label,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);SendMessageW(multiline_edit,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(ANSI_FIXED_FONT)),TRUE);
    SendMessageW(multiline_edit,EM_SETLIMITTEXT,1024*1024,0);SendMessageW(multiline_edit,EM_SETSEL,begin,begin);
    multiline_edit_proc=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(multiline_edit,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(multiline_input_proc)));
    RECT area{};GetClientRect(multiline_window,&area);
    MoveWindow(label,8,6,area.right-16,24,TRUE);MoveWindow(multiline_edit,8,32,area.right-16,area.bottom-40,TRUE);
    ShowWindow(multiline_window,SW_SHOW);SetFocus(multiline_edit);
}

LRESULT CALLBACK edit_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (state.popup_closing && (message == WM_KEYDOWN || message == WM_CHAR || message == WM_PASTE)) return 0;
    if(state.popup_fred){
        if(message==WM_KEYDOWN&&wparam==VK_ESCAPE)close_popup(false,false);
        else if(message==WM_KEYDOWN||message==WM_KEYUP){state.popup_fred->key(UINT(wparam),message==WM_KEYDOWN);state.render_dirty=true;}
        if(message==WM_KEYDOWN||message==WM_KEYUP||message==WM_CHAR||message==WM_PASTE)return 0;
    }
    if(state.popup_browser){
        if(message==WM_SYSKEYDOWN&&wparam==VK_RETURN)return 0;
        if(message==WM_KEYDOWN){state.popup_browser->keydown(UINT(wparam),(GetKeyState(VK_CONTROL)&0x8000)!=0);state.render_dirty=true;}
        if(message==WM_KEYDOWN||message==WM_CHAR||message==WM_PASTE||message==WM_CUT||message==WM_CLEAR)return 0;
    }
    if (state.popup_game) {
        if(message==WM_KEYUP){int k=wparam==VK_LEFT?1:wparam==VK_RIGHT?2:wparam==VK_UP?3:wparam==VK_DOWN?4:wparam>='A' && wparam<='Z'?int(wparam-'A'+'a'):int(wparam);state.popup_game->release(k);return 0;}
        if (message == WM_KEYDOWN) {
            if (wparam == VK_ESCAPE) close_popup(false, false);
            else {
                int k=wparam==VK_LEFT?1:wparam==VK_RIGHT?2:wparam==VK_UP?3:wparam==VK_DOWN?4:wparam>='A' && wparam<='Z'?int(wparam-'A'+'a'):int(wparam);
                state.popup_game->key(k); state.render_dirty=true;
            }
        }
        if (message == WM_KEYDOWN || message == WM_CHAR || message == WM_PASTE) return 0;
    }
    if (state.popup_open && state.popup_document) {
        if (message == WM_KEYDOWN) {
            if (wparam == VK_ESCAPE) close_popup(false, false);
            else if (wparam == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                if (GetKeyState(VK_SHIFT) & 0x8000) copy_job_output(); else copy_popup_selection();
            } else if (wparam == VK_DOWN || wparam == VK_NEXT) state.popup_document_scroll += wparam == VK_NEXT ? 18 : 1;
            else if (wparam == VK_UP || wparam == VK_PRIOR) state.popup_document_scroll -= std::min<size_t>(state.popup_document_scroll, wparam == VK_PRIOR ? 18 : 1);
            state.render_dirty = true;
            return 0;
        }
        if (message == WM_CHAR || message == WM_PASTE || message == WM_CUT || message == WM_CLEAR) return 0;
    }
    if (state.popup_open && state.popup_job) {
        if (message == WM_KEYDOWN) {
            state.popup_job->interacted = true;
            const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if(wparam==VK_RETURN && shift){state.suppress_popup_launch_char=true;open_multiline_editor(true);return 0;}
            if (control) {
                if (wparam == 'A') {
                    const std::wstring output = popup_output_text();
                    state.popup_selection_anchor = 0;
                    state.popup_selection_end = static_cast<UINT32>(output.size());
                    state.render_dirty = true;
                    return 0;
                }
                if (wparam == 'C') {
                    if (shift || state.popup_selection_anchor == state.popup_selection_end) {
                        if (shift) copy_job_output();
                        else write_job_input("\x03", 1);
                    } else {
                        copy_popup_selection();
                    }
                    return 0;
                }
                if (wparam == 'X') {
                    copy_popup_selection();
                    return 0;
                }
                if (wparam == 'V') {
                    const std::string pasted = utf8(clipboard_text());
                    if (!pasted.empty()) write_job_input(
                        pasted.data(), static_cast<DWORD>(pasted.size()));
                    return 0;
                }
            }
            switch (wparam) {
                case VK_ESCAPE: close_popup(false, true); return 0;
                case VK_UP: write_job_input("\x1b[A", 3); return 0;
                case VK_DOWN: write_job_input("\x1b[B", 3); return 0;
                case VK_RIGHT: write_job_input("\x1b[C", 3); return 0;
                case VK_LEFT: write_job_input("\x1b[D", 3); return 0;
                case VK_HOME: write_job_input("\x1b[H", 3); return 0;
                case VK_END: write_job_input("\x1b[F", 3); return 0;
                case VK_DELETE: write_job_input("\x1b[3~", 4); return 0;
                case VK_PRIOR: write_job_input("\x1b[5~", 4); return 0;
                case VK_NEXT: write_job_input("\x1b[6~", 4); return 0;
                case VK_TAB: write_job_input("\t", 1); return 0;
            }
        }
        if (message == WM_CHAR) {
            wchar_t character = static_cast<wchar_t>(wparam);
            if (state.suppress_popup_launch_char) {
                state.suppress_popup_launch_char = false;
                if (character == L'\r' || character == L'\n') return 0;
            }
            if ((GetKeyState(VK_CONTROL) & 0x8000) &&
                (character == 1 || character == 3 || character == 22 || character == 24)) {
                return 0;
            }
            char encoded[8]{};
            const int length = WideCharToMultiByte(CP_UTF8, 0, &character, 1,
                                                    encoded, sizeof(encoded), nullptr, nullptr);
            if (length > 0) write_job_input(encoded, static_cast<DWORD>(length));
            return 0;
        }
        return CallWindowProcW(state.edit_proc, window, message, wparam, lparam);
    }
    if (message == WM_SYSKEYDOWN && wparam == VK_RETURN && (lparam & (1LL << 29))) {
        toggle_favorite();
        return 0;
    }
    if (message == WM_SYSCHAR && wparam == L'\r') return 0;
    if(message==WM_CHAR && (wparam==L'\r' || wparam==L'\n' || wparam==L'\t'))return 0;
    if (message == WM_KEYDOWN) {
        if(wparam=='A' && (GetKeyState(VK_CONTROL)&0x8000)){SendMessageW(window,EM_SETSEL,0,-1);state.render_dirty=true;return 0;}
        if(input_extra_height>0 && !(GetKeyState(VK_CONTROL)&0x8000) &&
           (wparam==VK_UP || wparam==VK_DOWN || wparam==VK_PRIOR || wparam==VK_NEXT))
            return CallWindowProcW(state.edit_proc,window,message,wparam,lparam);
        switch (wparam) {
            case VK_UP: move_selection(-1); return 0;
            case VK_DOWN: move_selection(1); return 0;
            case VK_PRIOR: move_selection(-kSelectableResults); return 0;
            case VK_NEXT: move_selection(kSelectableResults); return 0;
            case VK_ESCAPE: hide_launcher(); return 0;
            case VK_RETURN:
                if (GetKeyState(VK_MENU)&0x8000)toggle_favorite();
                else if(GetKeyState(VK_SHIFT)&0x8000)open_multiline_editor();
                else activate_selection((GetKeyState(VK_CONTROL) & 0x8000) != 0);
                return 0;
            case VK_TAB: {
                const auto suggestion = suggested_completion();
                if (!suggestion.empty()) {
                    SetWindowTextW(state.edit, suggestion.c_str());
                    SendMessageW(state.edit, EM_SETSEL, suggestion.size(), suggestion.size());
                }
                return 0;
            }
        }
    }
    if (message == WM_KEYDOWN &&
        (wparam == VK_LEFT || wparam == VK_RIGHT || wparam == VK_HOME ||
         wparam == VK_END ||
         (wparam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)))) {
        // The hidden native edit updates its selection synchronously, but cursor-only
        // movement does not emit EN_CHANGE. Redraw after it has handled the key so the
        // DirectWrite caret and selection follow the native edit on this same frame.
        const LRESULT result = CallWindowProcW(state.edit_proc, window, message,
                                               wparam, lparam);
        state.render_dirty = true;
        return result;
    }
    return CallWindowProcW(state.edit_proc, window, message, wparam, lparam);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            refresh_windows_palette();
            if (kalwer::appearance.windows()) state.render_dirty=true;
            break;
        case WM_CREATE: {
            state.edit = CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                -2000, -2000, 548, 25, window, reinterpret_cast<HMENU>(100),
                state.instance, nullptr);
            SendMessageW(state.edit,EM_SETLIMITTEXT,1024*1024,0);
            state.edit_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
                state.edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(edit_window_proc)));
            return 0;
        }
        case WM_CTLCOLOREDIT:
            return reinterpret_cast<LRESULT>(inline_input_brush(reinterpret_cast<HDC>(wparam)));
        case WM_COPYDATA: {
            auto data=reinterpret_cast<COPYDATASTRUCT*>(lparam);
            if(!elevated_command.empty()||!data||data->dwData!=0x4b534852||!data->lpData||data->cbData>65536)return FALSE;
            try{auto rows=kalwer::winservices::Json::parse(std::string(static_cast<char*>(data->lpData),data->cbData));if(!rows.is_array()||rows.empty()||rows.size()>16)return FALSE;std::vector<std::filesystem::path> files;for(auto&row:rows){auto path=std::filesystem::path(wide(row.get<std::string>()));if(!std::filesystem::is_regular_file(path))return FALSE;files.push_back(path);}show_shared_files(files);return TRUE;}catch(...){return FALSE;}
        }
        case WM_COMMAND:
            if (LOWORD(wparam) == 100 && HIWORD(wparam) == EN_CHANGE) {
                state.last_input_at = std::chrono::steady_clock::now();
                layout_inline_input();
                update_results();
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case WM_HOTKEY:
            if (wparam == kCancelInputHotkey) { cancel_delayed_input(); return 0; }
            if (wparam == kHotkeyId) {
                if (state.settings_window) { SetForegroundWindow(state.settings_window); return 0; }
                if (state.popup_game) { SetForegroundWindow(state.window); return 0; }
                if (HWND admin = FindWindowW(kWindowClass, kAdminWindowTitle)) {
                    PostMessageW(admin, kCloseAdminPopupMessage, 0, 0);
                    return 0;
                }
                if(state.popup_browser)state.popup_browser->keydown(VK_ESCAPE,false);else if (state.popup_open) close_popup(false, true);
                else if (state.visible) hide_launcher();
                else show_launcher();
            }
            return 0;
        case kCloseAdminPopupMessage:
            if (!elevated_command.empty() && state.popup_open) close_popup(false, true);
            return 0;
        case kToggleMessage:
            if (state.settings_window) { SetForegroundWindow(state.settings_window); return 0; }
                if (state.popup_game) { SetForegroundWindow(state.window); return 0; }
            if(state.popup_browser)state.popup_browser->keydown(VK_ESCAPE,false);else if (state.popup_open) close_popup(false, true);
            else if (state.visible) hide_launcher();
            else show_launcher();
            return 0;
        case WM_TIMER: {
            poll_delayed_input();
            static auto backdrop_last=std::chrono::steady_clock::now();
            if(std::chrono::steady_clock::now()-backdrop_last>std::chrono::milliseconds(160)) {
                int mode=detached_popup()?kalwer::appearance.popup_mode:kalwer::appearance.mode;
                bool settled=!state.opening && !state.closing && std::chrono::steady_clock::now()-state.opened_at>=std::chrono::milliseconds(950);
                bool capture=state.visible && settled && mode>0 && SetWindowDisplayAffinity(state.window,0x11);
                if(!mode)SetWindowDisplayAffinity(state.window,0);
                {std::lock_guard lock(kalwer::live_backdrop.mutex);kalwer::live_backdrop.window=state.window;}
                kalwer::live_backdrop.configure(capture,mode,kalwer::appearance.theme,kalwer::appearance.scale);
                if(capture)state.render_dirty=true;
                backdrop_last=std::chrono::steady_clock::now();
            }
            if (state.popup_game) {
                auto now=std::chrono::steady_clock::now();
                state.popup_game->tick(std::chrono::duration<double>(now-state.game_last).count());
                state.game_last=now;
                if (state.popup_game->focused) state.render_dirty=true;
            }
            if (state.popup_closing && popup_elapsed_ms() <= 0) {
                state.popup_open = false; state.popup_closing = false;
                state.popup_job = nullptr; state.popup_document.reset();
                if(state.popup_fred){state.popup_fred.reset();finish_hide_launcher();position_and_resize();return 0;}
                if(state.popup_browser){bool notes=state.popup_browser->service=="notes";state.popup_browser.reset();position_and_resize();if(notes){state.restored_query=window_text(state.edit);state.hidden_at=std::chrono::steady_clock::now();show_launcher();}else finish_hide_launcher();return 0;}
                if (state.popup_game) { state.popup_game.reset(); finish_hide_launcher(); position_and_resize(); return 0; }
                position_and_resize(); hide_launcher();
            }
            if (update_ready && !update_status.checking() && delayed_input.events.empty() && elevated_command.empty() && !state.visible && !state.popup_open && !state.settings_window && !multiline_window &&
                !FindWindowW(kWindowClass, kAdminWindowTitle) &&
                std::none_of(state.jobs.begin(), state.jobs.end(), [](const auto& job) { return job->running.load(); })) {
                update_ready = false;
                const auto target = executable_path();
                const auto pending = target.wstring() + L".update.exe";
                if (launch_process(quote_argument(pending) + L" --apply-update " +
                        std::to_wstring(GetCurrentProcessId()) + L" " + quote_argument(target.wstring()))) {
                    DestroyWindow(state.window); return 0;
                }
                update_status.set("Could not start the updater. Run /updates to retry.");
            }
            if (wparam == kTimerId + 1) { request_update_check(); return 0; }
            if (state.popup_document && state.popup_document->title == "KALWER UPDATES") {
                const auto body = "Running v" + utf8(kKalwerVersion) + "\n\n" + update_status.get();
                if (state.popup_document->body != body) { state.popup_document->body = body; state.render_dirty = true; }
            }
            if(auto reply=app_search.poll()) {
                accept_results(std::move(reply->value));
                if(std::exchange(state.pending_activate,false)) activate_selection(state.pending_elevated);
            }
            if(state.popup_fred&&state.popup_fred->tick())state.render_dirty=true;
            if(state.popup_browser&&state.popup_browser->poll())state.render_dirty=true;
            poll_files();
            poll_icons();
            if (auto reply = download_worker.poll(); reply && state.visible && !state.closing &&
                !state.popup_open && reply->value.endpoint == download_server) {
                const auto& result = reply->value;
                if (!result.available) show_launcher_notice(kalwer::video_download::unavailable);
                else {
                    open_popup({"Video download", ""});
                    auto panel = std::make_shared<kalwer::winfiles::Panel>();
                    panel->owner = state.window;
                    panel->service = "video-download";
                    panel->video_link = result.link;
                    panel->video_server = result.endpoint;
                    panel->close = [] { close_popup(false, false); };
                    state.popup_browser = panel;
                    state.opening = state.closing = false;
                    position_and_resize();
                    if (!result.link.empty()) panel->check_video();
                }
            }
            if (state.icons_deferred) {
                const auto idle = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - state.last_input_at).count();
                if (idle >= 110) {
                    state.icons_deferred = false;
                    state.render_dirty = true;
                }
            }
            if (state.popup_open && state.popup_job &&
                !state.popup_job->running.load() && !state.popup_job->interacted) {
                POINT pointer{};
                bool hovered = false;
                if (GetCursorPos(&pointer) && ScreenToClient(window, &pointer)) {
                    float x = pointer.x / state.render.scale + (detached_popup() ? kLogicalWidth : 0);
                    float y = pointer.y / state.render.scale - (detached_popup() ? 0 : update_banner.offset());
                    hovered = x >= kLogicalWidth + 28 && x <= kExpandedLogicalWidth - 10 &&
                              y >= 44 && y <= (detached_popup() ? 612 : 472);
                }
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - state.popup_job->finished_at).count();
                if (!hovered && elapsed >= state.output_close_ms) {
                    close_popup(false, false);
                    return 0;
                }
            }
            if(multiline_window && (!state.popup_open || state.popup_closing))finish_multiline(false);
            if (state.visible && (state.render_dirty || state.opening)) {render_frame();layout_inline_input();}
            if (state.closing) {
                const float elapsed = std::chrono::duration<float, std::milli>(
                    std::chrono::steady_clock::now() - state.closing_at).count();
                if (elapsed >= kCloseDurationMs) finish_hide_launcher();
            }
            return 0;
        }
        case kCommandChangedMessage: {
            CommandJob* job = find_job(static_cast<std::uint64_t>(wparam));
            if (job && lparam == 1 && job->background) show_job_notification(*job);
            state.render_dirty = true;
            return 0;
        }
        case WM_MOUSEWHEEL:
            if(state.popup_browser){state.popup_browser->wheel(GET_WHEEL_DELTA_WPARAM(wparam));state.render_dirty=true;return 0;}
            if (state.popup_document) {
                if (GET_WHEEL_DELTA_WPARAM(wparam) < 0) state.popup_document_scroll += 3;
                else state.popup_document_scroll -= std::min<size_t>(3, state.popup_document_scroll);
                state.render_dirty = true; return 0;
            }
            move_selection(GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -1 : 1);
            return 0;
        case WM_RBUTTONDOWN: {
            if (state.popup_game && !state.popup_closing) {
                state.popup_game->pointer((GET_X_LPARAM(lparam)/state.render.scale-40)*420/448.,38+(GET_Y_LPARAM(lparam)/state.render.scale-94)*452/506.,3);
                state.render_dirty=true; return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (!state.visible) break;
            const float scale = state.render.scale;
            const float logical_x = GET_X_LPARAM(lparam) / scale + (detached_popup() ? kLogicalWidth : 0);
            const float logical_y = GET_Y_LPARAM(lparam) / scale - (detached_popup() ? 0 : update_banner.offset());
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
            TrackMouseEvent(&tracking);
            if (state.popup_game && !state.popup_closing) {
                state.popup_game->pointer((logical_x-kLogicalWidth-40)*420/448.,38+(logical_y-94)*452/506.,0);
                state.render_dirty=true;
            }
            if(state.popup_browser){auto previous=state.popup_browser->hovered;state.popup_browser->hover(logical_x-kLogicalWidth-40,logical_y-94);if(previous!=state.popup_browser->hovered)state.render_dirty=true;}
            if(state.popup_browser&&browser_drag_pending&&(wparam&MK_LBUTTON)){
                if(std::abs(GET_X_LPARAM(lparam)-browser_drag_origin.x)>GetSystemMetrics(SM_CXDRAG)||std::abs(GET_Y_LPARAM(lparam)-browser_drag_origin.y)>GetSystemMetrics(SM_CYDRAG)){
                    browser_drag_pending=false;
auto p=state.popup_browser;auto path=p->preview?p->selected:p->visible.empty()?std::filesystem::path{}:p->entries[p->visible[p->selection]].path;
                    if(!path.empty()&&std::filesystem::is_regular_file(path))kalwer::winfiles::drag(path);return 0;
                }
            }
            if (state.search_selecting) {
                const DWORD index = search_text_index_at(logical_x, logical_y);
                SendMessageW(state.edit, EM_SETSEL, state.search_selection_anchor, index);
                state.render_dirty = true;
                return 0;
            }
            if (state.popup_selecting) {
                state.popup_selection_end = popup_text_index_at(logical_x, logical_y);
                state.render_dirty = true;
                return 0;
            }
            if (state.popup_open) {
                const PopupButton hover = popup_button_at(logical_x, logical_y);
                if (hover != state.popup_hover) {
                    state.popup_hover = hover;
                    state.render_dirty = true;
                }
            }
            const int row = static_cast<int>((logical_y - results_y() - result_slide()) / kRowPitch);
            if (!state.popup_open && logical_x >= kResultX &&
                logical_x <= kResultX + kResultWidth && logical_y >= results_y() &&
                row >= 0 && row < kSelectableResults) {
                const float list_position =
                    (logical_y - results_y() - result_slide()) / kRowPitch + state.scroll_visual;
                const int index = static_cast<int>(std::floor(list_position));
                const float local_y = (list_position - index) * kRowPitch;
                const bool valid = index >= 0 && index < static_cast<int>(state.results.size()) &&
                          local_y <= kRowHeight;
                if (valid && index != state.selection) {
                    state.selection = index;
                    state.render_dirty = true;
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (state.popup_hover != PopupButton::none) {
                state.popup_hover = PopupButton::none;
                state.render_dirty = true;
            }
            return 0;
        case WM_LBUTTONDBLCLK:
            if(state.popup_browser&&!state.popup_closing&&!state.popup_browser->preview&&!state.popup_browser->review&&GET_Y_LPARAM(lparam)/state.render.scale>=206){state.popup_browser->open_index();state.render_dirty=true;return 0;}break;
        case WM_LBUTTONDOWN: {
            SetFocus(state.edit);
            const float scale = state.render.scale;
            const float logical_x = GET_X_LPARAM(lparam) / scale + (detached_popup() ? kLogicalWidth : 0);
            const float logical_y = GET_Y_LPARAM(lparam) / scale - (detached_popup() ? 0 : update_banner.offset());
            if(state.popup_browser&&!state.popup_closing&&logical_y>=94){
                auto p=state.popup_browser;p->click(logical_x-kLogicalWidth-40,logical_y-94,false);browser_drag_origin={GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};browser_drag_pending=!p->review&&logical_y>=206;if(p->pressed>=0)SetCapture(window);state.render_dirty=true;return 0;
            }
            if (state.popup_game && !state.popup_closing && logical_y>=94) {
                state.popup_game->pointer((logical_x-kLogicalWidth-40)*420/448.,38+(logical_y-94)*452/506.,1);
                state.render_dirty=true; return 0;
            }
            if (state.popup_open) {
                if (state.popup_job) state.popup_job->interacted = true;
                state.popup_pressed = popup_button_at(logical_x, logical_y);
                if (state.popup_pressed != PopupButton::none) {
                    SetCapture(window);
                    state.render_dirty = true;
                } else if (logical_x >= kLogicalWidth + 40.0f &&
                           logical_x <= kExpandedLogicalWidth - 22.0f &&
                           logical_y >= 94.0f && logical_y <= 460.0f) {
                    state.popup_selection_anchor = popup_text_index_at(
                        logical_x, logical_y);
                    state.popup_selection_end = state.popup_selection_anchor;
                    state.popup_selecting = true;
                    SetCapture(window);
                    state.render_dirty = true;
                }
                return 0;
            }
            if (logical_x >= 67.0f && logical_x <= 615.0f &&
                logical_y >= 28.0f && logical_y <= 63.0f) {
                SetFocus(state.edit);
                const DWORD index = search_text_index_at(logical_x, logical_y);
                state.search_selection_anchor = index;
                state.search_selecting = true;
                SendMessageW(state.edit, EM_SETSEL, index, index);
                SetCapture(window);
                state.render_dirty = true;
                return 0;
            }
            const int row = static_cast<int>((logical_y - results_y() - result_slide()) / kRowPitch);
            if (logical_x >= kResultX && logical_x <= kResultX + kResultWidth &&
                logical_y >= results_y() && row >= 0 && row < kSelectableResults) {
                const float list_position =
                    (logical_y - results_y() - result_slide()) / kRowPitch + state.scroll_visual;
                const int index = static_cast<int>(std::floor(list_position));
                const float local_y = (list_position - index) * kRowPitch;
                if (index >= 0 && index < static_cast<int>(state.results.size()) &&
                           local_y <= kRowHeight) {
                    state.selection = index;
                    activate_selection();
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            browser_drag_pending=false;
            if(state.popup_browser&&state.popup_browser->pressed>=0){auto p=state.popup_browser;ReleaseCapture();p->release(GET_X_LPARAM(lparam)/state.render.scale-40,GET_Y_LPARAM(lparam)/state.render.scale-94);state.render_dirty=true;return 0;}
            if (state.search_selecting || state.popup_selecting) {
                state.search_selecting = false;
                state.popup_selecting = false;
                ReleaseCapture();
                state.render_dirty = true;
                return 0;
            }
            if (state.popup_pressed != PopupButton::none) {
                const float scale = state.render.scale;
                const float logical_x = GET_X_LPARAM(lparam) / scale + (detached_popup() ? kLogicalWidth : 0);
                const float logical_y = GET_Y_LPARAM(lparam) / scale - (detached_popup() ? 0 : update_banner.offset());
                const PopupButton pressed = state.popup_pressed;
                const PopupButton released = popup_button_at(logical_x, logical_y);
                state.popup_pressed = PopupButton::none;
                ReleaseCapture();
                state.render_dirty = true;
                if (pressed == released) {
                    if (pressed == PopupButton::copy) {if(state.popup_browser)state.popup_browser->copy_selected();else copy_job_output();}
                    else if (pressed == PopupButton::background) close_popup(true, false);
                    else if (pressed == PopupButton::close) {if(state.popup_browser&&(state.popup_browser->preview||state.popup_browser->review||state.popup_browser->choosing))state.popup_browser->back();else close_popup(false,true);}
                }
                return 0;
            }
            return 0;
        }
        case WM_SETFOCUS:
            SetFocus(state.edit);
            return 0;
        case WM_KEYDOWN:
            // Escape still closes if Windows temporarily focuses the parent.
            if (wparam == VK_ESCAPE) {
                if(state.popup_browser)state.popup_browser->keydown(VK_ESCAPE,false);else if (state.popup_open) close_popup(false, true);
                else hide_launcher();
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if(state.popup_browser)state.render_dirty=true;
            if(state.popup_browser&&LOWORD(wparam)==WA_INACTIVE){if(state.popup_browser->video)state.popup_browser->video->pause();if(state.popup_browser->animation)state.popup_browser->animation->data->paused=true;}
            if(state.popup_fred)state.popup_fred->focus(LOWORD(wparam)!=WA_INACTIVE&&!state.popup_closing);
            if (state.popup_game) {
                state.popup_game->focus(LOWORD(wparam) != WA_INACTIVE && !state.popup_closing);
                state.game_last=std::chrono::steady_clock::now(); state.render_dirty=true;
            }
            if (LOWORD(wparam) != WA_INACTIVE) SetFocus(multiline_edit?multiline_edit:state.edit);
            if (LOWORD(wparam) == WA_INACTIVE && state.visible && !state.popup_open &&
                (!startup_prompt_window || reinterpret_cast<HWND>(lparam) != startup_prompt_window) &&
                !running_under_wine()) {
                hide_launcher();
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(window, &paint);
            EndPaint(window, &paint);
            if (state.visible) render_frame();
            return 0;
        }
        case WM_DESTROY:
            cancel_delayed_input();
            if (launcher_notice_window) DestroyWindow(launcher_notice_window);
            if(state.popup_browser)state.popup_browser->shutdown();
            if(state.popup_fred)state.popup_fred->focus(false);
            if(multiline_window) DestroyWindow(multiline_window);
            if(state.settings_window) DestroyWindow(state.settings_window);
            if (state.hotkey_registered) UnregisterHotKey(window, kHotkeyId);
            cleanup_jobs();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argument_count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
    if (arguments && argument_count == 3 && std::wcscmp(arguments[1], L"--admin-command") == 0)
        elevated_command = arguments[2];
    if(arguments&&argument_count>18&&std::wcscmp(arguments[1],L"--share")==0){LocalFree(arguments);MessageBoxW(nullptr,L"Choose at most 16 files.",L"Kalwer",MB_OK|MB_ICONINFORMATION);return 1;}
    if(arguments&&argument_count>2&&std::wcscmp(arguments[1],L"--share")==0){for(int i=2;i<argument_count&&startup_shared_files.size()<16;i++){std::error_code ec;std::filesystem::path path=arguments[i];if(std::filesystem::is_regular_file(path,ec))startup_shared_files.push_back(path);}}
    if (arguments) LocalFree(arguments);
    if (elevated_command.empty() && handle_update_bootstrap()) return 0;
    if (FAILED(OleInitialize(nullptr))) return 1;
    state.instance = instance;
    if (elevated_command.empty()) state.mutex = CreateMutexW(nullptr, FALSE, L"Local\\KalwerWindowsResident-v1");
    if (state.mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if(!startup_shared_files.empty()){auto window=FindWindowW(kWindowClass,kWindowTitle);kalwer::winservices::Json rows=kalwer::winservices::Json::array();for(auto&path:startup_shared_files)rows.push_back(utf8(path.wstring()));auto body=rows.dump();COPYDATASTRUCT data{0x4b534852,DWORD(body.size()),body.data()};DWORD_PTR reply=0;if(window)SendMessageTimeoutW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),SMTO_ABORTIFHUNG,3000,&reply);CloseHandle(state.mutex);CoUninitialize();return reply?0:1;}

        if (HWND existing = FindWindowW(kWindowClass, kWindowTitle)) {
            PostMessageW(existing, kToggleMessage, 0, 0);
        }
        CloseHandle(state.mutex);
        CoUninitialize();
        return 0;
    }

    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    window_class.hIconSm = static_cast<HICON>(LoadImageW(
        instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&window_class)) return 1;

    state.window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        kWindowClass, elevated_command.empty() ? kWindowTitle : kAdminWindowTitle, WS_POPUP, 0, 0, kLogicalWidth, kLogicalHeight,
        nullptr, nullptr, instance, nullptr);
    if (!state.window) return 1;
    if (!elevated_command.empty()) {
        // The unelevated resident may request closure only, never input or execution.
        ChangeWindowMessageFilterEx(state.window, kCloseAdminPopupMessage, MSGFLT_ALLOW, nullptr);
    }
    const int corner_preference = 1;
    DwmSetWindowAttribute(state.window, 33, &corner_preference, sizeof(corner_preference));

    load_settings();
    HRESULT result = create_device_independent_resources();
    if (SUCCEEDED(result)) result = create_graphics_device();
    if (FAILED(result)) {
        fail_message(L"Could not initialize the Direct3D 11 renderer.", result);
        DestroyWindow(state.window);
        CoUninitialize();
        return 1;
    }
    load_favorites();
    kalwer::live_backdrop.start();
    if (!elevated_command.empty()) {
        SetTimer(state.window, kTimerId, 16, nullptr);
        show_launcher();
        SetWindowTextW(state.edit, (L"ADMIN > " + elevated_command).c_str());
        start_command_popup(elevated_command);
        state.suppress_popup_launch_char = false;
        if (!state.popup_job) {
            fail_message(L"Could not create the elevated terminal.");
            DestroyWindow(state.window);
        }
    } else {
    load_apps();
    update_results();
    state.hotkey_registered = RegisterHotKey(state.window, kHotkeyId,
                                              MOD_ALT | MOD_NOREPEAT, VK_SPACE);
    if (!state.hotkey_registered) {
        fail_message(L"Alt+Space is already owned by another application.\n"
                     L"Kalwer can still be toggled by launching it again.");
    }
    SetTimer(state.window, kTimerId, 16, nullptr);
    update_banner.load(local_data_directory() / L"update-banner", utf8(kKalwerVersion), updated_on_launch);
    update_status.set("Running Kalwer v" + utf8(kKalwerVersion) + ". Checking for updates…");
    if (update_failed_on_launch) update_status.set("The automatic update could not be installed. The previous version is still running.");
    request_update_check();
    SetTimer(state.window, kTimerId + 1, 3600000, nullptr);
    }

    if(elevated_command.empty())install_send_to();
    if(!startup_shared_files.empty())show_shared_files(startup_shared_files);
    else if (elevated_command.empty() && !startup_answered && !autostart_enabled()) show_launcher();
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if(startup_prompt_window && IsDialogMessageW(startup_prompt_window,&message)) continue;
        if(state.settings_window && IsDialogMessageW(state.settings_window,&message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    app_search.stop();
    icon_worker.stop();
    if (state.mutex) CloseHandle(state.mutex);
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
