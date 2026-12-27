#include "service_popup_gtk.hpp"
#include "download_popup_gtk.hpp"
#include "file_browser_gtk.hpp"
#include "release_selection.hpp"
#include "multiline_gtk.hpp"
#include "popup_placement.hpp"
#include "dither_press.hpp"
#include "passive_koins.hpp"
#include "calculator_format.hpp"
#include "native_results.hpp"
#include "system_file_index.hpp"
#include "launcher_commands.hpp"
#include "update_status.hpp"
#include "games_gtk.hpp"
#include "categories_gtk.hpp"
#include "bluetooth_gtk.hpp"
#include "fred_gtk.hpp"
#include <optional>
#include <gtk/gtk.h>
#include "elevation_linux.hpp"
#include <glib/gstdio.h>
#ifdef KALWER_HAVE_IDLE_NOTIFY
#include <gdk/gdkwayland.h>
#include <glib-unix.h>
#include "protocols/ext-idle-notify-client.h"
#endif
#include <gio/gunixsocketaddress.h>
#include <json-glib/json-glib.h>
#include "notes_client.hpp"
#include <pango/pangocairo.h>
#include <epoxy/gl.h>
#include <vte/vte.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "delaypress_input.hpp"

extern "C" {
extern const unsigned char _binary_build_koom_kalwer_koom_start[],_binary_build_koom_kalwer_koom_end[];
}
namespace {

void theme_source_rgba(cairo_t* cr,double r,double g,double b,double a) {
    unsigned c=kalwer::appearance.tint((unsigned(r*255)<<16)|(unsigned(g*255)<<8)|unsigned(b*255));
    cairo_set_source_rgba(cr,((c>>16)&255)/255.,((c>>8)&255)/255.,(c&255)/255.,a);
}

struct SignalPaint {
    cairo_t* cr;
    void source(unsigned color, float opacity = 1) const {
        cairo_set_source_rgba(cr, (color >> 16) / 255., ((color >> 8) & 255) / 255.,
                              (color & 255) / 255., opacity);
    }
    void operator()(float x, float y, float w, float h, unsigned color, float opacity = 1) const {
        source(color, opacity);
        cairo_rectangle(cr, x, y, w, h);
        cairo_fill(cr);
    }
};

// Printed keys use the same local coordinates at every scroll offset.
void press_key(cairo_t* cr, double x, double y, double w, double h, bool mast, bool ghost=false) {
    cairo_save(cr);
    cairo_translate(cr,x,y);
    cairo_move_to(cr,0,0); cairo_line_to(cr,w-12,0); cairo_line_to(cr,w,12);
    cairo_line_to(cr,w,h); cairo_line_to(cr,12,h); cairo_line_to(cr,0,h-12);
    cairo_close_path(cr);
    SignalPaint paint{cr};
    paint.source(0x092c1a, ghost ? .1f : 1.f);
    cairo_fill_preserve(cr);
    paint.source(mast ? 0x86ee76 : 0x216c41);
    cairo_set_line_width(cr,1);
    cairo_stroke_preserve(cr);
    cairo_clip(cr);
    constexpr int order[]={0,4,2,6,1,5,3,7};
    const int width=mast ? 208 : 106;
    const int height=mast ? 14 : int(h);
    paint.source(mast ? 0x86ee76 : 0x216c41);
    for(int j=0;j<height;++j) for(int i=0;i<width;++i) {
        const int density=(mast ? 6 : 4)*i/width;
        if(order[(i+j)%8]<density) cairo_rectangle(cr,w-width+i,j,1,1);
    }
    cairo_fill(cr);
    if(mast) {
        for(int i=0;i<3;i++) {
            double a=8+i*9;
            cairo_move_to(cr,a,43); cairo_line_to(cr,a+10,21);
            cairo_line_to(cr,a+17,21); cairo_line_to(cr,a+7,43);
            cairo_close_path(cr);
        }
        cairo_fill(cr);
        paint(22,h-2,128,2,0x86ee76);
    } else {
        paint(w-39,14,34,30,0x031c10);
        paint(0,0,3,15,0x216c41);
    }
    cairo_restore(cr);
}

constexpr int kWindowWidth = 650;
constexpr int kWindowHeight = 632;
constexpr double kBarOutline = 2.0;
constexpr double kSearchX = 15.0;
constexpr double kSearchY = 12.0;
constexpr double kSearchWidth = 620.0;
double input_extra_height = 0;
double search_height() { return 66.0+input_extra_height; }
double results_y() { return 88.0+input_extra_height; }
constexpr double kResultX = 25.0;
constexpr double kResultWidth = 600.0;
constexpr double kRowHeight = 58.0;
constexpr double kRowPitch = 66.0;
constexpr int kVisibleResults = 8;
constexpr int kSelectableResults = 5;
constexpr int kQueryLimit = 512;
constexpr int kOutputWidth = 320;
constexpr int kOutputHeight = 378;
#ifdef KALWER_LOCAL_BUILD
constexpr const char* kKalwerVersion = "0.13.18+local.1";
#else
constexpr const char* kKalwerVersion = "0.13.18";
#endif
constexpr const char* kLatestReleaseUrl =
    "https://github.com/aridlin/kalwer/releases/latest";

struct Result {
    std::string identifier;
    std::string text;
    std::string subtext;
    std::string icon;
    std::string character_preview;
    std::string provider;
    std::string action;
    std::string favorite_action;
    bool pinned = false;
    int source_rank = 0;
    std::string fuzzy_field;
    std::vector<int> fuzzy_positions;
};

struct QueryContext {
    guint serial = 0;
    bool default_query = false;
};

struct CommandJob {
    std::string session;
    std::string command;
    std::string status_path;
    std::string background_path;
    bool background = false;
};

struct State {
    GtkApplication* app = nullptr;
    GtkWidget* window = nullptr;
    GtkWidget* overlay = nullptr;
    GtkWidget* canvas = nullptr;
    GtkWidget* entry = nullptr;
    GtkWidget* inline_scroll = nullptr;
    GtkWidget* inline_view = nullptr;
    bool syncing_input = false;
    GtkIconTheme* icon_theme = nullptr;
    std::vector<Result> results;
    std::vector<Result> default_results;
    std::vector<std::string> favorite_keys;
    std::unordered_map<std::string, GdkPixbuf*> icons;
    int selection = 0;
    int scroll_offset = 0;
    double selection_visual = 0.0;
    double scroll_visual = 0.0;
    double scroll_accumulator = 0.0;
    bool resident = false;
    bool held = false;
    bool opening = false;
    bool closing = false;
    double reveal_visual = 1.0;
    gint64 opened_us = 0;
    gint64 closing_us = 0;
    gint64 animation_last_us = 0;
    guint animation_source = 0;
    guint query_delay_source = 0;
    guint query_serial = 0;
    GSubprocess* query_process = nullptr;
    bool query_pending = false;
    bool query_failed = false;
    std::vector<std::string> completion_candidates;
    std::string completion_source;
    int completion_index = -1;
    int completion_start = 0;
    int completion_end = 0;
    bool applying_completion = false;
    cairo_surface_t* finished_surface = nullptr;
    int surface_scale = 0;
    GLuint gl_program = 0;
    GLuint gl_texture = 0;
    kalwer::GpuDither dither;
    GLuint gl_vertex_array = 0;
    int gl_texture_width = 0;
    int gl_texture_height = 0;
    bool texture_dirty = true;
    GtkWidget* output_window = nullptr;
    GtkWidget* output_canvas = nullptr;
    GtkWidget* output_content = nullptr;
    GtkWidget* output_terminal = nullptr;
    GtkWidget* output_text = nullptr;
    GtkWidget* output_game = nullptr;
    GtkWidget* output_fred = nullptr;
    bool output_updates = false;
    bool output_files = false;
    GtkWidget* output_status = nullptr;
    guint output_animation_source = 0;
    guint output_close_source = 0;
    gint64 output_opened_us = 0;
    bool output_closing = false;
    double output_close_origin = 0;
    gint64 output_closed_us = 0;
    cairo_surface_t* output_snapshot = nullptr;
    GtkAllocation output_snapshot_bounds{};
    bool output_interacted = false;
    bool output_hovered = false;
    bool output_finished = false;
    int output_exit_status = 0;
    guint output_status_source = 0;
    std::string output_session;
    std::string output_command;
    bool output_keep_session = false;
    guint command_serial = 0;
    std::vector<CommandJob> jobs;
    gint64 hidden_us = 0;
    bool hide_on_blur = false, notice_wide = false;
    std::string download_server = kalwer::video_download::default_server;
    bool download_checking = false;
    bool startup_answered = false;
    GtkWidget* settings_startup = nullptr;
    GtkWidget* settings_updates = nullptr;
    guint blur_source = 0;
    double notice_outline = kBarOutline;
    std::string notice_icon = "timer";
    GtkWidget *settings_blur=nullptr, *settings_notice_wide=nullptr, *settings_outline=nullptr, *settings_notice_icon=nullptr;
    double prompt_retention_ms = 3000.0;
    double popup_line_ms = 220.0;
    double popup_expand_ms = 390.0;
    double output_close_ms = 2000.0;
    GtkWidget* settings_window = nullptr;
    GtkWidget* settings_prompt_retention = nullptr;
    GtkWidget* settings_popup_line = nullptr;
    GtkWidget* settings_popup_expand = nullptr;
    GtkWidget* settings_output_close = nullptr;
    GtkWidget *settings_popup_dither=nullptr,*settings_bw=nullptr,*settings_keep_halftone=nullptr,*settings_popup_halftone=nullptr;
    GtkWidget *settings_dither=nullptr,*settings_theme=nullptr,*settings_opacity=nullptr,*settings_dither_scale=nullptr;
};

State state;
namespace availability { bool enabled(); }
std::string suggested_completion();
kalwer_files::Index file_index;
unsigned long long file_request = 0, file_revision = 0;
std::string file_status = "Indexing files…";

std::string suggested_completion() {
    if (!state.entry) return {};
    const std::string input = gtk_entry_get_text(GTK_ENTRY(state.entry));
    if (input.empty()) return {};
    if (input.front() == '/') {
        auto commands = kalwer::matching_commands(input,availability::enabled());
        if (!commands.empty()) {
            const auto selected = std::clamp(state.selection, 0, static_cast<int>(commands.size()) - 1);
            return std::string(commands[selected]->name);
        }
    }
    if (state.selection >= 0 && state.selection < static_cast<int>(state.results.size())) {
        const auto& r = state.results[state.selection];
        const std::string candidate = input.front() == ':' ? ":" + (input.find('/') != std::string::npos ? r.identifier : r.text) : r.text;
        if (kalwer_files::fold(candidate).starts_with(kalwer_files::fold(input))) return candidate;
    }
    return {};
}

double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

double ease_out_cubic_cpu(double value) {
    const double inverse = 1.0 - clamp01(value);
    return 1.0 - inverse * inverse * inverse;
}

std::string trim_copy(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

bool version_is_newer(const std::string& candidate, const std::string& current) {
    return kalwer::updates::newer(candidate,current);
}

bool run_capture(gchar* const argv[], std::string& output) {
    gchar* standard_output = nullptr;
    gchar* standard_error = nullptr;
    gint status = 0;
    GError* error = nullptr;
    const gboolean launched = g_spawn_sync(
        nullptr, const_cast<gchar**>(argv), nullptr, G_SPAWN_SEARCH_PATH,
        nullptr, nullptr, &standard_output, &standard_error, &status, &error);
    const bool okay = launched && g_spawn_check_wait_status(status, nullptr);
    if (okay && standard_output) output = standard_output;
    g_free(standard_output);
    g_free(standard_error);
    if (error) g_error_free(error);
    return okay;
}

std::string autostart_path() {
    return std::string(g_get_user_config_dir()) + "/autostart/kalwer.desktop";
}

bool systemd_autostart_enabled() {
    if (!std::getenv("XDG_RUNTIME_DIR")) return false;
    gchar* argv[] = {const_cast<gchar*>("systemctl"), const_cast<gchar*>("--user"),
        const_cast<gchar*>("--quiet"), const_cast<gchar*>("is-enabled"),
        const_cast<gchar*>("kalwer.service"), nullptr};
    std::string output;
    return run_capture(argv, output);
}

bool set_launcher_autostart(bool enabled) {
    const auto path = autostart_path();
    if (!enabled) return g_unlink(path.c_str()) == 0 || errno == ENOENT;
    gchar* executable = g_file_read_link("/proc/self/exe", nullptr);
    if (!executable) return false;
    std::string exec = "\"";
    for (const char* character = executable; *character; ++character) {
        if (std::string_view("\\\"$`").find(*character) != std::string_view::npos) exec += '\\';
        if (*character == '%') exec += '%';
        exec += *character;
    }
    exec += "\" --daemon";
    g_free(executable);
    gchar* parent = g_path_get_dirname(path.c_str());
    const bool ready = g_mkdir_with_parents(parent, 0700) == 0;
    g_free(parent);
    if (!ready) return false;
    auto* entry = g_key_file_new();
    g_key_file_set_string(entry, "Desktop Entry", "Type", "Application");
    g_key_file_set_string(entry, "Desktop Entry", "Name", "Kalwer");
    g_key_file_set_string(entry, "Desktop Entry", "Exec", exec.c_str());
    const bool saved = g_key_file_save_to_file(entry, path.c_str(), nullptr);
    g_key_file_unref(entry);
    return saved;
}

kalwer::UpdateStatus update_status;

kalwer::UpdateBanner update_banner;
std::atomic<bool> update_ready{false};
std::atomic<bool> automatic_updates{true};
std::string update_restart_path;
void announce_update(const std::string& message) { update_status.set(message); }

void check_for_update(bool include_prereleases=false) {
    std::string comparison_version=kKalwerVersion;
    gchar* installed = nullptr;
    const std::string marker_path = std::string(g_get_user_state_dir()) + "/kalwer/update-installed";
    if (g_file_get_contents(marker_path.c_str(), &installed, nullptr, nullptr)) {
        const std::string version = installed; g_free(installed);
        if (version_is_newer(version, kKalwerVersion)) {
            update_status.set("Kalwer v" + version + " is installed. It will apply automatically when commands finish and Kalwer is hidden.");
            update_ready = true;
            if(!include_prereleases)return;
            comparison_version=version;
        }
    }
    gchar* curl = g_find_program_in_path("curl");
    if (!curl) { update_status.set("Automatic updates unavailable: curl is missing."); return; }
    GError* path_error = nullptr;
    gchar* executable_raw = g_file_read_link("/proc/self/exe", &path_error);
    if (!executable_raw) {
        if (path_error) g_error_free(path_error);
        g_free(curl);
        return;
    }
    const std::string executable = update_restart_path.empty()?executable_raw:update_restart_path;
    gchar* directory = g_path_get_dirname(executable_raw);
    const bool writable = directory && g_access(directory, W_OK) == 0;
    g_free(directory);
    g_free(executable_raw);
    if (!writable) {
        update_status.set("This installation is not writable. Update Kalwer through your package manager.");
        g_free(curl);
        return;
    }

    std::string version;
    bool prerelease=false;
    if(include_prereleases){
        std::string json;
        gchar* argv[]={curl,const_cast<gchar*>("--fail"),const_cast<gchar*>("--silent"),const_cast<gchar*>("--show-error"),const_cast<gchar*>("--location"),const_cast<gchar*>("--connect-timeout"),const_cast<gchar*>("4"),const_cast<gchar*>("--max-time"),const_cast<gchar*>("15"),const_cast<gchar*>("--user-agent"),const_cast<gchar*>("Kalwer"),const_cast<gchar*>("https://api.github.com/repos/aridlin/kalwer/releases?per_page=100"),nullptr};
        if(!run_capture(argv,json)){announce_update("Could not check GitHub releases, including prereleases. Run /updates to retry.");g_free(curl);return;}
        auto releases=kalwer::updates::Reader(json).read();
        if(!releases){update_status.set("GitHub returned an invalid release list. Run /updates to retry.");g_free(curl);return;}
        auto selected=kalwer::updates::select(*releases,comparison_version,"kalwer-linux-x86_64",true);
        if(!selected){update_status.set(std::string("Kalwer v")+comparison_version+(comparison_version==kKalwerVersion?" is up to date, including available prereleases.":" is ready to apply; no newer prerelease is available."));g_free(curl);return;}
        version=selected->tag.substr(1);prerelease=selected->prerelease;
    }else{
    std::string effective_url;
    gchar* check_argv[] = {
        curl,
        const_cast<gchar*>("--fail"),
        const_cast<gchar*>("--silent"),
        const_cast<gchar*>("--show-error"),
        const_cast<gchar*>("--location"),
        const_cast<gchar*>("--connect-timeout"),
        const_cast<gchar*>("4"),
        const_cast<gchar*>("--max-time"),
        const_cast<gchar*>("15"),
        const_cast<gchar*>("--output"),
        const_cast<gchar*>("/dev/null"),
        const_cast<gchar*>("--write-out"),
        const_cast<gchar*>("%{url_effective}"),
        const_cast<gchar*>(kLatestReleaseUrl),
        nullptr,
    };
    if (!run_capture(check_argv, effective_url)) {
        announce_update("Could not check GitHub for updates. Your current version is unchanged.");
        g_free(curl);
        return;
    }
    effective_url = trim_copy(effective_url);
    const std::string marker = "/tag/v";
    const std::size_t marker_at = effective_url.rfind(marker);
    if (marker_at == std::string::npos) {
        update_status.set("GitHub returned an unrecognized release URL. Run /updates to retry.");
        g_free(curl);
        return;
    }
    version = effective_url.substr(marker_at + marker.size());
    if (!version_is_newer(version, kKalwerVersion)) {
        update_status.set(std::string("Kalwer v") + kKalwerVersion + " is up to date.");
        g_free(curl);
        return;
    }

    }
    announce_update("Kalwer v" + version + (prerelease?" prerelease is available. Downloading and verifying the update…":" is available. Downloading and verifying the update…"));
    kalwer::UpdateAttempt attempt(announce_update);
    const std::string download =
        "https://github.com/aridlin/kalwer/releases/download/v" + version +
        "/kalwer-linux-x86_64";
    const std::string checksum_url = download + ".sha256";
    std::string checksum_text;
    gchar* checksum_argv[] = {
        curl,
        const_cast<gchar*>("--fail"),
        const_cast<gchar*>("--silent"),
        const_cast<gchar*>("--show-error"),
        const_cast<gchar*>("--location"),
        const_cast<gchar*>("--connect-timeout"),
        const_cast<gchar*>("4"),
        const_cast<gchar*>("--max-time"),
        const_cast<gchar*>("15"),
        const_cast<gchar*>("--max-filesize"),
        const_cast<gchar*>("4096"),
        const_cast<gchar*>(checksum_url.c_str()),
        nullptr,
    };
    if (!run_capture(checksum_argv, checksum_text)) {
        g_free(curl);
        return;
    }
    checksum_text = trim_copy(checksum_text);
    const std::size_t separator = checksum_text.find_first_of(" \t\r\n");
    std::string expected_checksum = checksum_text.substr(0, separator);
    std::transform(expected_checksum.begin(), expected_checksum.end(),
                   expected_checksum.begin(), [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    if (expected_checksum.size() != 64 ||
        !std::all_of(expected_checksum.begin(), expected_checksum.end(), [](char character) {
            return std::isxdigit(static_cast<unsigned char>(character));
        })) {
        g_free(curl);
        return;
    }
    const std::string temporary = executable + ".update";
    gchar* download_argv[] = {
        curl,
        const_cast<gchar*>("--fail"),
        const_cast<gchar*>("--silent"),
        const_cast<gchar*>("--show-error"),
        const_cast<gchar*>("--location"),
        const_cast<gchar*>("--connect-timeout"),
        const_cast<gchar*>("4"),
        const_cast<gchar*>("--max-time"),
        const_cast<gchar*>("120"),
        const_cast<gchar*>("--max-filesize"),
        const_cast<gchar*>("67108864"),
        const_cast<gchar*>("--output"),
        const_cast<gchar*>(temporary.c_str()),
        const_cast<gchar*>(download.c_str()),
        nullptr,
    };
    std::string ignored;
    if (!run_capture(download_argv, ignored)) {
        g_unlink(temporary.c_str());
        g_free(curl);
        return;
    }
    gchar* bytes = nullptr;
    gsize length = 0;
    const bool read = g_file_get_contents(temporary.c_str(), &bytes, &length, nullptr);
    gchar* actual_checksum = read ? g_compute_checksum_for_data(
        G_CHECKSUM_SHA256, reinterpret_cast<const guchar*>(bytes), length) : nullptr;
    const bool checksum_matches = actual_checksum && expected_checksum == actual_checksum;
    const bool is_elf = read &&
                        length > 20 && static_cast<unsigned char>(bytes[0]) == 0x7f &&
                        bytes[1] == 'E' && bytes[2] == 'L' && bytes[3] == 'F' &&
                        static_cast<unsigned char>(bytes[18]) == 0x3e && bytes[19] == 0;
    g_free(actual_checksum);
    g_free(bytes);
    if (!include_prereleases && !automatic_updates.load()) {
        g_unlink(temporary.c_str());
        attempt.complete("Automatic updates are off. Run /updates to check manually.");
        g_free(curl);
        return;
    }
    if (!checksum_matches || !is_elf || g_chmod(temporary.c_str(), 0755) != 0 ||
        g_rename(temporary.c_str(), executable.c_str()) != 0) {
        g_unlink(temporary.c_str());
    } else {
        const std::string marker = std::string(g_get_user_state_dir()) + "/kalwer/update-installed";
        gchar* parent = g_path_get_dirname(marker.c_str());
        g_mkdir_with_parents(parent, 0700); g_free(parent);
        g_file_set_contents(marker.c_str(), version.c_str(), -1, nullptr);
        attempt.complete("Kalwer v" + version + " is installed. It will apply automatically when commands finish and Kalwer is hidden.");
        update_ready = true;
    }
    g_free(curl);
}

std::atomic<bool> manual_update_requested{false};
void request_update_check(bool include_prereleases=false) {
    if (!include_prereleases && !automatic_updates.load()) {
        update_status.set("Automatic updates are off. Run /updates to check manually.");
        return;
    }
#ifdef KALWER_LOCAL_BUILD
    // Published releases may omit local features. Never replace this build silently.
    update_status.set("Local build with unpublished changes. Automatic replacement is paused. Install a published release manually after review.");
    return;
#endif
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

void start_update_check() {
    gchar* executable = g_file_read_link("/proc/self/exe", nullptr);
    if (executable) { update_restart_path = executable; g_free(executable); }
    const std::string deleted_suffix = " (deleted)";
    if (update_restart_path.ends_with(deleted_suffix)) update_restart_path.resize(update_restart_path.size() - deleted_suffix.size());
    update_status.set(std::string("Running Kalwer v") + kKalwerVersion + ". Checking for updates…");
    const std::string marker = std::string(g_get_user_state_dir()) + "/kalwer/update-installed";
    gchar* installed = nullptr;
    bool updated = false;
    if (g_file_get_contents(marker.c_str(), &installed, nullptr, nullptr)) {
        updated = std::string(installed) == kKalwerVersion;
        if (updated) g_unlink(marker.c_str());
        g_free(installed);
    }
    update_banner.load(std::filesystem::path(g_get_user_state_dir()) / "kalwer/update-banner", kKalwerVersion, updated);
    request_update_check();
}

std::string ascii_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::string favorite_key(const Result& result) {
    return result.provider + "\n" + result.identifier;
}

void load_favorites() {
    gchar* path = g_build_filename(g_get_user_config_dir(), "kalwer", "favorites-v1", nullptr);
    gchar* contents = nullptr;
    gsize length = 0;
    if (g_file_get_contents(path, &contents, &length, nullptr)) {
        gchar** lines = g_strsplit(contents, "\n", -1);
        for (gchar** line = lines; *line; ++line) {
            if (!**line) continue;
            gsize decoded_length = 0;
            guchar* decoded = g_base64_decode(*line, &decoded_length);
            if (decoded && decoded_length > 0) {
                std::string key(reinterpret_cast<char*>(decoded), decoded_length);
                if (std::find(state.favorite_keys.begin(), state.favorite_keys.end(), key) ==
                    state.favorite_keys.end()) {
                    state.favorite_keys.push_back(std::move(key));
                }
            }
            g_free(decoded);
        }
        g_strfreev(lines);
    }
    g_free(contents);
    g_free(path);
}

void save_favorites() {
    gchar* directory = g_build_filename(g_get_user_config_dir(), "kalwer", nullptr);
    if (g_mkdir_with_parents(directory, 0700) != 0) {
        g_free(directory);
        return;
    }
    gchar* path = g_build_filename(directory, "favorites-v1", nullptr);
    std::string contents;
    for (const std::string& key : state.favorite_keys) {
        gchar* encoded = g_base64_encode(
            reinterpret_cast<const guchar*>(key.data()), key.size());
        contents.append(encoded).push_back('\n');
        g_free(encoded);
    }
    if (g_file_set_contents(path, contents.data(), contents.size(), nullptr)) {
        g_chmod(path, 0600);
    }
    g_free(path);
    g_free(directory);
}

double bounded_setting(GKeyFile* file, const char* key, double fallback,
                       double minimum, double maximum) {
    GError* error = nullptr;
    const double value = g_key_file_get_double(file, "timing", key, &error);
    if (error) {
        g_error_free(error);
        return fallback;
    }
    return std::clamp(value, minimum, maximum);
}

void load_settings() {
    kalwer::game_assets::hash=[](const std::vector<unsigned char>& bytes){
        auto* digest=g_compute_checksum_for_data(G_CHECKSUM_SHA256,bytes.data(),bytes.size());
        std::string result=digest?digest:"";g_free(digest);return result;
    };
    kalwer::game_assets::download=[](const std::string& url,const std::filesystem::path& target){
        gchar* curl=g_find_program_in_path("curl");if(!curl)return false;
        std::string path=target.string(),ignored;
        std::vector<std::string> arguments={curl,"--fail","--silent","--show-error","--location","--proto","=https","--proto-redir","=https","--connect-timeout","10","--max-time","180","--max-filesize","67108864","--output",path,url};
        std::vector<gchar*> argv;for(auto& arg:arguments)argv.push_back(arg.data());argv.push_back(nullptr);
        bool result=run_capture(argv.data(),ignored);g_free(curl);return result;
    };
    kalwer::appearance.directory=std::filesystem::path(g_get_user_config_dir())/"kalwer";
    kalwer::appearance.load();
    kalwer::koom::install_bundle=[](const std::filesystem::path& dir){
        std::filesystem::create_directories(dir);
        if(!kalwer::game_assets::ensure(dir,kalwer::game_assets::freedoom) || !kalwer::game_assets::ensure(dir,kalwer::game_assets::soundfont))return false;
        auto runtime=dir/"kalwer-koom";
        if(!kalwer::koom::write_bundle_file(runtime,_binary_build_koom_kalwer_koom_start,_binary_build_koom_kalwer_koom_end-_binary_build_koom_kalwer_koom_start))return false;
        std::filesystem::permissions(runtime,std::filesystem::perms::owner_read|std::filesystem::perms::owner_write|std::filesystem::perms::owner_exec);
        return true;
    };
    kalwer::wallet.path=std::filesystem::path(g_get_user_state_dir())/"kalwer"/"koins-v1";
    kalwer::wallet.load();
    gchar* path = g_build_filename(g_get_user_config_dir(), "kalwer", "settings-v1.ini",
                                   nullptr);
    GKeyFile* file = g_key_file_new();
    if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, nullptr)) {
        if (auto* server = g_key_file_get_string(file, "downloads", "server", nullptr)) {
            state.download_server = kalwer::video_download::endpoint(server).value_or(kalwer::video_download::default_server);
            g_free(server);
        }
        if (g_key_file_has_key(file, "launcher", "automatic_updates", nullptr))
            automatic_updates = g_key_file_get_boolean(file, "launcher", "automatic_updates", nullptr);
        state.startup_answered = g_key_file_get_boolean(file, "launcher", "startup_answered", nullptr);
        state.hide_on_blur=g_key_file_get_boolean(file,"launcher","hide_on_focus_loss",nullptr);
        state.notice_wide=g_key_file_get_boolean(file,"notification","wide",nullptr);
        GError* outline_error=nullptr;
        double outline=g_key_file_get_double(file,"notification","outline",&outline_error);
        if (!outline_error && std::isfinite(outline)) state.notice_outline=std::clamp(outline,1.,8.);
        g_clear_error(&outline_error);
        if (auto* icon=g_key_file_get_string(file,"notification","delaypress_icon",nullptr)) {
            state.notice_icon=icon; g_free(icon);
        }
        state.prompt_retention_ms = bounded_setting(
            file, "prompt_retention_ms", 3000.0, 0.0, 30000.0);
        state.popup_line_ms = bounded_setting(
            file, "popup_line_ms", 220.0, 50.0, 2000.0);
        state.popup_expand_ms = bounded_setting(
            file, "popup_expand_ms", 390.0, 50.0, 2500.0);
        state.output_close_ms = bounded_setting(
            file, "output_close_ms", 2000.0, 0.0, 30000.0);
    }
    g_key_file_unref(file);
    g_free(path);
}

void save_settings() {
    kalwer::appearance.save();
    gchar* directory = g_build_filename(g_get_user_config_dir(), "kalwer", nullptr);
    if (g_mkdir_with_parents(directory, 0700) != 0) {
        g_free(directory);
        return;
    }
    gchar* path = g_build_filename(directory, "settings-v1.ini", nullptr);
    GKeyFile* file = g_key_file_new();
    if (!state.download_server.empty())
        g_key_file_set_string(file, "downloads", "server", state.download_server.c_str());
    g_key_file_set_boolean(file,"launcher","hide_on_focus_loss",state.hide_on_blur);
    g_key_file_set_boolean(file, "launcher", "automatic_updates", automatic_updates.load());
    g_key_file_set_boolean(file, "launcher", "startup_answered", state.startup_answered);
    g_key_file_set_boolean(file,"notification","wide",state.notice_wide);
    g_key_file_set_double(file,"notification","outline",state.notice_outline);
    g_key_file_set_string(file,"notification","delaypress_icon",state.notice_icon.c_str());
    g_key_file_set_double(file, "timing", "prompt_retention_ms",
                          state.prompt_retention_ms);
    g_key_file_set_double(file, "timing", "popup_line_ms", state.popup_line_ms);
    g_key_file_set_double(file, "timing", "popup_expand_ms", state.popup_expand_ms);
    g_key_file_set_double(file, "timing", "output_close_ms", state.output_close_ms);
    gsize length = 0;
    gchar* contents = g_key_file_to_data(file, &length, nullptr);
    if (contents && g_file_set_contents(path, contents, length, nullptr)) g_chmod(path, 0600);
    g_free(contents);
    g_key_file_unref(file);
    g_free(path);
    g_free(directory);
}

void apply_favorite_order(std::vector<Result>& results) {
    std::unordered_set<std::string> favorites(
        state.favorite_keys.begin(), state.favorite_keys.end());
    for (Result& result : results) {
        result.pinned = favorites.contains(favorite_key(result));
    }
    std::stable_sort(results.begin(), results.end(), [&](const Result& left, const Result& right) {
        const bool left_pinned = favorites.contains(favorite_key(left));
        const bool right_pinned = favorites.contains(favorite_key(right));
        if (left_pinned != right_pinned) return left_pinned;
        if (left_pinned) {
            const std::string left_name = ascii_lower(left.text);
            const std::string right_name = ascii_lower(right.text);
            if (left_name != right_name) return left_name < right_name;
            return ascii_lower(left.identifier) < ascii_lower(right.identifier);
        }
        return left.source_rank < right.source_rank;
    });
}

void rounded_rectangle(cairo_t* cr, double x, double y, double width,
                       double height, double radius) {
    const double degrees = G_PI / 180.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + width - radius, y + radius, radius, -90 * degrees, 0);
    cairo_arc(cr, x + width - radius, y + height - radius, radius, 0, 90 * degrees);
    cairo_arc(cr, x + radius, y + height - radius, radius, 90 * degrees, 180 * degrees);
    cairo_arc(cr, x + radius, y + radius, radius, 180 * degrees, 270 * degrees);
    cairo_close_path(cr);
}

std::string ellipsize_utf8(const std::string& text, glong maximum) {
    if (text.empty() || g_utf8_strlen(text.c_str(), -1) <= maximum) return text;
    const char* end = g_utf8_offset_to_pointer(text.c_str(), std::max<glong>(1, maximum - 1));
    return std::string(text.c_str(), end) + "…";
}

void invalidate_surfaces() {
    if (state.finished_surface) cairo_surface_destroy(state.finished_surface);
    state.finished_surface = nullptr;
    state.surface_scale = 0;
    state.texture_dirty = true;
}

void invalidate_finished() {
    if (state.finished_surface) cairo_surface_destroy(state.finished_surface);
    state.finished_surface = nullptr;
    state.texture_dirty = true;
}

// GTK 3 exposes the desktop selection color even on desktops without
// a settings portal. Recheck on each opening to pick up theme changes.
void refresh_windows_theme(GtkWidget* widget) {
    auto* context=gtk_widget_get_style_context(widget);
    gboolean prefer_dark=FALSE;
    g_object_get(gtk_widget_get_settings(widget),"gtk-application-prefer-dark-theme",&prefer_dark,nullptr);
    GdkRGBA bg{}, color{};
    const bool dark=prefer_dark || (gtk_style_context_lookup_color(context,"theme_bg_color",&bg)
        && .2126*bg.red+.7152*bg.green+.0722*bg.blue < .5);
    unsigned accent=dark?0x60cdff:0x0067c0;
    for (auto key : {"accent_bg_color","accent_color","theme_selected_bg_color"}) {
        if (!gtk_style_context_lookup_color(context,key,&color) || color.alpha<=0) continue;
        auto channel=[](double x) {return unsigned(std::lround(255*std::clamp(x,0.,1.)));};
        accent=(channel(color.red)<<16)|(channel(color.green)<<8)|channel(color.blue);
        break;
    }
    auto& theme=kalwer::themes[kalwer::windows_theme];
    auto next=kalwer::windows_palette(!dark,accent);
    if (theme.background==next.background && theme.accent==next.accent) return;
    theme=next;
    if (kalwer::appearance.windows()) {
        invalidate_finished();
        if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
    }
}

GdkPixbuf* result_icon(const std::string& name) {
    const std::string key = name.empty() ? "application-x-executable" : name;
    const auto found = state.icons.find(key);
    if (found != state.icons.end()) return found->second;

    const int scale = state.window ? std::max(1, gtk_widget_get_scale_factor(state.window)) : 1;
    const std::vector<std::string> candidates{key, "application-x-executable", "applications-other"};
    GdkPixbuf* icon = nullptr;
    for (const auto& candidate : candidates) {
        if (!gtk_icon_theme_has_icon(state.icon_theme, candidate.c_str())) continue;
        GError* error = nullptr;
        icon = gtk_icon_theme_load_icon_for_scale(
            state.icon_theme, candidate.c_str(), 38, scale,
            static_cast<GtkIconLookupFlags>(GTK_ICON_LOOKUP_FORCE_SIZE |
                                            GTK_ICON_LOOKUP_FORCE_REGULAR),
            &error);
        if (error) g_error_free(error);
        if (icon) break;
    }
    state.icons[key] = icon;
    return icon;
}

void draw_clipboard_icon(cairo_t* cr,double x,double y,double size) {
    cairo_save(cr);
    cairo_translate(cr,x,y); cairo_scale(cr,size/22,size/22);
    cairo_set_line_width(cr,1.8);
    theme_source_rgba(cr,.65,.92,.74,1);
    rounded_rectangle(cr,3,3,16,18,3); cairo_stroke(cr);
    rounded_rectangle(cr,7,1,8,6,2);
    theme_source_rgba(cr,0,.075,.043,1); cairo_fill_preserve(cr);
    theme_source_rgba(cr,.65,.92,.74,1); cairo_stroke(cr);
    cairo_move_to(cr,7,11); cairo_line_to(cr,15,11);
    cairo_move_to(cr,7,16); cairo_line_to(cr,13,16); cairo_stroke(cr);
    cairo_restore(cr);
}

enum class CommandGlyph { help, folder, settings, globe, game, timer, terminal, power, bluetooth };

CommandGlyph slash_glyph(std::string_view name) {
    if (name=="/bluetooth") return CommandGlyph::bluetooth;
    if (name=="/delaypress" || name=="/jobs") return CommandGlyph::timer;
    if (name=="/file" || name=="/files" || name=="/binup" || name==kalwer::video_download::command || name=="/apps" ||
        name.find("index")!=name.npos || name.ends_with("-import")) return CommandGlyph::folder;
    if (name.starts_with("/config") || name=="/settings" || name=="/updates" || name=="/categories")
        return CommandGlyph::settings;
    if (name=="/web" || name=="/memes" || name=="/wemote") return CommandGlyph::globe;
    if (name=="/help" || name=="/about") return CommandGlyph::help;
    if (name=="/exit") return CommandGlyph::power;
    if (name=="/terminal" || name=="/wssh" || name=="/malcip") return CommandGlyph::terminal;
    return CommandGlyph::game;
}

namespace availability { void draw_current(cairo_t*,double,double,double); }
bool availability_command(std::string_view command) {
    return command=="/avaibility" || command=="/av";
}

void draw_slash_icon(cairo_t* cr,const std::string& name,double x,double y,double size) {
    if (availability_command(name)) { availability::draw_current(cr,x,y,size); return; }
    if (name=="/manualpaste") { draw_clipboard_icon(cr,x,y,size); return; }
    cairo_save(cr);
    cairo_translate(cr,x,y);
    cairo_scale(cr,size/24,size/24);
    theme_source_rgba(cr,.65,.92,.74,1);
    cairo_set_line_width(cr,1.35);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    auto line=[&](double x1,double y1,double x2,double y2) {
        cairo_move_to(cr,x1,y1); cairo_line_to(cr,x2,y2);
    };
    auto circle=[&](double cx,double cy,double radius) {
        cairo_new_sub_path(cr); cairo_arc(cr,cx,cy,radius,0,2*G_PI);
    };
    switch (slash_glyph(name)) {
    case CommandGlyph::help:
        circle(12,12,8);
        cairo_new_sub_path(cr); cairo_arc(cr,12,9.5,2.5,G_PI,2.5*G_PI);
        cairo_line_to(cr,12,13.5); circle(12,16,0.45); break;
    case CommandGlyph::folder:
        cairo_move_to(cr,4,7); cairo_line_to(cr,10,7); cairo_line_to(cr,12,9);
        cairo_line_to(cr,20,9); cairo_line_to(cr,20,18); cairo_line_to(cr,4,18);
        cairo_close_path(cr); break;
    case CommandGlyph::settings:
        for (int i=0;i<3;++i) {
            const int cy=7+5*i, cx=i==1?15:9;
            line(4,cy,cx-2,cy); circle(cx,cy,2); line(cx+2,cy,20,cy);
        }
        break;
    case CommandGlyph::globe:
        circle(12,12,8); line(4,12,20,12);
        cairo_save(cr); cairo_translate(cr,12,12); cairo_scale(cr,.5,1);
        circle(0,0,8); cairo_restore(cr); break;
    case CommandGlyph::game:
        rounded_rectangle(cr,3,7,18,11,4);
        line(6,12,12,12); line(9,9.5,9,14.5);
        circle(16,11,.55); circle(18,14,.55); break;
    case CommandGlyph::timer:
        circle(12,13,7); line(10,3,14,3); line(12,3,12,6);
        line(12,9,12,13); line(12,13,15,15); break;
    case CommandGlyph::terminal:
        rounded_rectangle(cr,3,5,18,14,3);
        line(6,9,9,12); line(9,12,6,15); line(12,15,17,15); break;
    case CommandGlyph::bluetooth:
        cairo_move_to(cr,6,6); cairo_line_to(cr,17,16); cairo_line_to(cr,12,21);
        cairo_line_to(cr,12,3); cairo_line_to(cr,17,8); cairo_line_to(cr,6,18); break;
    case CommandGlyph::power:
        cairo_new_sub_path(cr); cairo_arc(cr,12,12,8,-G_PI/3,4*G_PI/3);
        line(12,3,12,12); break;
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

void draw_icon(cairo_t* cr, const std::string& name, double x, double y, double size) {
    GdkPixbuf* icon = result_icon(name);
    if (icon) {
        const int width = gdk_pixbuf_get_width(icon);
        const int height = gdk_pixbuf_get_height(icon);
        cairo_save(cr);
        cairo_translate(cr, x, y);
        cairo_scale(cr, size / width, size / height);
        gdk_cairo_set_source_pixbuf(cr, icon, 0, 0);
        cairo_paint_with_alpha(cr, 0.94);
        cairo_restore(cr);
        return;
    }

    rounded_rectangle(cr, x, y, size, size, 8);
    theme_source_rgba(cr, 0.30, 0.68, 0.47, 0.90);
    cairo_fill(cr);
    theme_source_rgba(cr, 0.0, 0.075, 0.043, 1.0);
    cairo_select_font_face(cr, "JetBrainsMono Nerd Font", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 19);
    cairo_move_to(cr, x + 12, y + 26);
    cairo_show_text(cr, "?");
}

std::size_t byte_offset_for_character(const std::string& text, int character) {
    if (character <= 0) return 0;
    const char* start = text.c_str();
    const char* position = g_utf8_offset_to_pointer(start, character);
    return std::min<std::size_t>(position - start, text.size());
}

void draw_character_preview(cairo_t* cr, const std::string& text, double x, double y) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* font = pango_font_description_from_string("Sans 22");
    pango_layout_set_font_description(layout, font);
    pango_layout_set_text(layout, text.c_str(), -1);
    PangoRectangle ink;
    pango_layout_get_pixel_extents(layout, &ink, nullptr);
    const double scale = std::min(1.0, 34.0 / std::max(1, std::max(ink.width, ink.height)));
    cairo_save(cr);
    cairo_rectangle(cr, x, y, 38, 38);
    cairo_clip(cr);
    cairo_translate(cr, x + 19, y + 19);
    cairo_scale(cr, scale, scale);
    cairo_move_to(cr, -ink.x - ink.width / 2.0, -ink.y - ink.height / 2.0);
    theme_source_rgba(cr, 0.70, 0.94, 0.78, 1.0);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    pango_font_description_free(font);
    g_object_unref(layout);
}

void draw_layout(cairo_t* cr, const std::string& text, double x, double y,
                 const char* font, double red, double green, double blue,
                 const std::vector<int>* highlighted = nullptr) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* description = pango_font_description_from_string(font);
    if (kalwer::appearance.windows())
        pango_font_description_set_family(description,"Segoe UI, Adwaita Sans, Noto Sans, sans-serif");
    else if (kalwer::appearance.press() && g_strcmp0(pango_font_description_get_family(description),"Archivo Black") != 0)
        pango_font_description_set_family(description,"IBM Plex Mono");
    pango_layout_set_font_description(layout, description);
    pango_layout_set_text(layout, text.c_str(), -1);

    if (highlighted && !highlighted->empty()) {
        PangoAttrList* attributes = pango_attr_list_new();
        for (const int position : *highlighted) {
            if (position < 0 || position >= g_utf8_strlen(text.c_str(), -1)) continue;
            const std::size_t start = byte_offset_for_character(text, position);
            const std::size_t end = byte_offset_for_character(text, position + 1);
            const bool signal = kalwer::appearance.uses_signal_geometry();
            const unsigned accent=kalwer::themes[kalwer::windows_theme].accent;
            PangoAttribute* foreground = kalwer::appearance.windows()
                ? pango_attr_foreground_new((accent>>16)*257,((accent>>8)&255)*257,(accent&255)*257)
                : kalwer::appearance.press() ? pango_attr_foreground_new(134*257,238*257,118*257) : signal
                ? pango_attr_foreground_new(255 * 257, 224 * 257, 138 * 257)
                : pango_attr_foreground_new(158 * 257, 232 * 257, 180 * 257);
            foreground->start_index = static_cast<guint>(start);
            foreground->end_index = static_cast<guint>(end);
            pango_attr_list_insert(attributes, foreground);
        }
        pango_layout_set_attributes(layout, attributes);
        pango_attr_list_unref(attributes);
    }

    theme_source_rgba(cr, red, green, blue, 1.0);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(description);
    g_object_unref(layout);
}

void draw_entry_contents(cairo_t* cr, const std::string& text) {
    namespace sg = kalwer::signal_geometry;
    const bool signal = kalwer::appearance.uses_signal_geometry();
    const bool placeholder = text.empty();
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* description =
        pango_font_description_from_string("JetBrainsMono Nerd Font SemiBold 15");
    if (kalwer::appearance.windows())
        pango_font_description_set_family(description,"Segoe UI, Adwaita Sans, Noto Sans, sans-serif");
    else if (kalwer::appearance.press() && g_strcmp0(pango_font_description_get_family(description),"Archivo Black") != 0)
        pango_font_description_set_family(description,"IBM Plex Mono");
    pango_layout_set_font_description(layout, description);
    pango_layout_set_text(layout, placeholder ? "SEARCH THE VAULT" : text.c_str(), -1);

    const int cursor = gtk_editable_get_position(GTK_EDITABLE(state.entry));
    const std::size_t cursor_byte = byte_offset_for_character(text, cursor);
    PangoRectangle cursor_position{};
    pango_layout_get_cursor_pos(layout, static_cast<int>(cursor_byte), &cursor_position, nullptr);
    const double cursor_layout_x = cursor_position.x / static_cast<double>(PANGO_SCALE);
    constexpr double text_x = 67.0;
    constexpr double text_y = 33.0;
    constexpr double available_width = 548.0;
    const double scroll_x = std::max(0.0, cursor_layout_x - available_width + 4.0);

    cairo_save(cr);
    cairo_rectangle(cr, text_x, 27.0, available_width, 31.0);
    cairo_clip(cr);

    gint selection_start = 0;
    gint selection_end = 0;
    if (gtk_editable_get_selection_bounds(GTK_EDITABLE(state.entry),
                                          &selection_start, &selection_end)) {
        const std::size_t start_byte = byte_offset_for_character(text, selection_start);
        const std::size_t end_byte = byte_offset_for_character(text, selection_end);
        PangoRectangle start_position{};
        PangoRectangle end_position{};
        pango_layout_index_to_pos(layout, static_cast<int>(start_byte), &start_position);
        pango_layout_index_to_pos(layout, static_cast<int>(end_byte), &end_position);
        const double start_x = text_x - scroll_x +
                               start_position.x / static_cast<double>(PANGO_SCALE);
        const double end_x = text_x - scroll_x +
                             end_position.x / static_cast<double>(PANGO_SCALE);
        cairo_rectangle(cr, std::min(start_x, end_x), 30.0,
                        std::max(1.0, std::abs(end_x - start_x)), 25.0);
        if (kalwer::appearance.windows()) SignalPaint{cr}.source(kalwer::themes[kalwer::windows_theme].accent,.24f);
        else if (signal) SignalPaint{cr}.source(sg::red_fill);
        else theme_source_rgba(cr, 0.16, 0.48, 0.29, 0.92);
        cairo_fill(cr);
    }

    if (signal) SignalPaint{cr}.source(placeholder ? sg::muted : sg::paper);
    else theme_source_rgba(cr, 0.81, 0.89, 0.82, 1.0);
    cairo_move_to(cr, text_x - scroll_x + (signal && placeholder ? 3 : 0), text_y);
    pango_cairo_show_layout(cr, layout);

    if (!placeholder && cursor_byte == text.size() && selection_start == selection_end) {
        const auto suggestion = suggested_completion();
        // An alias like /bt can complete to /bluetooth without being its prefix.
        if (suggestion.size() > text.size() &&
            g_ascii_strncasecmp(suggestion.c_str(), text.c_str(), text.size()) == 0) {
            draw_layout(cr, suggestion.substr(text.size()), text_x - scroll_x + cursor_layout_x, text_y,
                        "JetBrainsMono Nerd Font SemiBold 15", 0.40, 0.46, 0.43);
        }
    }
    const double caret_x = text_x - scroll_x + cursor_layout_x;
    if (signal) {
        if (gtk_widget_has_focus(state.entry) && selection_start == selection_end) {
            // Measure a capital in the query font. The caret follows the baseline
            // without changing height when a query contains descenders or accents.
            const int baseline = pango_layout_get_baseline(layout);
            pango_layout_set_text(layout, "H", 1);
            PangoRectangle cap{};
            pango_layout_get_extents(layout, &cap, nullptr);
            const double bottom = text_y + baseline / double(PANGO_SCALE);
            const double height = cap.height / double(PANGO_SCALE);
            SignalPaint{cr}(caret_x, bottom - height, 1.5f, height, sg::cream);
        }
    } else {
        theme_source_rgba(cr, 0.62, 0.91, 0.70, 0.92);
        cairo_rectangle(cr, caret_x, 31.0, 1.8, 23.0);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    pango_font_description_free(description);
    g_object_unref(layout);
}

void draw_search(cairo_t* cr) {
    namespace sg = kalwer::signal_geometry;
    const bool signal = kalwer::appearance.uses_signal_geometry();
    if (kalwer::appearance.windows()) {
        const auto& palette=kalwer::themes[kalwer::windows_theme];
        const SignalPaint paint{cr};
        rounded_rectangle(cr,kSearchX,kSearchY,kSearchWidth,search_height(),8);
        paint.source(palette.background==0xf3f3f3 ? 0xffffff : 0x303030);
        cairo_fill(cr);
        paint(kSearchX+6,kSearchY+search_height()-2,kSearchWidth-12,2,palette.accent);
        paint.source(palette.text);
        cairo_set_line_width(cr,1.7);
        cairo_arc(cr,39,43,8,0,2*G_PI);
        cairo_move_to(cr,45,49);
        cairo_line_to(cr,52,56);
        cairo_stroke(cr);
    } else if (kalwer::appearance.press()) {
        press_key(cr,kSearchX,kSearchY,kSearchWidth,search_height(),true,state.output_game);
    } else if (signal) {
        sg::search(SignalPaint{cr}, kSearchX, kSearchY, kSearchWidth, search_height(),
                   state.output_game ? .08f : .98f);
        const double cx = kSearchX + sg::search_icon_width / 2;
        const double cy = kSearchY + sg::search_icon_height / 2;
        const SignalPaint paint{cr};
        paint(cx - 16, cy - .5, 7, 1, sg::rule);
        paint(cx + 9, cy - .5, 7, 1, sg::red);
        paint(cx - .5, cy - 16, 1, 7, sg::rule);
        paint(cx - .5, cy + 9, 1, 7, sg::rule);
        paint.source(sg::red);
        cairo_set_line_width(cr, 1.5);
        cairo_arc(cr, cx, cy, 9, .35, 2 * G_PI - .35);
        cairo_stroke(cr);
        paint(cx - 2, cy - 2, 4, 4, sg::cream);
    } else {
        rounded_rectangle(cr, kSearchX, kSearchY, kSearchWidth, search_height(), 12);
        theme_source_rgba(cr, 0.0, 0.075, 0.043, state.output_game ? .08 : .975);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, kBarOutline);
        theme_source_rgba(cr, 0.31, 0.68, 0.47, 0.86);
        cairo_stroke(cr);
        theme_source_rgba(cr, 0.46, 0.82, 0.57, 0.96);
        cairo_set_line_width(cr, 2.0);
        cairo_arc(cr, 40, 44, 9, 0, 2 * G_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, 46.5, 50.5);
        cairo_line_to(cr, 53.5, 57.5);
        cairo_stroke(cr);
    }

    const std::string query = state.entry ? gtk_entry_get_text(GTK_ENTRY(state.entry)) : "";
    if (state.inline_view) {
        // The native text view draws selection, IME and the caret.
    } else if (query.empty() && !signal) {
        draw_layout(cr, kalwer::appearance.windows() ? "Search apps and commands" : "SEARCH THE VAULT", 67, 33,
                    "JetBrainsMono Nerd Font SemiBold 15", 0.46, 0.67, 0.52);
    } else {
        draw_entry_contents(cr, query);
    }

    draw_layout(cr, kalwer::appearance.windows() ? "Kalwer" : "KALWER", signal ? 74 : 67, signal ? 14 : 17,
                kalwer::appearance.press() ? "Archivo Black 10" : signal ? "sans-serif Heavy 9" : "JetBrainsMono Nerd Font Bold 7.5",
                signal ? .078 : .30, signal ? .059 : .68, signal ? .071 : .47);
    const bool completing = !state.completion_candidates.empty();
    const std::string help = completing
        ? "TAB " + std::to_string(state.completion_index + 1) + "/" +
              std::to_string(state.completion_candidates.size()) + "   SHIFT+TAB BACK"
        : (query.starts_with("&") ? "&manage EDIT   ↑↓ SCROLL   ↵ GO" : "& GROUPS   > PTY   < JOBS   ? WEB   ↵ GO");
    draw_layout(cr, help, completing ? 360 : 350, 60 + input_extra_height,
                "JetBrainsMono Nerd Font Medium 7.5", signal ? .85 : .46, signal ? .70 : .67, signal ? .72 : .52);
}

void draw_results(cairo_t* cr) {
    // This is part of the finished UI texture, not a separate compositor
    // surface, so the shader cuts the panel through the same dots as its rows.
    const bool signal = kalwer::appearance.uses_signal_geometry();
    rounded_rectangle(cr, kSearchX, results_y() - 6, kSearchWidth,
                      kWindowHeight - results_y() - 4, (signal || kalwer::appearance.press()) ? 0 : 12);
    theme_source_rgba(cr, 0.0, 0.075, 0.043, 0.88);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_rectangle(cr, kSearchX, results_y() - 2,
                    kSearchWidth, kWindowHeight - results_y() - 2);
    cairo_clip(cr);
    const int first_drawn = std::max(0, static_cast<int>(std::floor(state.scroll_visual)));
    const int visible_end = std::min<int>(
        static_cast<int>(state.results.size()),
        static_cast<int>(std::ceil(state.scroll_visual)) + kVisibleResults + 1);
    for (int index = first_drawn; index < visible_end; ++index) {
        const Result& result = state.results[index];
        const double display_row = index - state.scroll_visual;
        const double y = results_y() + display_row * kRowPitch;
        // Selection is composited over this texture at the animated row position.
        if (kalwer::appearance.windows()) {
            rounded_rectangle(cr,kResultX,y,kResultWidth,kRowHeight,6);
            theme_source_rgba(cr,.07,.15,.10,1);
            cairo_fill(cr);
        } else if (kalwer::appearance.press()) {
            press_key(cr,kResultX,y,kResultWidth,kRowHeight,false);
        } else if (signal) {
            kalwer::signal_geometry::row(SignalPaint{cr}, kResultX, y, kResultWidth, kRowHeight);
        } else {
            rounded_rectangle(cr, kResultX, y, kResultWidth, kRowHeight, 10);
            theme_source_rgba(cr, 0.0, 0.105, 0.057, 0.90);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, 1.0);
            theme_source_rgba(cr, 0.31, 0.68, 0.47, 0.20);
            cairo_stroke(cr);
        }

        if (!result.character_preview.empty())
            draw_character_preview(cr, result.character_preview, kResultX + 12, y + 10);
        else if (result.provider=="kalwer-slash")
            draw_slash_icon(cr,result.identifier,kResultX+17,y+15,28);
        else draw_icon(cr, result.icon, kResultX + 12, y + 10, 38);

        const std::string title = ellipsize_utf8(result.text, 48);
        const std::string subtext = ellipsize_utf8(
            result.subtext.empty() ? result.identifier : result.subtext, 68);
        const std::vector<int>* title_positions =
            result.fuzzy_field == "text" ? &result.fuzzy_positions : nullptr;
        const std::vector<int>* subtitle_positions =
            result.fuzzy_field == "subtext" ? &result.fuzzy_positions : nullptr;
        draw_layout(cr, title, kResultX + 62, y + 9,
                    signal ? "sans-serif Bold 12" : "JetBrainsMono Nerd Font Bold 11.5", 0.81, 0.89, 0.82,
                    title_positions);
        draw_layout(cr, subtext, kResultX + 62, y + 32,
                    "JetBrainsMono Nerd Font Medium 8", signal ? .85 : .46,
                    signal ? .70 : .67, signal ? .72 : .52, subtitle_positions);

        const std::string rank = index < 9 ? "0" + std::to_string(index + 1)
                                           : std::to_string(index + 1);
        if (result.pinned) {
            draw_layout(cr, "★", kResultX + kResultWidth - 52, y + 20,
                        "JetBrainsMono Nerd Font Bold 9", 0.62, 0.91, 0.70);
        }
        draw_layout(cr, rank, kResultX + kResultWidth - 31, y + 21,
                    "JetBrainsMono Nerd Font Bold 8", 0.30, 0.68, 0.47);
    }
    cairo_restore(cr);

    if (state.results.empty()) {
        const bool files = gtk_entry_get_text(GTK_ENTRY(state.entry))[0] == ':';
        const char* message = files ? file_status.c_str() : state.query_failed ? "ELEPHANT IS UNAVAILABLE"
                              : state.query_pending ? "ASKING ELEPHANT…"
                                                    : "NO RESULTS";
        draw_layout(cr, message, 42, results_y() + 16,
                    "JetBrainsMono Nerd Font Bold 8.5", 0.30, 0.68, 0.47);
    } else if (state.results.size() > kSelectableResults) {
        const double track_y = results_y() + 5;
        const double track_height = (kalwer::appearance.windows()?kSelectableResults:kVisibleResults) * kRowPitch - 14;
        const double fraction = static_cast<double>(kSelectableResults) / state.results.size();
        const double thumb_height = std::max(26.0, track_height * fraction);
        const int maximum_offset = static_cast<int>(state.results.size()) - kSelectableResults;
        const double thumb_y = track_y + (track_height - thumb_height) *
            (maximum_offset > 0 ? state.scroll_visual / maximum_offset : 0.0);
        rounded_rectangle(cr, kSearchX + kSearchWidth - 7, track_y, 2.5, track_height, 1.25);
        theme_source_rgba(cr, 0.30, 0.68, 0.47, 0.18);
        cairo_fill(cr);
        rounded_rectangle(cr, kSearchX + kSearchWidth - 7, thumb_y, 2.5, thumb_height, 1.25);
        theme_source_rgba(cr, 0.46, 0.82, 0.57, 0.80);
        cairo_fill(cr);
    }
}

void repaint_finished_surface() {
    if (!state.finished_surface) return;
    cairo_t* cr = cairo_create(state.finished_surface);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    theme_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_push_group(cr);
    cairo_save(cr);
    cairo_translate(cr, 0, update_banner.offset());
    draw_search(cr);
    draw_results(cr);
    cairo_restore(cr);
    if (update_banner.visible()) {
        rounded_rectangle(cr, 15, 5, 620, 28, kalwer::appearance.press() ? 0 : 6);
        theme_source_rgba(cr, 0.04, 0.22, 0.12, 0.98); cairo_fill(cr);
        if (kalwer::appearance.press()) {
            const SignalPaint paint{cr};
            paint(15,5,4,28,0x86ee76);
            for (int x=537;x<628;x+=5) paint(x,11,2,16,0x216c41);
        }
        draw_layout(cr, std::string("Updated to v") + kKalwerVersion, 29, 11,
                    "JetBrainsMono Nerd Font SemiBold 10", 0.68, 0.94, 0.76);
    }
    cairo_pattern_t* ui=cairo_pop_group(cr);
    cairo_set_source(cr,ui);cairo_paint_with_alpha(cr,kalwer::appearance.mode?kalwer::appearance.opacity/100.:1.);cairo_pattern_destroy(ui);
    cairo_destroy(cr);
    cairo_surface_flush(state.finished_surface);
    state.texture_dirty = true;
}

void ensure_surfaces(GtkWidget* widget) {
    const int scale = std::max(1, gtk_widget_get_scale_factor(widget));
    if (state.surface_scale != scale) {
        invalidate_surfaces();
        state.surface_scale = scale;
    }
    if (!state.finished_surface) {
        state.finished_surface = cairo_image_surface_create(
            CAIRO_FORMAT_ARGB32, kWindowWidth * scale, kWindowHeight * scale);
        cairo_surface_set_device_scale(state.finished_surface, scale, scale);
        repaint_finished_surface();
    }
}

GLuint compile_shader(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(std::max(1, length));
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        g_warning("Elephant Field shader: %s", log.data());
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool initialize_gl() {
    if (state.gl_program) return true;
    static const char* vertex_source = R"glsl(
        #version 330 core
        out vec2 uv;
        void main() {
            const vec2 positions[4] = vec2[4](
                vec2(-1.0, -1.0), vec2(1.0, -1.0),
                vec2(-1.0,  1.0), vec2(1.0,  1.0));
            const vec2 coordinates[4] = vec2[4](
                vec2(0.0, 1.0), vec2(1.0, 1.0),
                vec2(0.0, 0.0), vec2(1.0, 0.0));
            gl_Position = vec4(positions[gl_VertexID], 0.0, 1.0);
            uv = coordinates[gl_VertexID];
        }
    )glsl";
    static const char* fragment_source = R"glsl(
        #version 330 core
        in vec2 uv;
        out vec4 color;
        uniform sampler2D ui_texture;
        uniform sampler2D backdrop_texture;
        uniform vec2 backdrop_size;
        uniform vec3 backdrop_dark;
        uniform int has_backdrop;
        uniform vec2 logical_size;
        uniform float opening;
        uniform float selection_y;
        uniform int press;
        uniform float windows_fade;
        uniform int has_results;
        uniform int closing;
        uniform int backdrop_mode;
        uniform int keep_halftone;
        uniform vec3 theme_accent;
        uniform vec4 signal_cream;

        const int bayer[64] = int[64](
             0,48,12,60, 3,51,15,63,
            32,16,44,28,35,19,47,31,
             8,56, 4,52,11,59, 7,55,
            40,24,36,20,43,27,39,23,
             2,50,14,62, 1,49,13,61,
            34,18,46,30,33,17,45,29,
            10,58, 6,54, 9,57, 5,53,
            42,26,38,22,41,25,37,21);

        float ease_out_cubic(float value) {
            float inverse = 1.0 - clamp(value, 0.0, 1.0);
            return 1.0 - inverse * inverse * inverse;
        }

        float rounded_box(vec2 point, vec2 center, vec2 half_size, float radius) {
            vec2 q = abs(point - center) - half_size + vec2(radius);
            return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
        }

        void main() {
            vec2 point = uv * logical_size;
            vec4 ui = texture(ui_texture, uv);
            if(has_backdrop!=0 && backdrop_mode!=0){
                vec2 p=uv*backdrop_size;
                vec3 value=texture(backdrop_texture,(floor(p)+.5)/backdrop_size).rgb;
                float d=length(fract(p)-.5);
                vec3 dots=mix(backdrop_dark,mix(backdrop_dark,value,.5),1.-smoothstep(.36,.49,d));
                // Transparent texture padding must stay transparent, including rounded corners.
                float panel_mask=smoothstep(0.0,0.1,ui.a);
                ui+=vec4(dots*.8,.8)*(1.-ui.a)*panel_mask;
            }

            if (has_results != 0 && windows_fade > 0.) {
                vec2 row_center = vec2(325., selection_y + 29.);
                float sd = rounded_box(point, row_center, vec2(300.,29.), 6.);
                float marker = rounded_box(point, row_center - vec2(298.,0.), vec2(2.,14.), 2.);
                float weight = max(.13*(1.-smoothstep(-.5,.5,sd)),1.-smoothstep(-.5,.5,marker));
                ui = mix(ui, vec4(theme_accent,1.), weight);
            } else if (has_results != 0 && press != 0) {
                vec2 q = point - vec2(25.,selection_y);
                vec2 d = min(q, vec2(600.,58.)-q);
                float edge = min(min(d.x,d.y), (min(q.x+58.-q.y,600.-q.x+q.y)-12.)*.707);
                if (edge >= 0.) {
                    float a = edge < 1.6 || q.x < 5. ? 1. : .065;
                    ui = mix(ui,vec4(theme_accent,1.),a);
                }
            } else if (has_results != 0 && signal_cream.a > .5) {
                float x = point.x - 25.0;
                float y = point.y - selection_y;
                float inside = step(0.0, x) * (1.0 - step(600.0, x))
                             * step(0.0, y) * (1.0 - step(58.0, y));
                float rail = max(1.0 - step(3.0, x), step(55.0, y)) * inside;
                float marker = step(592.0, x) * (1.0 - step(597.0, x))
                             * step(25.0, y) * (1.0 - step(32.0, y)) * inside;
                float alpha = max(max(marker, rail), .10 * inside);
                ui = vec4(mix(theme_accent.rgb, signal_cream.rgb, marker) * alpha, alpha)
                   + ui * (1.0 - alpha);
            } else if (has_results != 0) {
                vec2 center = vec2(325.0, selection_y + 29.0);
                float distance_to_box = rounded_box(
                    point, center, vec2(301.5, 30.5), 11.5);
                float inside = 1.0 - smoothstep(-0.2, 1.0, distance_to_box);
                float outline = 1.0 - smoothstep(0.75, 1.65, abs(distance_to_box));
                vec4 fill = vec4(0.31, 0.68, 0.47, 0.07 * inside);
                fill.rgb *= fill.a;
                ui = fill + ui * (1.0 - fill.a);
                vec4 border = vec4(theme_accent, 0.94 * outline);
                border.rgb *= border.a;
                ui = border + ui * (1.0 - border.a);
            }

            const float pitch = 8.0;
            float row = floor(point.y / pitch);
            float offset = mod(row, 2.0) * pitch * 0.5;
            float column = floor((point.x - offset) / pitch);
            vec2 center = vec2((column + 0.5) * pitch + offset,
                               (row + 0.5) * pitch);
            // Exempt the first five results without resetting the taper: row
            // six picks up the exact dot size and density it had when the
            // halftone curve began below row three.
            const float curve_origin = 286.0;
            const float halftone_start = 418.0;
            float depth = clamp((point.y - curve_origin) /
                                (logical_size.y - curve_origin), 0.0, 1.0);
            float tapered_depth = smoothstep(0.0, 1.0, depth);
            // Windshield-frit proportions: dot diameter performs most of the
            // taper. Smoothstep gives the solid-to-circle handoff a flat
            // tangent instead of an abrupt seam at the first halftone row.
            float radius = mix(5.80, 0.42, pow(tapered_depth, 0.92));
            // Keep the lattice complete around the handoff. Site density only
            // starts thinning farther down and removes a restrained 16% at
            // the bottom, with each site fading smoothly rather than popping.
            float density_depth = smoothstep(0.28, 1.0, depth);
            float density = 1.0 - 0.16 * pow(density_depth, 1.65);
            int bx = int(mod(column, 8.0));
            int by = int(mod(row, 8.0));
            float threshold = (float(bayer[by * 8 + bx]) + 0.5) / 64.0;
            vec2 delta = abs(point - center);
            float distance_to_site = signal_cream.a > .5 ? max(delta.x, delta.y) : length(delta);
            float antialias = max(fwidth(distance_to_site), 0.65);
            // Density changes the radius of a site instead of multiplying its
            // entire grid cell. This preserves circular windows and prevents
            // the Bayer lattice from appearing as translucent square tiles.
            float site_visibility = density >= 0.999
                                        ? 1.0
                                        : 1.0 - smoothstep(
                                              density - 0.035,
                                              density + 0.035,
                                              threshold);
            float site_radius = radius * sqrt(max(site_visibility, 0.0));
            float dot = site_visibility < 0.01
                            ? 0.0
                            : 1.0 - smoothstep(
                                  site_radius - antialias,
                                  site_radius + antialias,
                                  distance_to_site);
            float coverage = backdrop_mode != 0 && keep_halftone==0 ? 1.0 : (point.y < halftone_start ? 1.0 : dot);

            if (windows_fade > 0.)
                coverage = 1. - smoothstep(windows_fade, windows_fade + 17., point.y);
            float reveal_front = closing != 0
                                     ? ease_out_cubic(opening) *
                                           (logical_size.y + 10.0)
                                     : 198.0 + ease_out_cubic(opening) *
                                           (logical_size.y - 196.0);
            float reveal = closing == 0 && point.y < 88.0
                               ? 1.0
                               : 1.0 - smoothstep(reveal_front - 2.0,
                                                   reveal_front + 2.0, point.y);
            color = ui * (coverage * reveal);
        }
    )glsl";

    const GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_source);
    const GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_source);
    if (!vertex || !fragment) {
        if (vertex) glDeleteShader(vertex);
        if (fragment) glDeleteShader(fragment);
        return false;
    }
    state.gl_program = glCreateProgram();
    glAttachShader(state.gl_program, vertex);
    glAttachShader(state.gl_program, fragment);
    glLinkProgram(state.gl_program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(state.gl_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint length = 0;
        glGetProgramiv(state.gl_program, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(std::max(1, length));
        glGetProgramInfoLog(state.gl_program, length, nullptr, log.data());
        g_warning("Elephant Field shader link: %s", log.data());
        glDeleteProgram(state.gl_program);
        state.gl_program = 0;
        return false;
    }

    glGenVertexArrays(1, &state.gl_vertex_array);
    glGenTextures(1, &state.gl_texture);
    glBindTexture(GL_TEXTURE_2D, state.gl_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    state.texture_dirty = true;
    return true;
}

void upload_launcher_surface(GtkWidget* widget) {
    ensure_surfaces(widget);
    const int pixel_width = kWindowWidth * state.surface_scale;
    const int pixel_height = kWindowHeight * state.surface_scale;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, state.gl_texture);
    if (state.texture_dirty) {
        cairo_surface_flush(state.finished_surface);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,
                      cairo_image_surface_get_stride(state.finished_surface) / 4);
        if (state.gl_texture_width != pixel_width ||
            state.gl_texture_height != pixel_height) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pixel_width, pixel_height, 0,
                         GL_BGRA, GL_UNSIGNED_BYTE,
                         cairo_image_surface_get_data(state.finished_surface));
            state.gl_texture_width = pixel_width;
            state.gl_texture_height = pixel_height;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pixel_width, pixel_height,
                            GL_BGRA, GL_UNSIGNED_BYTE,
                            cairo_image_surface_get_data(state.finished_surface));
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        state.texture_dirty = false;
    }

}

void warm_launcher_surface() {
    auto* area = GTK_GL_AREA(state.canvas);
    gtk_gl_area_make_current(area);
    if (!gtk_gl_area_get_error(area) && initialize_gl())
        upload_launcher_surface(state.canvas);
    gdk_gl_context_clear_current();
}

gboolean on_render(GtkGLArea* area, GdkGLContext*, gpointer) {
    if (gtk_gl_area_get_error(area) || !initialize_gl()) return TRUE;
    upload_launcher_surface(GTK_WIDGET(area));
    const int scale = state.surface_scale;
    glViewport(0, 0, gtk_widget_get_allocated_width(GTK_WIDGET(area)) * scale,
               gtk_widget_get_allocated_height(GTK_WIDGET(area)) * scale);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);

    // Opening gets the GPU first; capture/compute starts after the reveal settles.
    bool backdrop_ready=!state.opening && !state.closing &&
        g_get_monotonic_time()-state.opened_us>=650000;
    bool has_backdrop=backdrop_ready && state.dither.update(kalwer::live_backdrop.copy());
    glUseProgram(state.gl_program);glUniform1i(glGetUniformLocation(state.gl_program,"has_backdrop"),has_backdrop?1:0);
    if(has_backdrop){
        glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,state.dither.output);
        glUniform1i(glGetUniformLocation(state.gl_program,"backdrop_texture"),1);
        glUniform2f(glGetUniformLocation(state.gl_program,"backdrop_size"),state.dither.width,state.dither.height);
        unsigned dark=kalwer::appearance.bw || kalwer::appearance.mode==5?0:kalwer::themes[kalwer::appearance.theme].background;
        glUniform3f(glGetUniformLocation(state.gl_program,"backdrop_dark"),((dark>>16)&255)/255.f,((dark>>8)&255)/255.f,(dark&255)/255.f);
        glActiveTexture(GL_TEXTURE0);
    }
    const float progress = static_cast<float>(state.reveal_visual);
    glUseProgram(state.gl_program);
    glUniform1i(glGetUniformLocation(state.gl_program, "ui_texture"), 0);
    glUniform1i(glGetUniformLocation(state.gl_program, "backdrop_mode"), kalwer::appearance.mode);
    glUniform1i(glGetUniformLocation(state.gl_program,"keep_halftone"),kalwer::appearance.keep_halftone);
    unsigned accent=kalwer::themes[kalwer::appearance.theme].accent;
    glUniform3f(glGetUniformLocation(state.gl_program,"theme_accent"),((accent>>16)&255)/255.f,((accent>>8)&255)/255.f,(accent&255)/255.f);
    glUniform1i(glGetUniformLocation(state.gl_program,"press"), kalwer::appearance.press());
    glUniform1f(glGetUniformLocation(state.gl_program,"windows_fade"),kalwer::appearance.windows()
        ? results_y()+update_banner.offset()+kSelectableResults*kRowPitch : 0.);
    constexpr auto cream = kalwer::signal_geometry::cream;
    glUniform4f(glGetUniformLocation(state.gl_program, "signal_cream"),
                (cream >> 16) / 255.f, ((cream >> 8) & 255) / 255.f, (cream & 255) / 255.f,
                kalwer::appearance.uses_signal_geometry() ? 1.f : 0.f);
    glUniform2f(glGetUniformLocation(state.gl_program, "logical_size"),
                kWindowWidth, kWindowHeight);
    glUniform1f(glGetUniformLocation(state.gl_program, "opening"), progress);
    glUniform1f(glGetUniformLocation(state.gl_program, "selection_y"),
                static_cast<float>(results_y() + update_banner.offset() +
                    (state.selection_visual - state.scroll_visual) * kRowPitch));
    glUniform1i(glGetUniformLocation(state.gl_program, "has_results"),
                state.results.empty() ? 0 : 1);
    glUniform1i(glGetUniformLocation(state.gl_program, "closing"),
                state.closing ? 1 : 0);
    glBindVertexArray(state.gl_vertex_array);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
    return TRUE;
}

void stop_query() {
    if (!state.query_process) return;
    // get_if_exited() is an exit-status accessor, not a non-blocking poll; GLib
    // requires the subprocess to have been waited first and emits a critical
    // assertion otherwise. If an async query is still owned here, cancelling it
    // directly is safe even if it raced to completion, and keeps rapid typing
    // off the warning/critical path.
    ++state.query_serial;
    g_subprocess_force_exit(state.query_process);
    g_clear_object(&state.query_process);
}

std::string json_string(JsonObject* object, const char* member) {
    if (!object || !json_object_has_member(object, member)) return {};
    const char* value = json_object_get_string_member(object, member);
    return value ? value : "";
}

std::vector<Result> parse_results(const char* output) {
    std::vector<Result> parsed;
    if (!output) return parsed;
    gchar** lines = g_strsplit(output, "\n", -1);
    for (gchar** line = lines; *line && parsed.size() < kQueryLimit; ++line) {
        if (!**line) continue;
        JsonParser* parser = json_parser_new();
        GError* error = nullptr;
        if (!json_parser_load_from_data(parser, *line, -1, &error)) {
            if (error) g_error_free(error);
            g_object_unref(parser);
            continue;
        }
        JsonNode* root = json_parser_get_root(parser);
        if (!root || !JSON_NODE_HOLDS_OBJECT(root)) {
            g_object_unref(parser);
            continue;
        }
        JsonObject* response = json_node_get_object(root);
        if (!json_object_has_member(response, "item")) {
            g_object_unref(parser);
            continue;
        }
        JsonObject* item = json_object_get_object_member(response, "item");
        Result result;
        result.identifier = json_string(item, "identifier");
        result.text = json_string(item, "text");
        result.subtext = json_string(item, "subtext");
        result.icon = json_string(item, "icon");
        result.provider = json_string(item, "provider");

        if (json_object_has_member(item, "actions")) {
            JsonArray* actions = json_object_get_array_member(item, "actions");
            for (guint index = 0; index < json_array_get_length(actions); ++index) {
                const char* action = json_array_get_string_element(actions, index);
                if (!action) continue;
                if (result.action.empty()) result.action = action;
                if (g_strcmp0(action, "pin") == 0 || g_strcmp0(action, "unpin") == 0) {
                    result.favorite_action = action;
                }
                if (g_strcmp0(action, "start") == 0 || g_strcmp0(action, "open") == 0) {
                    result.action = action;
                }
            }
        }
        if (result.action.empty()) result.action = "start";

        if (json_object_has_member(item, "state")) {
            JsonArray* item_state = json_object_get_array_member(item, "state");
            for (guint index = 0; index < json_array_get_length(item_state); ++index) {
                const char* value = json_array_get_string_element(item_state, index);
                if (g_strcmp0(value, "pinned") == 0) result.pinned = true;
            }
        }

        if (json_object_has_member(item, "fuzzyinfo")) {
            JsonObject* fuzzy = json_object_get_object_member(item, "fuzzyinfo");
            result.fuzzy_field = json_string(fuzzy, "field");
            if (json_object_has_member(fuzzy, "positions")) {
                JsonArray* positions = json_object_get_array_member(fuzzy, "positions");
                for (guint index = 0; index < json_array_get_length(positions); ++index) {
                    result.fuzzy_positions.push_back(
                        static_cast<int>(json_array_get_int_element(positions, index)));
                }
            }
        }
        if (!result.identifier.empty() && !result.text.empty() && !result.provider.empty()) {
            result.source_rank = static_cast<int>(parsed.size());
            parsed.push_back(std::move(result));
        }
        g_object_unref(parser);
    }
    g_strfreev(lines);
    return parsed;
}

void query_finished(GObject* source, GAsyncResult* async_result, gpointer data) {
    auto* context = static_cast<QueryContext*>(data);
    gchar* output = nullptr;
    gchar* error_output = nullptr;
    GError* error = nullptr;
    const gboolean ok = g_subprocess_communicate_utf8_finish(
        G_SUBPROCESS(source), async_result, &output, &error_output, &error);

    if (context->serial == state.query_serial) {
        state.query_pending = false;
        state.query_failed = !ok;
        if (ok) {
            const auto selected = context->default_query && state.selection < int(state.results.size())
                ? favorite_key(state.results[state.selection]) : std::string{};
            state.results = parse_results(output);
            apply_favorite_order(state.results);
            if (context->default_query) state.default_results = state.results;
            const auto match = std::find_if(state.results.begin(), state.results.end(),
                [&](const Result& row) { return !selected.empty() && favorite_key(row) == selected; });
            state.selection = match == state.results.end() ? 0 : int(match - state.results.begin());
            state.scroll_offset = std::clamp(state.scroll_offset, std::max(0, state.selection - kSelectableResults + 1),
                                             state.selection);
            state.selection_visual = state.selection;
            state.scroll_visual = state.scroll_offset;
            invalidate_finished();
            if (state.canvas && gtk_widget_get_mapped(state.canvas)) {
                gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
            } else if (state.canvas && context->default_query) {
                warm_launcher_surface();
            }
        }
        if (state.query_process == G_SUBPROCESS(source)) {
            g_clear_object(&state.query_process);
        }
    }
    if (error) g_error_free(error);
    g_free(output);
    g_free(error_output);
    delete context;
}

gboolean run_query(gpointer) {
    state.query_delay_source = 0;
    stop_query();
    ++state.query_serial;
    state.query_pending = true;
    state.query_failed = false;

    std::string query = gtk_entry_get_text(GTK_ENTRY(state.entry));
    std::replace(query.begin(), query.end(), ';', ' ');
    const std::string request = "desktopapplications;" + query + ";" +
                                std::to_string(kQueryLimit);
    GError* error = nullptr;
    state.query_process = g_subprocess_new(
        static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                      G_SUBPROCESS_FLAGS_STDERR_PIPE),
        &error, "elephant", "query", "--json", "--async=false",
        request.c_str(), nullptr);
    if (!state.query_process) {
        if (error) g_error_free(error);
        state.query_pending = false;
        state.query_failed = true;
        state.results.clear();
        invalidate_finished();
        gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
        return G_SOURCE_REMOVE;
    }
    auto* context = new QueryContext{state.query_serial, query.empty()};
    g_subprocess_communicate_utf8_async(state.query_process, nullptr, nullptr,
                                        query_finished, context);
    return G_SOURCE_REMOVE;
}

void schedule_query(guint delay_ms) {
    if (state.query_delay_source) g_source_remove(state.query_delay_source);
    state.query_delay_source = g_timeout_add(delay_ms, run_query, nullptr);
}

void ensure_animation();
void show_popup();

#include "notification_gtk.hpp"
#include "availability_gtk.hpp"

namespace startup_prompt {
notice::Card card;

void show() {
    if (state.startup_answered || card.window || systemd_autostart_enabled() ||
        g_file_test(autostart_path().c_str(), G_FILE_TEST_EXISTS)) return;
    auto* monitor = kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!monitor) return;
    GdkRectangle area{};
    gdk_monitor_get_workarea(monitor, &area);
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    auto* yes = availability::make_button("Yes");
    auto* no = availability::make_button("No");
    for (auto* button : {yes, no}) {
        gtk_box_pack_start(GTK_BOX(buttons), button, TRUE, TRUE, 0);
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton*, gpointer enabled) {
            if (enabled && !set_launcher_autostart(true)) {
                card.title = "Could not enable startup";
                gtk_widget_queue_draw(card.window);
                return;
            }
            state.startup_answered = true;
            save_settings();
            card.slide(false);
        }), GINT_TO_POINTER(button == yes));
    }
    card.layout = notice::Layout::wide;
    card.title = "Start Kalwer when you sign in?";
    card.progress = 0;
    notice::open_top_card(card, monitor, area, buttons, notice::Content::buttons);
    card.slide(true);
    g_signal_connect(card.window, "key-press-event",
        G_CALLBACK(+[](GtkWidget*, GdkEventKey* event, gpointer) -> gboolean {
            if (event->keyval != GDK_KEY_Escape) return FALSE;
            card.slide(false);
            return TRUE;
        }), nullptr);
    g_signal_connect(card.window, "delete-event",
        G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer) -> gboolean {
            card.slide(false);
            return TRUE;
        }), nullptr);
}
}

namespace launcher_notice {
notice::Card card;
guint hide_source = 0;

void close() {
    if (hide_source) g_source_remove(std::exchange(hide_source, 0));
    card.close();
}

void show(const char* text) {
    auto* monitor = kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!monitor) return;
    close();
    GdkRectangle area{};
    gdk_monitor_get_workarea(monitor, &area);
    card.layout = notice::Layout::wide;
    card.title = text;
    card.progress = 0;
    notice::open_top_card(card, monitor, area, nullptr, notice::Content::passive);
    card.slide(true);
    hide_source = g_timeout_add(5500, +[](gpointer) -> gboolean {
        hide_source = 0;
        card.slide(false);
        return G_SOURCE_REMOVE;
    }, nullptr);
}
}


GSocketService* sudo_prompt_service = nullptr;

void finish_hide_kalwer() {
    state.closing = false;
    if ((state.resident || notice::timer.source || sudo_prompt_service) && state.window) {
        gtk_widget_hide(state.window);
    } else if (state.app) {
        g_application_quit(G_APPLICATION(state.app));
    }
}

void hide_kalwer() {
    if (state.closing) return;
    startup_prompt::card.close();
    launcher_notice::close();
    stop_query();
    if (state.query_delay_source) {
        g_source_remove(state.query_delay_source);
        state.query_delay_source = 0;
    }
    if (state.window && gtk_widget_get_visible(state.window)) {
        state.hidden_us = g_get_monotonic_time();
    }
    state.closing = true;
    state.opening = false;
    state.reveal_visual = 1.0;
    state.closing_us = g_get_monotonic_time();
    ensure_animation();
}

namespace sudo_prompt {
notice::Card card;
GtkWidget* password = nullptr;
GSocketConnection* connection = nullptr;
GSource* disconnect_source = nullptr;
guint hide_source = 0;
std::string directory, socket_path;

void stop_hide_timer() {
    if (hide_source) g_source_remove(hide_source);
    hide_source = 0;
}

void close(bool submit, bool dismiss = true) {
    if (disconnect_source) {
        g_source_destroy(disconnect_source);
        g_clear_pointer(&disconnect_source, g_source_unref);
    }
    if (connection && submit) {
        auto* output = g_io_stream_get_output_stream(G_IO_STREAM(connection));
        const char* text = gtk_entry_get_text(GTK_ENTRY(password));
        if (g_output_stream_write_all(output, text, std::strlen(text), nullptr, nullptr, nullptr))
            g_output_stream_write_all(output, "\n", 1, nullptr, nullptr, nullptr);
    }
    if (connection) {
        g_io_stream_close(G_IO_STREAM(connection), nullptr, nullptr);
        g_clear_object(&connection);
    }
    if (password) {
        gtk_entry_set_text(GTK_ENTRY(password), "");
        gtk_widget_set_sensitive(password, FALSE);
        if (state.window) gtk_window_set_accept_focus(GTK_WINDOW(state.window), TRUE);
    }
    if (dismiss && password) card.slide(false);
    else card.close();
    password = nullptr;
    if (dismiss) hide_kalwer();
}

void show(GSocketConnection* peer, const char* prompt) {
    if (connection || !state.window || state.output_window) return;
    stop_hide_timer();
    if (state.closing || !gtk_widget_get_visible(state.window)) show_popup();
    auto* monitor = kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!monitor) return;
    GdkRectangle area{};
    gdk_monitor_get_workarea(monitor, &area);
    connection = G_SOCKET_CONNECTION(g_object_ref(peer));
    password = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(password), FALSE);
    gtk_entry_set_input_purpose(GTK_ENTRY(password), GTK_INPUT_PURPOSE_PASSWORD);
    gtk_entry_set_max_length(GTK_ENTRY(password), 1024);
    const char* label = !*prompt || g_str_has_prefix(prompt, "[sudo] password for ") ? "Password" : prompt;
    atk_object_set_name(gtk_widget_get_accessible(password), label);
    auto* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,kalwer::theme_css(
        "entry { background: transparent; color: #cfe3d2; border: 0; box-shadow: none; "
        "padding: 0; min-height: 18px; font-family: 'JetBrains Mono', monospace; font-size: 14px; "
        "letter-spacing: 4px; }").c_str(), -1, nullptr);
    gtk_style_context_add_provider(gtk_widget_get_style_context(password), GTK_STYLE_PROVIDER(css),
                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    g_signal_connect(password, "activate", G_CALLBACK(+[](GtkEntry*, gpointer) { close(true); }), nullptr);
    g_signal_connect(password, "key-press-event",
        G_CALLBACK(+[](GtkWidget*, GdkEventKey* event, gpointer) -> gboolean {
            if (event->keyval != GDK_KEY_Escape) return FALSE;
            close(false);
            return TRUE;
        }), nullptr);
    card.layout = state.notice_wide ? notice::Layout::wide : notice::Layout::compact;
    card.icon = "kalwer";
    card.title = label;
    card.progress = 0;
    gtk_window_set_accept_focus(GTK_WINDOW(state.window), FALSE);
    notice::open_top_card(card, monitor, area, password);
    card.slide(true);
    g_signal_connect(card.window, "delete-event",
        G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer) -> gboolean { close(false); return TRUE; }), nullptr);
    disconnect_source = g_socket_create_source(g_socket_connection_get_socket(connection),
                                               GIOCondition(G_IO_ERR | G_IO_HUP), nullptr);
    g_source_set_callback(disconnect_source, G_SOURCE_FUNC(+[](GSocket*, GIOCondition, gpointer) -> gboolean {
        close(false);
        return G_SOURCE_REMOVE;
    }), nullptr, nullptr);
    g_source_attach(disconnect_source, nullptr);
}

void cleanup() {
    stop_hide_timer();
    close(false, false);
    if (sudo_prompt_service) {
        g_socket_listener_close(G_SOCKET_LISTENER(sudo_prompt_service));
        g_clear_object(&sudo_prompt_service);
    }
    if (!socket_path.empty()) g_unlink(socket_path.c_str());
    if (!directory.empty()) g_rmdir(directory.c_str());
    socket_path.clear();
    directory.clear();
}

bool listen() {
    if (sudo_prompt_service) return true;
    gchar* private_dir = g_dir_make_tmp("kalwer-sudo.XXXXXX", nullptr);
    if (!private_dir) return false;
    directory = private_dir;
    g_free(private_dir);
    socket_path = directory + "/prompt";
    auto* address = g_unix_socket_address_new(socket_path.c_str());
    sudo_prompt_service = g_socket_service_new();
    const bool ready = g_socket_listener_add_address(G_SOCKET_LISTENER(sudo_prompt_service), address,
        G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, nullptr, nullptr, nullptr);
    g_object_unref(address);
    if (!ready) {
        cleanup();
        return false;
    }
    g_signal_connect(sudo_prompt_service, "incoming",
        G_CALLBACK(+[](GSocketService*, GSocketConnection* peer, GObject*, gpointer) -> gboolean {
            auto* input = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(peer)));
            g_data_input_stream_read_line_async(input, G_PRIORITY_DEFAULT, nullptr,
                +[](GObject* object, GAsyncResult* result, gpointer data) {
                    auto* peer = G_SOCKET_CONNECTION(data);
                    gchar* text = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(object),
                        result, nullptr, nullptr);
                    if (text) show(peer, text);
                    g_free(text);
                    g_object_unref(peer);
                }, g_object_ref(peer));
            g_object_unref(input);
            return TRUE;
        }), nullptr);
    return true;
}
}

CommandJob* find_job(const std::string& session) {
    const auto found = std::find_if(state.jobs.begin(), state.jobs.end(),
        [&](const CommandJob& job) { return job.session == session; });
    return found == state.jobs.end() ? nullptr : &*found;
}

bool tmux_session_exists(const std::string& session) {
    if (session.empty()) return false;
    gchar* argv[] = {
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("has-session"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(session.c_str()),
        nullptr,
    };
    gint status = 1;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH |
                                 G_SPAWN_STDOUT_TO_DEV_NULL |
                                 G_SPAWN_STDERR_TO_DEV_NULL),
        nullptr, nullptr, nullptr, nullptr, &status, &error);
    if (error) g_error_free(error);
    return spawned && g_spawn_check_wait_status(status, nullptr);
}

void kill_tmux_session(const std::string& session) {
    if (session.empty()) return;
    gchar* argv[] = {
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("kill-session"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(session.c_str()),
        nullptr,
    };
    GError* error = nullptr;
    g_spawn_async(nullptr, argv, nullptr,
                  static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH |
                                           G_SPAWN_STDOUT_TO_DEV_NULL |
                                           G_SPAWN_STDERR_TO_DEV_NULL),
                  nullptr, nullptr, nullptr, &error);
    if (error) g_error_free(error);
}

std::string create_command_job(const std::string& command, const std::string& elevated_command = {}) {
    const bool background = !elevated_command.empty();
    const std::string runtime_directory =
        std::string(g_get_user_runtime_dir()) + "/kalwer";
    if (g_mkdir_with_parents(runtime_directory.c_str(), 0700) != 0) return {};

    const std::string session = "kalwer-" + std::to_string(++state.command_serial) +
                                "-" + std::to_string(g_random_int());
    const std::string status_path = runtime_directory + "/" + session + ".status";
    const std::string background_path = runtime_directory + "/" + session + ".background";
    const std::string command_path = runtime_directory + "/" + session + ".command";
    if (background && !g_file_set_contents(background_path.c_str(), "1\n", -1, nullptr))
        return {};
    g_file_set_contents(command_path.c_str(), command.c_str(), -1, nullptr);

    gchar* quoted_command = g_shell_quote(command.c_str());
    gchar* quoted_invocation = g_shell_quote((background ? elevated_command : command).c_str());
    gchar* quoted_status = g_shell_quote(status_path.c_str());
    gchar* quoted_background = g_shell_quote(background_path.c_str());
    std::string environment;
    if (background) {
        // A detached session may reuse a tmux server from another display.
        for (const char* name : {"DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR",
                                 "XAUTHORITY", "DBUS_SESSION_BUS_ADDRESS", "GDK_BACKEND"}) {
            if (const char* value = g_getenv(name)) {
                gchar* quoted = g_shell_quote(value);
                environment += "export " + std::string(name) + "=" + quoted + "; ";
                g_free(quoted);
            } else {
                environment += "unset " + std::string(name) + "; ";
            }
        }
    }
    const std::string wrapper = environment +
        "kalwer_command=" + std::string(quoted_command) + "; "
        "( eval -- " + std::string(quoted_invocation) + " ); kalwer_status=$?; "
        "print -r -- $kalwer_status >| " + std::string(quoted_status) + "; "
        "if [[ -e " + std::string(quoted_background) + " ]]; then "
        "if (( kalwer_status == 0 )); then "
        "notify-send -a Kalwer -u low -i emblem-default "
        "'Kalwer command finished' \"$kalwer_command\\nexit 0\"; "
        "else notify-send -a Kalwer -u critical -i dialog-error "
        "'Kalwer command failed' \"$kalwer_command\\nexit $kalwer_status\"; fi; fi; "
        "if [[ ! -e " + std::string(quoted_background) + " ]]; then "
        "tmux set-option -p -t \"$TMUX_PANE\" remain-on-exit-format ''; "
        "tmux set-option -p -t \"$TMUX_PANE\" remain-on-exit on; "
        "else sleep 2.2; fi; exit $kalwer_status";
    g_free(quoted_command);
    g_free(quoted_invocation);
    g_free(quoted_status);
    g_free(quoted_background);

    gchar* argv[] = {
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("new-session"),
        const_cast<gchar*>("-d"),
        const_cast<gchar*>("-s"),
        const_cast<gchar*>(session.c_str()),
        const_cast<gchar*>("-c"),
        const_cast<gchar*>(g_get_home_dir()),
        const_cast<gchar*>("/usr/bin/zsh"),
        const_cast<gchar*>("-lc"),
        const_cast<gchar*>(wrapper.c_str()),
        nullptr,
    };
    gint status = 1;
    gchar* error_output = nullptr;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH |
                                 G_SPAWN_STDOUT_TO_DEV_NULL),
        nullptr, nullptr, nullptr, &error_output, &status, &error);
    const bool okay = spawned && g_spawn_check_wait_status(status, nullptr);
    if (error) g_error_free(error);
    g_free(error_output);
    if (!okay) {
        g_unlink(command_path.c_str());
        if (background) g_unlink(background_path.c_str());
        return {};
    }

    gchar* option_argv[] = {
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("set-option"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(session.c_str()),
        const_cast<gchar*>("status"),
        const_cast<gchar*>("off"),
        const_cast<gchar*>(";"),
        const_cast<gchar*>("set-option"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(session.c_str()),
        const_cast<gchar*>("mouse"),
        const_cast<gchar*>("on"),
        nullptr,
    };
    g_spawn_sync(nullptr, option_argv, nullptr,
                 static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH |
                                          G_SPAWN_STDOUT_TO_DEV_NULL |
                                          G_SPAWN_STDERR_TO_DEV_NULL),
                 nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);

    state.jobs.push_back({session, command, status_path, background_path, background});
    return session;
}

bool read_job_status(const std::string& session, int& exit_status) {
    CommandJob* job = find_job(session);
    if (!job) return false;
    gchar* contents = nullptr;
    gsize length = 0;
    if (!g_file_get_contents(job->status_path.c_str(), &contents, &length, nullptr)) {
        return false;
    }
    char* end = nullptr;
    const long value = std::strtol(contents, &end, 10);
    const bool parsed = end && end != contents;
    g_free(contents);
    if (parsed) exit_status = static_cast<int>(value);
    return parsed;
}

gboolean output_animation_tick(GtkWidget*, GdkFrameClock*, gpointer);

double output_elapsed_ms() {
    if (state.output_closing) return std::max(0.0, state.output_close_origin -
        (g_get_monotonic_time() - state.output_closed_us) / 1000.0);
    return (g_get_monotonic_time() - state.output_opened_us) / 1000.0;
}

void close_output_and_kalwer() {
    if (!state.output_window) { hide_kalwer(); return; }
    if (state.output_closing) return;
    if(state.output_files)kalwer::media::pause_under(state.output_content);
    if (state.output_game) kalwer::games::canvas_game(state.output_game)->focus(false);
    if (state.output_fred) kalwer::fred_popup::focus(state.output_fred, false);
    state.output_close_origin = std::min(output_elapsed_ms(),
        state.popup_line_ms + 170.0 + state.popup_expand_ms);
    if (state.output_content) {
        gtk_widget_get_allocation(state.output_content, &state.output_snapshot_bounds);
        const auto& bounds = state.output_snapshot_bounds;
        state.output_snapshot = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
            std::max(1, bounds.width), std::max(1, bounds.height));
        cairo_t* cr = cairo_create(state.output_snapshot);
        gtk_widget_draw(state.output_content, cr); cairo_destroy(cr);
        // Allocation coordinates may be relative to an intermediate GDK window.
        gtk_widget_translate_coordinates(state.output_content, state.output_canvas, 0, 0,
            &state.output_snapshot_bounds.x, &state.output_snapshot_bounds.y);
        gtk_widget_set_opacity(state.output_content, 0);
        gtk_widget_set_sensitive(state.output_content, FALSE);
    }
    state.output_closing = true; state.output_closed_us = g_get_monotonic_time();
    if (state.output_animation_source) gtk_widget_remove_tick_callback(state.output_canvas, state.output_animation_source);
    state.output_animation_source = gtk_widget_add_tick_callback(state.output_canvas, output_animation_tick, nullptr, nullptr);
}

void mark_output_interaction() {
    state.output_interacted = true;
    if (state.output_close_source) {
        g_source_remove(state.output_close_source);
        state.output_close_source = 0;
    }
    if (state.output_finished && state.output_status) {
        std::string status = "EXIT " + std::to_string(state.output_exit_status) + " · PIN";
        gtk_label_set_text(GTK_LABEL(state.output_status), status.c_str());
    }
}

gboolean close_output_timeout(gpointer);

void schedule_output_close() {
    if (state.output_finished && !state.output_interacted && !state.output_hovered &&
        !state.output_closing && !state.output_close_source) {
        state.output_close_source = g_timeout_add(
            static_cast<guint>(std::max(1.0, state.output_close_ms)),
            close_output_timeout, nullptr);
    }
}

gboolean on_output_crossing(GtkWidget*, GdkEventCrossing* event, gpointer) {
    if (event->detail == GDK_NOTIFY_INFERIOR) return FALSE;
    state.output_hovered = event->type == GDK_ENTER_NOTIFY;
    if (state.output_hovered && state.output_close_source) {
        g_source_remove(state.output_close_source);
        state.output_close_source = 0;
    }
    schedule_output_close();
    return FALSE;
}

void mark_output_finished(int exit_status) {
    if (state.output_finished) return;
    state.output_finished = true;
    state.output_exit_status = exit_status;
    if (state.output_status) {
        const std::string label = "EXIT " + std::to_string(exit_status) +
            (state.output_interacted ? " · PIN" : " · AUTO");
        gtk_label_set_text(GTK_LABEL(state.output_status), label.c_str());
    }
    schedule_output_close();
}

gboolean poll_output_status(gpointer) {
    if (!state.output_window || state.output_session.empty()) {
        state.output_status_source = 0;
        return G_SOURCE_REMOVE;
    }
    int exit_status = 0;
    if (read_job_status(state.output_session, exit_status)) {
        mark_output_finished(exit_status);
        state.output_status_source = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

gboolean close_output_timeout(gpointer) {
    state.output_close_source = 0;
    if (!state.output_interacted && !state.output_hovered) close_output_and_kalwer();
    return G_SOURCE_REMOVE;
}

gboolean on_output_draw(GtkWidget* widget, cairo_t* cr, gpointer) {
    const int width=gtk_widget_get_allocated_width(widget),canvas_height=gtk_widget_get_allocated_height(widget);
    const double elapsed = output_elapsed_ms();
    const double detach_start = state.popup_line_ms + 25.0;
    const double unfold_start = detach_start + 145.0;
    const double line_progress = ease_out_cubic_cpu(elapsed / state.popup_line_ms);
    const double detach_progress = ease_out_cubic_cpu((elapsed - detach_start) / 120.0);
    const double unfold_progress = ease_out_cubic_cpu(
        (elapsed - unfold_start) / state.popup_expand_ms);
    const auto reveal_offset = state.output_files && !state.output_closing
        ? kalwer::popup_reveal_offset(GTK_WINDOW(state.output_window)) : GdkPoint{};
    const double origin_x = std::clamp<double>(reveal_offset.x, 0.0, std::max(0.0, width - 8.0));
    const double origin_y = std::clamp<double>(18.0 + reveal_offset.y, 0.0, canvas_height - 1.0);
    const double line_start = std::lerp(origin_x, 18.0, detach_progress);
    const double line_end = std::lerp(origin_x, width - 8.0, line_progress);
    const double hinge_y = std::lerp(origin_y, 18.0, detach_progress);

    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    theme_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    const bool signal = kalwer::appearance.uses_signal_geometry();
    if (unfold_progress > 0.0) {
        const double height = 2.0 + (canvas_height - hinge_y - 8.0) * unfold_progress;
        cairo_rectangle(cr, line_start, hinge_y, width - line_start - 8.0,
                        height);
        theme_source_rgba(cr, 0.0, 0.075, 0.043, state.output_game ? .08 : .975);
        if (state.output_command == "/memes") {
            static const auto surface = [] {
                auto* image = cairo_image_surface_create(CAIRO_FORMAT_RGB24,
                    kalwer::dither_press::width, kalwer::dither_press::height);
                std::memcpy(cairo_image_surface_get_data(image), kalwer::dither_press::background.data(),
                            sizeof(kalwer::dither_press::background));
                cairo_surface_mark_dirty(image);
                return std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)>(
                    image, cairo_surface_destroy);
            }();
            cairo_save(cr);
            cairo_clip_preserve(cr);
            cairo_translate(cr, line_start, hinge_y);
            cairo_scale(cr, (width - line_start - 8.0) / kalwer::dither_press::width,
                        (canvas_height - hinge_y - 6.0) / kalwer::dither_press::height);
            cairo_set_source_surface(cr, surface.get(), 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
            cairo_paint(cr);
            cairo_restore(cr);
        } else if (state.output_files) {
            cairo_new_path(cr);
            kalwer::files::surface_mask.paint(cr, line_start, hinge_y, width - line_start - 8.0, height);
            cairo_rectangle(cr, line_start, hinge_y, width - line_start - 8.0, height);
        } else {
            cairo_fill_preserve(cr);
        }
        if (kalwer::appearance.press()) {
            cairo_new_path(cr);
            const SignalPaint paint{cr};
            paint(line_start,hinge_y,width-line_start-8,2,0x86ee76);
            paint(line_start,hinge_y,2,height,0x86ee76);
            paint(width-9,hinge_y,1,height,0x216c41);
            paint(line_start,hinge_y+height-1,width-line_start-8,1,0x216c41);
        } else if (signal) {
            cairo_new_path(cr);
            kalwer::signal_geometry::popup(SignalPaint{cr}, line_start, hinge_y,
                                           width - line_start - 8, height);
        } else {
            cairo_set_line_width(cr, state.output_game ? 2.0 : 1.5);
            theme_source_rgba(cr, 0.46, 0.82, 0.57, 1.0);
            cairo_stroke(cr);
        }
    }

    if (!signal || unfold_progress <= 0.0) {
        cairo_set_line_width(cr, 2.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        theme_source_rgba(cr, 0.46, 0.82, 0.57, 0.96);
        cairo_move_to(cr, line_start, hinge_y);
        cairo_line_to(cr, line_end, hinge_y);
        cairo_stroke(cr);
    }
    if (state.output_closing && state.output_snapshot && unfold_progress > 0) {
        cairo_save(cr);
        cairo_translate(cr, state.output_snapshot_bounds.x,
            hinge_y + (state.output_snapshot_bounds.y - hinge_y) * unfold_progress);
        cairo_scale(cr, 1, unfold_progress);
        cairo_set_source_surface(cr, state.output_snapshot, 0, 0); cairo_paint(cr);
        cairo_restore(cr);
    }
    return FALSE;
}

gboolean output_animation_tick(GtkWidget*, GdkFrameClock*, gpointer) {
    const double elapsed = output_elapsed_ms();
    if (state.output_closing) {
        if (elapsed <= 0) {
            state.output_animation_source = 0;
            gtk_widget_destroy(state.output_window);
            return G_SOURCE_REMOVE;
        }
        gtk_widget_queue_draw(state.output_canvas);
        return G_SOURCE_CONTINUE;
    }
    const double unfold_start = state.popup_line_ms + 170.0;
    if (state.output_files && elapsed >= unfold_start && gtk_widget_get_visible(state.window)) {
        state.hidden_us = g_get_monotonic_time();
        gtk_widget_hide(state.window);
    }
    if (state.output_canvas) gtk_widget_queue_draw(state.output_canvas);
    if (state.output_content) {
        const double unfold = ease_out_cubic_cpu(
            (elapsed - unfold_start) / state.popup_expand_ms);
        const int content_height = std::max(
            1, static_cast<int>(((state.output_files?430:kOutputHeight) - 33.0) * unfold));
        gtk_widget_set_size_request(state.output_content, -1, content_height);
        gtk_widget_set_opacity(state.output_content, unfold > 0.0 ? 1.0 : 0.0);
    }
    const double expansion_finished = unfold_start + state.popup_expand_ms + 40.0;
    const bool move_to_corner = state.output_files || state.output_game || state.output_fred;
    kalwer::animate_popup_position(GTK_WINDOW(state.output_window),
        kalwer::popup_corner_progress(elapsed, expansion_finished, move_to_corner));
    const double animation_finished = expansion_finished + (move_to_corner ? 420.0 : 0.0);
    if (elapsed < animation_finished) {
        return G_SOURCE_CONTINUE;
    }

    state.output_animation_source = 0;
    if (state.output_content) gtk_widget_set_opacity(state.output_content, 1.0);
    if (state.output_terminal) gtk_widget_grab_focus(state.output_terminal);
    return G_SOURCE_REMOVE;
}

void copy_output(GtkButton*, gpointer);
void background_current_job(GtkButton*, gpointer);
void continue_in_ghostty(GtkButton*, gpointer);

void open_multiline_editor(bool terminal=false);
gboolean on_output_key(GtkWidget*, GdkEventKey* event, gpointer) {
    if(state.output_files && state.output_command != "/ytdownload" && kalwer::files::key(event))return TRUE;
    if(state.output_terminal && gtk_window_get_focus(GTK_WINDOW(state.output_window))==state.output_terminal && event->keyval==GDK_KEY_Return && (event->state&GDK_SHIFT_MASK)){open_multiline_editor(true);return TRUE;}
    if (event->keyval == GDK_KEY_Escape) {
        close_output_and_kalwer();
        return TRUE;
    }
    if (state.output_fred) {
        if (!state.output_closing) kalwer::fred_popup::key(state.output_fred, event->keyval, true);
        return TRUE;
    }
    if (state.output_game) {
        if (state.output_closing) return TRUE;
        int k=event->keyval==GDK_KEY_Left?1:event->keyval==GDK_KEY_Right?2:event->keyval==GDK_KEY_Up?3:event->keyval==GDK_KEY_Down?4:event->keyval==GDK_KEY_Return?13:event->keyval==GDK_KEY_Control_L || event->keyval==GDK_KEY_Control_R?17:gdk_keyval_to_unicode(gdk_keyval_to_lower(event->keyval));
        kalwer::games::canvas_game(state.output_game)->key(k);
        gtk_widget_queue_draw(state.output_game); return TRUE;
    }
    if ((event->state & GDK_CONTROL_MASK) && (event->state & GDK_SHIFT_MASK)) {
        if (event->keyval == GDK_KEY_B || event->keyval == GDK_KEY_b) {
            background_current_job(nullptr, nullptr);
            return TRUE;
        }
        if (event->keyval == GDK_KEY_G || event->keyval == GDK_KEY_g) {
            continue_in_ghostty(nullptr, nullptr);
            return TRUE;
        }
        if (event->keyval == GDK_KEY_C || event->keyval == GDK_KEY_c) {
            copy_output(nullptr, nullptr);
            return TRUE;
        }
    }
    mark_output_interaction();
    return FALSE;
}

gboolean on_output_pointer(GtkWidget*, GdkEvent*, gpointer) {
    mark_output_interaction();
    return FALSE;
}

void copy_output(GtkButton*, gpointer) {
    if (state.output_text) {
        GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.output_text));
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        gchar* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
        g_free(text);
        return;
    }
    if (!state.output_terminal) return;
    mark_output_interaction();
    char* output = vte_terminal_get_text_format(
        VTE_TERMINAL(state.output_terminal), VTE_FORMAT_TEXT);
    if (!output) return;
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(clipboard, output, -1);
    gtk_clipboard_store(clipboard);
    g_free(output);
    if (state.output_status) {
        gtk_label_set_text(GTK_LABEL(state.output_status), "COPIED · PIN");
    }
}

void output_child_exited(VteTerminal*, gint status, gpointer) {
    if (!state.output_window || state.output_finished) return;
    int command_status = 0;
    if (read_job_status(state.output_session, command_status)) {
        mark_output_finished(command_status);
    } else if (!tmux_session_exists(state.output_session)) {
        mark_output_finished(WIFEXITED(status) ? WEXITSTATUS(status) : status);
    }
}

void output_spawned(VteTerminal* terminal, GPid, GError* error, gpointer) {
    if (!error) return;
    const std::string message = std::string("kalwer: ") + error->message + "\r\n";
    vte_terminal_feed(terminal, message.c_str(), -1);
    if (state.output_status) {
        gtk_label_set_text(GTK_LABEL(state.output_status), "FAILED · 2s");
    }
    mark_output_finished(127);
}

void mark_current_job_background() {
    CommandJob* job = find_job(state.output_session);
    if (!job) return;
    g_file_set_contents(job->background_path.c_str(), "1\n", -1, nullptr);
    job->background = true;
}

void background_current_job(GtkButton*, gpointer) {
    if (state.output_session.empty()) return;
    mark_current_job_background();
    state.output_keep_session = !state.output_finished;
    close_output_and_kalwer();
}

void continue_in_ghostty(GtkButton*, gpointer) {
    if (state.output_session.empty()) return;
    mark_current_job_background();
    gchar* argv[] = {
        const_cast<gchar*>("ghostty"),
        const_cast<gchar*>("-e"),
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("attach-session"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(state.output_session.c_str()),
        nullptr,
    };
    GError* error = nullptr;
    const gboolean spawned = g_spawn_async(
        g_get_home_dir(), argv, nullptr, G_SPAWN_SEARCH_PATH,
        nullptr, nullptr, nullptr, &error);
    if (error) g_error_free(error);
    if (!spawned) return;
    state.output_keep_session = true;
    close_output_and_kalwer();
}

void output_destroyed(GtkWidget*, gpointer) {
    if (state.output_animation_source && state.output_canvas) {
        gtk_widget_remove_tick_callback(state.output_canvas, state.output_animation_source);
    }
    if (state.output_close_source) g_source_remove(state.output_close_source);
    if (state.output_status_source) g_source_remove(state.output_status_source);
    const std::string session = state.output_session;
    const bool keep_session = state.output_keep_session;
    state.output_animation_source = 0;
    state.output_close_source = 0;
    state.output_status_source = 0;
    state.output_window = nullptr;
    state.output_closing = false;
    if (state.output_snapshot) { cairo_surface_destroy(state.output_snapshot); state.output_snapshot = nullptr; }
    state.output_canvas = nullptr;
    state.output_content = nullptr;
    state.output_terminal = nullptr;
    state.output_text = nullptr;
    state.output_game = nullptr;
    state.output_fred = nullptr;
    state.output_updates = false;
    state.output_files = false;
    state.output_status = nullptr;
    state.output_session.clear();
    state.output_command.clear();
    state.output_keep_session = false;
    if (!keep_session && !session.empty()) kill_tmux_session(session);
    hide_kalwer();
}

void open_popup(const kalwer::PopupDocument& document, const std::string& session = {}, std::optional<kalwer::games::Kind> game = std::nullopt, bool fred = false, bool files=false) {
    if (state.output_window) return;
    state.output_files=files;
    const bool terminal = !session.empty();
    const std::string& command = document.title;
    state.output_interacted = false;
    state.output_hovered = false;
    state.output_finished = false;
    state.output_exit_status = 0;
    state.output_session = session;
    state.output_command = command;
    state.output_keep_session = false;
    state.output_opened_us = g_get_monotonic_time();

    state.output_window = gtk_application_window_new(state.app);
    // Retain the title for existing rules; placement is handled by the app.
    gtk_window_set_title(GTK_WINDOW(state.output_window),
                         command == "/ytdownload" ? "Kalwer Video Download" : "Kalwer Command Output");
    gtk_window_set_default_size(GTK_WINDOW(state.output_window), fred ? kalwer::fred_popup::width : files?480:kOutputWidth, fred ? kalwer::fred_popup::height : files?430:kOutputHeight);
    gtk_window_set_resizable(GTK_WINDOW(state.output_window), FALSE);
    gtk_window_set_decorated(GTK_WINDOW(state.output_window), FALSE);
    kalwer::place_output_popup(GTK_WINDOW(state.output_window), GTK_WINDOW(state.window),
        static_cast<int>(kSearchX + kSearchWidth),
        static_cast<int>(kSearchY + search_height() / 2.0 - 18.0));
    gtk_window_set_keep_above(GTK_WINDOW(state.output_window), TRUE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(state.output_window), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(state.output_window), TRUE);
    gtk_widget_set_app_paintable(state.output_window, TRUE);
    if (GdkVisual* visual = gdk_screen_get_rgba_visual(
            gtk_widget_get_screen(state.output_window))) {
        gtk_widget_set_visual(state.output_window, visual);
    }

    if(fred) {
        state.output_fred=kalwer::fred_popup::create(state.output_window,[]{
            double elapsed=output_elapsed_ms();return std::array<double,3>{ease_out_cubic_cpu(elapsed/state.popup_line_ms),ease_out_cubic_cpu((elapsed-state.popup_line_ms-25)/120),ease_out_cubic_cpu((elapsed-state.popup_line_ms-170)/state.popup_expand_ms)};
        },[]{close_output_and_kalwer();});
        state.output_canvas=state.output_fred;
        gtk_container_add(GTK_CONTAINER(state.output_window),state.output_fred);
        g_signal_connect(state.output_window,"key-press-event",G_CALLBACK(on_output_key),nullptr);
        g_signal_connect(state.output_window,"key-release-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* e,gpointer)->gboolean {
            if(state.output_fred)kalwer::fred_popup::key(state.output_fred,e->keyval,false);
            return TRUE;
        }),nullptr);
        g_signal_connect(state.output_window,"delete-event",G_CALLBACK(+[](GtkWidget*,GdkEvent*,gpointer)->gboolean{close_output_and_kalwer();return TRUE;}),nullptr);
        g_signal_connect(state.output_window,"destroy",G_CALLBACK(output_destroyed),nullptr);
        gtk_widget_show_all(state.output_window);gtk_window_present(GTK_WINDOW(state.output_window));gtk_widget_grab_focus(state.output_fred);
        state.output_animation_source=gtk_widget_add_tick_callback(state.output_canvas,output_animation_tick,nullptr,nullptr);
        return;
    }
    if(game){
        state.output_game=kalwer::games::create_game_canvas(state.output_window,*game,[]{
            double elapsed=output_elapsed_ms();return std::array<double,3>{ease_out_cubic_cpu(elapsed/state.popup_line_ms),ease_out_cubic_cpu((elapsed-state.popup_line_ms-25)/120),ease_out_cubic_cpu((elapsed-state.popup_line_ms-170)/state.popup_expand_ms)};
        },[]{close_output_and_kalwer();});
        state.output_canvas=state.output_game;gtk_container_add(GTK_CONTAINER(state.output_window),state.output_game);
        g_signal_connect(state.output_window,"key-release-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,gpointer)->gboolean {
        if(!state.output_game)return FALSE;
        int k=event->keyval==GDK_KEY_Left?1:event->keyval==GDK_KEY_Right?2:event->keyval==GDK_KEY_Up?3:event->keyval==GDK_KEY_Down?4:event->keyval==GDK_KEY_Return?13:event->keyval==GDK_KEY_Control_L || event->keyval==GDK_KEY_Control_R?17:gdk_keyval_to_unicode(gdk_keyval_to_lower(event->keyval));
        kalwer::games::canvas_game(state.output_game)->release(k);return TRUE;
    }),nullptr);
    g_signal_connect(state.output_window,"key-press-event",G_CALLBACK(on_output_key),nullptr);
        g_signal_connect(state.output_window,"delete-event",G_CALLBACK(+[](GtkWidget*,GdkEvent*,gpointer)->gboolean{close_output_and_kalwer();return TRUE;}),nullptr);
        g_signal_connect(state.output_window,"destroy",G_CALLBACK(output_destroyed),nullptr);
        gtk_widget_show_all(state.output_window);gtk_window_present(GTK_WINDOW(state.output_window));gtk_widget_grab_focus(state.output_game);
        state.output_animation_source=gtk_widget_add_tick_callback(state.output_canvas,output_animation_tick,nullptr,nullptr);return;
    }
    GtkWidget* overlay = gtk_overlay_new();
    state.output_canvas = gtk_drawing_area_new();
    gtk_widget_set_size_request(state.output_canvas, files?480:kOutputWidth, files?430:kOutputHeight);
    gtk_container_add(GTK_CONTAINER(overlay), state.output_canvas);

    state.output_content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(state.output_content, files?"kalwer-file-shell":game ? "kalwer-game-content" : "kalwer-output-content");
    gtk_widget_set_halign(state.output_content, GTK_ALIGN_FILL);
    gtk_widget_set_valign(state.output_content, GTK_ALIGN_START);
    gtk_widget_set_margin_start(state.output_content, 19);
    gtk_widget_set_margin_end(state.output_content, 9);
    gtk_widget_set_margin_top(state.output_content, 24);
    gtk_widget_set_margin_bottom(state.output_content, 9);
    gtk_widget_set_opacity(state.output_content, 0.0);
    gtk_widget_set_size_request(state.output_content, -1, 1);

    GtkWidget* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_widget_set_name(header, "kalwer-output-header");
    if (kalwer::appearance.uses_signal_geometry())
        gtk_style_context_add_class(gtk_widget_get_style_context(header), "signal-geometry");
    GtkWidget* title = gtk_label_new(ellipsize_utf8((terminal ? "> " : "") + command, 24).c_str());
    gtk_widget_set_name(title, "kalwer-output-title");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(title), 13);
    gtk_widget_set_tooltip_text(title, command.c_str());
    state.output_status = gtk_label_new(terminal ? "RUNNING" : "TEXT");
    GtkWidget* copy = gtk_button_new_with_label("COPY");
    GtkWidget* ghostty = gtk_button_new_with_label("GHOST");
    GtkWidget* background_button = gtk_button_new_with_label("BG");
    GtkWidget* close = gtk_button_new_with_label("×");
    gtk_widget_set_tooltip_text(copy, "Copy output (Ctrl+Shift+C)");
    gtk_widget_set_tooltip_text(ghostty, "Continue in Ghostty (Ctrl+Shift+G)");
    gtk_widget_set_tooltip_text(background_button, "Run in background (Ctrl+Shift+B)");
    gtk_style_context_add_class(gtk_widget_get_style_context(copy), "kalwer-output-button");
    gtk_style_context_add_class(gtk_widget_get_style_context(ghostty), "kalwer-output-button");
    gtk_style_context_add_class(gtk_widget_get_style_context(background_button), "kalwer-output-button");
    gtk_style_context_add_class(gtk_widget_get_style_context(close), "kalwer-output-button");
    gtk_box_pack_start(GTK_BOX(header), title, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(header), state.output_status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), ghostty, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), background_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), close, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(state.output_content),header,FALSE,FALSE,0);

    if(files) {
        auto browser=document.title=="/ytdownload" ? kalwer::video_download::create(state.output_window,state.download_server,document.body,[]{close_output_and_kalwer();}) : (document.title=="/memes"||document.title=="/binup")?kalwer::services::create(state.output_window,document.title=="/memes",[]{close_output_and_kalwer();}):kalwer::files::create(state.output_window,document.body,[]{close_output_and_kalwer();});
        gtk_box_pack_start(GTK_BOX(state.output_content),browser,TRUE,TRUE,0);
    } else if (terminal) {
    state.output_terminal = vte_terminal_new();
    PangoFontDescription* font =
        pango_font_description_from_string(kalwer::appearance.press() ? "IBM Plex Mono 9" : "JetBrainsMono Nerd Font 9");
    vte_terminal_set_font(VTE_TERMINAL(state.output_terminal), font);
    pango_font_description_free(font);
    const bool signal = kalwer::appearance.uses_signal_geometry();
    auto rgba=[](unsigned c){return GdkRGBA{(c>>16)/255.,((c>>8)&255)/255.,(c&255)/255.,1};};
    const auto& palette=kalwer::themes[kalwer::windows_theme];
    const GdkRGBA foreground = kalwer::appearance.windows() ? rgba(palette.text) : kalwer::appearance.press() ? GdkRGBA{244/255.,241/255.,217/255.,1} : signal ? GdkRGBA{249 / 255., 241 / 255., 235 / 255., 1}
                                     : GdkRGBA{.81, .89, .82, 1};
    const GdkRGBA background = kalwer::appearance.windows() ? rgba(palette.background) : kalwer::appearance.press() ? GdkRGBA{3/255.,28/255.,16/255.,1} : signal ? GdkRGBA{17 / 255., 17 / 255., 17 / 255., 1}
                                     : GdkRGBA{0, .075, .043, 1};
    vte_terminal_set_colors(VTE_TERMINAL(state.output_terminal),
                            &foreground, &background, nullptr, 0);
    vte_terminal_set_scrollback_lines(VTE_TERMINAL(state.output_terminal), 5000);
    vte_terminal_set_mouse_autohide(VTE_TERMINAL(state.output_terminal), TRUE);
    gtk_widget_set_hexpand(state.output_terminal, TRUE);
    gtk_widget_set_vexpand(state.output_terminal, TRUE);
    gtk_box_pack_start(GTK_BOX(state.output_content), state.output_terminal, TRUE, TRUE, 0);
    } else if (game) {
        state.output_game = kalwer::games::create_game_canvas(state.output_window, *game);
        gtk_box_pack_start(GTK_BOX(state.output_content), state.output_game, TRUE, TRUE, 0);
    } else {
        state.output_text = gtk_text_view_new();
        gtk_text_view_set_editable(GTK_TEXT_VIEW(state.output_text), FALSE);
        gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(state.output_text), FALSE);
        gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(state.output_text), GTK_WRAP_WORD_CHAR);
        gtk_text_view_set_left_margin(GTK_TEXT_VIEW(state.output_text), 8);
        gtk_text_view_set_right_margin(GTK_TEXT_VIEW(state.output_text), 8);
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.output_text)), document.body.c_str(), -1);
        GtkWidget* scroller = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_container_add(GTK_CONTAINER(scroller), state.output_text);
        gtk_widget_set_vexpand(scroller, TRUE);
        gtk_box_pack_start(GTK_BOX(state.output_content), scroller, TRUE, TRUE, 0);
    }
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), state.output_content);
    gtk_container_add(GTK_CONTAINER(state.output_window), overlay);

    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,kalwer::theme_css(
        "#kalwer-file-content.kalwer-memes scrolledwindow, #kalwer-file-content.kalwer-memes viewport { background: transparent; }"
        "#kalwer-output-content { background: #00130b; border-radius: 0; }"
        "#kalwer-output-content textview, #kalwer-output-content textview text { background: #00130b; color: #cfe3d2; font-family: monospace; font-size: 11px; }"
        "#kalwer-game-content #kalwer-output-header { background: transparent; }"
        "#kalwer-output-header { background: #00130b; min-height: 29px; padding: 3px 4px; color: #cfe3d2; "
        "font-family: 'JetBrainsMono Nerd Font'; font-size: 8px; font-weight: bold; }"
        ".kalwer-output-button { min-width: 24px; min-height: 20px; padding: 0 5px; "
        "background: #002e18; color: #9ee8b4; border: 1px solid #75d191; "
        "border-radius: 3px; box-shadow: none; "
        "transition: background-color 90ms ease-out, color 90ms ease-out, "
        "border-color 90ms ease-out, box-shadow 90ms ease-out; }"
        ".kalwer-output-button:hover { background: #0e4726; color: #9ee8b4; "
        "border-color: #9ee8b4; box-shadow: inset 0 0 0 1px rgba(158,232,180,0.12); }"
        ".kalwer-output-button:active { background: #1f6b3e; color: #e8ffed; "
        "border-color: #9ee8b4; box-shadow: inset 0 2px 3px rgba(0,19,11,0.72); "
        "text-shadow: 0 1px rgba(0,19,11,0.85); }").append(
        " #kalwer-output-header.signal-geometry { background:#1e1419; border-radius:0;"
        " border-bottom:1px solid #66424a; }"
        " #kalwer-output-header.signal-geometry label { color:#ffe08a; }"
        " #kalwer-output-header.signal-geometry #kalwer-output-title { background:#ef5148;"
        " color:#140f12; padding:0 10px; font-family:sans-serif; font-size:11px; }"
        " #kalwer-output-header.signal-geometry button { border-radius:0; box-shadow:none;"
        " border:1px solid #66424a; }"
        " #kalwer-output-header.signal-geometry button:focus { border-color:#ffe08a; }").c_str(), -1, nullptr);
    gtk_style_context_add_provider_for_screen(
        gtk_widget_get_screen(state.output_window), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    g_signal_connect(state.output_canvas, "draw", G_CALLBACK(on_output_draw), nullptr);
    g_signal_connect(state.output_window, "key-press-event", G_CALLBACK(on_output_key), nullptr);
    if (terminal) {
    gtk_widget_add_events(state.output_window, GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(state.output_window, "enter-notify-event", G_CALLBACK(on_output_crossing), nullptr);
    g_signal_connect(state.output_window, "leave-notify-event", G_CALLBACK(on_output_crossing), nullptr);
    g_signal_connect(state.output_terminal, "button-press-event", G_CALLBACK(on_output_pointer), nullptr);
    g_signal_connect(state.output_terminal, "scroll-event", G_CALLBACK(on_output_pointer), nullptr);
    g_signal_connect(state.output_terminal, "child-exited", G_CALLBACK(output_child_exited), nullptr);
    }
    g_signal_connect(copy, "clicked", G_CALLBACK(copy_output), nullptr);
    g_signal_connect(ghostty, "clicked", G_CALLBACK(continue_in_ghostty), nullptr);
    g_signal_connect(background_button, "clicked", G_CALLBACK(background_current_job), nullptr);
    g_signal_connect(close, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) {
        close_output_and_kalwer();
    }), nullptr);
    g_signal_connect(state.output_window, "destroy", G_CALLBACK(output_destroyed), nullptr);

    state.output_opened_us = g_get_monotonic_time();
    gtk_widget_show_all(state.output_window);
    gtk_widget_set_visible(header,!files);
    gtk_widget_set_visible(copy, !game);
    if (game) gtk_label_set_text(GTK_LABEL(state.output_status), "GAME");
    gtk_widget_set_visible(ghostty, terminal);
    gtk_widget_set_visible(background_button, terminal);
    gtk_window_present(GTK_WINDOW(state.output_window));
    state.output_animation_source = gtk_widget_add_tick_callback(
        state.output_canvas, output_animation_tick, nullptr, nullptr);
    if (!terminal) { if(!files)gtk_widget_grab_focus(game ? state.output_game : state.output_text); return; }
    state.output_status_source = g_timeout_add(100, poll_output_status, nullptr);

    gchar* argv[] = {
        const_cast<gchar*>("tmux"),
        const_cast<gchar*>("attach-session"),
        const_cast<gchar*>("-t"),
        const_cast<gchar*>(state.output_session.c_str()),
        nullptr,
    };
    vte_terminal_spawn_async(
        VTE_TERMINAL(state.output_terminal), VTE_PTY_DEFAULT, g_get_home_dir(), argv,
        nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, -1, nullptr,
        output_spawned, nullptr);
}

void start_command_popup(const std::string& command, const std::string& existing_session = {}) {
    if (command.empty() || state.output_window) return;
    const std::string session = existing_session.empty() ? create_command_job(command) : existing_session;
    if (session.empty() || !tmux_session_exists(session)) return;
    if (!existing_session.empty()) {
        if (auto* job = find_job(session)) {
            g_unlink(job->background_path.c_str());
            job->background = false;
        }
    }
    open_popup({command, {}}, session);
}

void open_video_download(bool configure) {
    const auto input = std::string(gtk_entry_get_text(GTK_ENTRY(state.entry)));
    const auto argument = kalwer::video_download::argument(input);
    if (configure) {
        if (auto endpoint = kalwer::video_download::endpoint(argument)) {
            state.download_server = std::move(*endpoint);
            save_settings();
            launcher_notice::show("Download server saved.");
            return;
        }
        launcher_notice::show(kalwer::video_download::setup);
        return;
    }
    if (state.download_checking) return;
    state.download_checking = true;
    using Check = std::pair<std::string, std::string>;
    auto* task = g_task_new(nullptr, nullptr, +[](GObject*, GAsyncResult* result, gpointer) {
        state.download_checking = false;
        auto* task = G_TASK(result);
        const auto& check = *static_cast<const Check*>(g_task_get_task_data(task));
        const bool available = g_task_propagate_boolean(task, nullptr);
        if (!state.window || !gtk_widget_get_visible(state.window) || state.closing ||
            state.output_window || check.first != state.download_server + "health") return;
        if (!available) {
            launcher_notice::show(kalwer::video_download::unavailable);
            return;
        }
        open_popup({"/ytdownload", check.second}, {}, std::nullopt, false, true);
        stop_query();
        state.opening = state.closing = false;
    }, nullptr);
    g_task_set_task_data(task, new Check{state.download_server + "health",
        std::string(argument)},
        +[](gpointer data) { delete static_cast<Check*>(data); });
    g_task_run_in_thread(task, +[](GTask* task, gpointer, gpointer data, GCancellable*) {
        bool available = false;
        try {
            kalwer::services::Http http;
            available = http.request(static_cast<Check*>(data)->first, "GET", {}, {}, nullptr, 4)
                == kalwer::video_download::health_response;
        } catch (const std::exception&) {}
        g_task_return_boolean(task, available);
    });
    g_object_unref(task);
}

void dismiss_popup() {
    if (startup_prompt::card.window) startup_prompt::card.slide(false);
    else if (availability::choices) availability::close_picker();
    else if (sudo_prompt::password) sudo_prompt::close(false);
    else if (state.output_window) close_output_and_kalwer();
    else hide_kalwer();
}

std::string clean_field(std::string value) {
    std::replace(value.begin(), value.end(), ';', ' ');
    return value;
}

int most_recent_firefox_workspace() {
    gchar* output = nullptr;
    gchar* error_output = nullptr;
    gint exit_status = 0;
    gchar* argv[] = {
        const_cast<gchar*>("hyprctl"),
        const_cast<gchar*>("-j"),
        const_cast<gchar*>("clients"),
        nullptr,
    };
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &output, &error_output, &exit_status, &error);
    if (!spawned || exit_status != 0 || !output) {
        if (error) g_error_free(error);
        g_free(output);
        g_free(error_output);
        return -1;
    }

    int best_workspace = -1;
    gint64 best_history = G_MAXINT64;
    JsonParser* parser = json_parser_new();
    if (json_parser_load_from_data(parser, output, -1, &error)) {
        JsonNode* root = json_parser_get_root(parser);
        if (root && JSON_NODE_HOLDS_ARRAY(root)) {
            JsonArray* clients = json_node_get_array(root);
            for (guint index = 0; index < json_array_get_length(clients); ++index) {
                JsonObject* client = json_array_get_object_element(clients, index);
                const std::string window_class = ascii_lower(json_string(client, "class"));
                const std::string initial_class = ascii_lower(json_string(client, "initialClass"));
                if (window_class.find("firefox") == std::string::npos &&
                    initial_class.find("firefox") == std::string::npos) continue;
                if (!json_object_has_member(client, "workspace")) continue;
                JsonObject* workspace = json_object_get_object_member(client, "workspace");
                if (!workspace || !json_object_has_member(workspace, "id")) continue;
                const int workspace_id =
                    static_cast<int>(json_object_get_int_member(workspace, "id"));
                const gint64 history = json_object_has_member(client, "focusHistoryID")
                                            ? json_object_get_int_member(client, "focusHistoryID")
                                            : G_MAXINT32;
                if (workspace_id > 0 && history < best_history) {
                    best_history = history;
                    best_workspace = workspace_id;
                }
            }
        }
    }
    if (error) g_error_free(error);
    g_object_unref(parser);
    g_free(output);
    g_free(error_output);
    return best_workspace;
}

void open_google_in_firefox(const std::string& raw_query) {
    const std::string query = trim_copy(raw_query);
    const int workspace = most_recent_firefox_workspace();
    if (workspace > 0) {
        const std::string workspace_text = std::to_string(workspace);
        gchar* workspace_argv[] = {
            const_cast<gchar*>("hyprctl"),
            const_cast<gchar*>("dispatch"),
            const_cast<gchar*>("workspace"),
            const_cast<gchar*>(workspace_text.c_str()),
            nullptr,
        };
        GError* error = nullptr;
        g_spawn_sync(nullptr, workspace_argv, nullptr, G_SPAWN_SEARCH_PATH,
                     nullptr, nullptr, nullptr, nullptr, nullptr, &error);
        if (error) g_error_free(error);
    }

    gchar* escaped = g_uri_escape_string(query.c_str(), nullptr, TRUE);
    const std::string url = query.empty()
                                ? "https://www.google.com/"
                                : "https://www.google.com/search?q=" +
                                      std::string(escaped ? escaped : "");
    g_free(escaped);
    gchar* firefox_argv[] = {
        const_cast<gchar*>("firefox"),
        const_cast<gchar*>("--new-tab"),
        const_cast<gchar*>(url.c_str()),
        nullptr,
    };
    GError* error = nullptr;
    g_spawn_async(nullptr, firefox_argv, nullptr, G_SPAWN_SEARCH_PATH,
                  nullptr, nullptr, nullptr, &error);
    if (error) g_error_free(error);
    hide_kalwer();
}

class ExpressionParser {
public:
    explicit ExpressionParser(const std::string& source) : source_(source) {
        // Both decimal conventions share the same grammar; repeated separators remain invalid.
        std::replace(source_.begin(), source_.end(), ',', '.');
    }

    bool parse(double& value) {
        position_ = 0;
        valid_ = true;
        saw_binary_operator_ = false;
        value = expression();
        whitespace();
        return valid_ && position_ == source_.size() &&
               (saw_binary_operator_ || source_.find('.') != std::string::npos) &&
               std::isfinite(value);
    }

private:
    void whitespace() {
        while (position_ < source_.size() &&
               g_ascii_isspace(static_cast<guchar>(source_[position_]))) {
            ++position_;
        }
    }

    bool take(char character) {
        whitespace();
        if (position_ >= source_.size() || source_[position_] != character) return false;
        ++position_;
        return true;
    }

    double expression() {
        double value = term();
        while (valid_) {
            if (take('+')) {
                saw_binary_operator_ = true;
                value += term();
            } else if (take('-')) {
                saw_binary_operator_ = true;
                value -= term();
            } else {
                break;
            }
        }
        return value;
    }

    double term() {
        double value = unary();
        while (valid_) {
            if (take('*')) {
                saw_binary_operator_ = true;
                value *= unary();
            } else if (take('/')) {
                saw_binary_operator_ = true;
                const double divisor = unary();
                if (std::abs(divisor) < 1e-15) valid_ = false;
                else value /= divisor;
            } else if (take('%')) {
                saw_binary_operator_ = true;
                value = (value / 100.0) * unary();
            } else {
                break;
            }
        }
        return value;
    }

    double unary() {
        if (take('+')) return unary();
        if (take('-')) return -unary();
        return power();
    }

    double power() {
        double value = primary();
        if (take('^')) {
            saw_binary_operator_ = true;
            value = std::pow(value, unary());
        }
        return value;
    }

    double primary() {
        whitespace();
        bool square_root = false;
        if (source_.compare(position_, 4, "sqrt") == 0) {
            position_ += 4;
            square_root = true;
        } else if (source_.compare(position_, std::string("√").size(), "√") == 0) {
            position_ += std::string("√").size();
            square_root = true;
        }
        if (square_root) {
            saw_binary_operator_ = true;
            whitespace();
            double value = 0.0;
            if (take('(')) {
                value = expression();
                if (!take(')')) valid_ = false;
            } else {
                value = unary();
            }
            if (value < 0.0) {
                valid_ = false;
                return 0.0;
            }
            return std::sqrt(value);
        }
        if (take('(')) {
            const double value = expression();
            if (!take(')')) valid_ = false;
            return value;
        }
        if (position_ >= source_.size()) {
            valid_ = false;
            return 0.0;
        }
        char* end = nullptr;
        const char* start = source_.c_str() + position_;
        const double value = g_ascii_strtod(start, &end);
        if (!end || end == start) {
            valid_ = false;
            return 0.0;
        }
        position_ += static_cast<std::size_t>(end - start);
        return value;
    }

    std::string source_;
    std::size_t position_ = 0;
    bool valid_ = true;
    bool saw_binary_operator_ = false;
};

std::string format_number(double value) { return kalwer::calculator::number(value); }

bool simple_integer_fraction(const std::string& source, long long& numerator,
                             long long& denominator) {
    const std::size_t slash = source.find('/');
    if (slash == std::string::npos || source.find('/', slash + 1) != std::string::npos) {
        return false;
    }
    const std::string left = trim_copy(source.substr(0, slash));
    const std::string right = trim_copy(source.substr(slash + 1));
    if (left.empty() || right.empty()) return false;
    char* left_end = nullptr;
    char* right_end = nullptr;
    numerator = std::strtoll(left.c_str(), &left_end, 10);
    denominator = std::strtoll(right.c_str(), &right_end, 10);
    return left_end && *left_end == '\0' && right_end && *right_end == '\0' &&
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
        if (integral > static_cast<double>(std::numeric_limits<long long>::max() / 4)) {
            break;
        }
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

Result calculator_result(const std::string& value, const std::string& label) {
    Result result;
    result.identifier = value;
    result.text = kalwer::calculator::grouped(value);
    result.subtext = label + " · ENTER TO COPY";
    result.icon = "accessories-calculator";
    result.provider = "kalwer-calculator";
    result.action = "copy";
    return result;
}

std::vector<Result> calculator_results(const std::string& input) {
    double value = 0.0;
    ExpressionParser parser(input);
    if (!parser.parse(value)) return {};

    std::vector<Result> results;
    if (std::abs(value - std::round(value)) > 1e-11) {
        long long numerator = 0;
        long long denominator = 0;
        long long source_numerator = 0;
        long long source_denominator = 0;
        if (simple_integer_fraction(input, source_numerator, source_denominator)) {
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
        if (denominator > 0) {
            const std::string fraction = std::to_string(numerator) + "/" +
                                         std::to_string(denominator);
            results.push_back(calculator_result(fraction, "REDUCED FRACTION"));
            if (std::llabs(numerator) > denominator) {
                const long long whole = numerator / denominator;
                const long long remainder = std::llabs(numerator % denominator);
                if (remainder != 0) {
                    const std::string mixed = std::to_string(whole) + " " +
                                              std::to_string(remainder) + "/" +
                                              std::to_string(denominator);
                    results.push_back(calculator_result(mixed, "MIXED NUMBER"));
                }
            }
        }
        results.insert(results.begin(), calculator_result(format_number(value), "DECIMAL"));
        results.push_back(calculator_result(format_number(value * 100.0) + "%", "PERCENT"));
    } else {
        const std::string result = format_number(value);
        results.push_back(calculator_result(result, "CALCULATED RESULT"));
    }
    if(auto scientific=kalwer::calculator::scientific(value); !scientific.empty()) results.push_back(calculator_result(scientific, "SCIENTIFIC"));

    return results;
}

std::vector<Result> background_job_results(const std::string& filter) {
    std::vector<Result> results;
    const std::string lowered_filter = ascii_lower(trim_copy(filter));
    for (const CommandJob& job : state.jobs) {
        if (!job.background || !tmux_session_exists(job.session)) continue;
        int exit_status = 0;
        if (read_job_status(job.session, exit_status)) continue;
        if (!lowered_filter.empty() &&
            ascii_lower(job.command).find(lowered_filter) == std::string::npos) continue;
        Result result;
        result.identifier = job.session;
        result.text = "BACKGROUND · RUNNING";
        result.subtext = job.command;
        result.icon = "utilities-terminal";
        result.provider = "kalwer-background";
        result.action = "attach";
        results.push_back(std::move(result));
    }
    return results;
}

void show_local_results(std::vector<Result> results) {
    if (state.query_delay_source) {
        g_source_remove(state.query_delay_source);
        state.query_delay_source = 0;
    }
    stop_query();
    ++state.query_serial;
    state.results = std::move(results);
    state.selection = 0;
    state.scroll_offset = 0;
    state.selection_visual = 0.0;
    state.scroll_visual = 0.0;
    state.query_pending = false;
    state.query_failed = false;
    invalidate_finished();
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
}

#include "notes_gtk.hpp"

gboolean poll_files(gpointer) {
    if (!state.entry || gtk_entry_get_text(GTK_ENTRY(state.entry))[0] != ':') return G_SOURCE_CONTINUE;
    const auto reply = file_index.poll(file_revision);
    if (reply.request != file_request || reply.revision == file_revision) return G_SOURCE_CONTINUE;
    file_revision = reply.revision;
    file_status = reply.status;
    std::vector<Result> results;
    for (const auto& e : reply.entries) {
        Result r;
        r.identifier = e.path; r.text = e.name; r.subtext = e.path;
        r.provider = "kalwer-file"; r.icon = "text-x-generic";
        results.push_back(std::move(r));
    }
    show_local_results(std::move(results));
    return G_SOURCE_CONTINUE;
}

void clear_settings_widgets() {
    state.settings_startup = nullptr;
    state.settings_updates = nullptr;
    state.settings_window = nullptr;
    state.settings_prompt_retention = nullptr;
    state.settings_popup_line = nullptr;
    state.settings_popup_expand = nullptr;
    state.settings_output_close = nullptr;
}

void close_settings_window() {
    if (state.settings_window) gtk_widget_destroy(state.settings_window);
    if (!state.resident && !notice::timer.source && state.app) g_application_quit(G_APPLICATION(state.app));
}

void save_settings_window(GtkButton*, gpointer) {
    if (state.settings_startup && gtk_widget_get_sensitive(state.settings_startup)) {
        const bool enabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_startup));
        const bool currently_enabled = g_file_test(autostart_path().c_str(), G_FILE_TEST_EXISTS);
        if (enabled != currently_enabled) {
            if (set_launcher_autostart(enabled)) state.startup_answered = true;
            else open_popup({"STARTUP", "Could not change the startup setting."});
        }
    }
    automatic_updates = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_updates));
    state.hide_on_blur=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_blur));
    state.notice_wide=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_notice_wide));
    state.notice_outline=gtk_spin_button_get_value(GTK_SPIN_BUTTON(state.settings_outline));
    state.notice_icon=gtk_entry_get_text(GTK_ENTRY(state.settings_notice_icon));
    state.prompt_retention_ms = gtk_spin_button_get_value(
        GTK_SPIN_BUTTON(state.settings_prompt_retention));
    state.popup_line_ms = gtk_spin_button_get_value(
        GTK_SPIN_BUTTON(state.settings_popup_line));
    state.popup_expand_ms = gtk_spin_button_get_value(
        GTK_SPIN_BUTTON(state.settings_popup_expand));
    state.output_close_ms = gtk_spin_button_get_value(
        GTK_SPIN_BUTTON(state.settings_output_close));
    kalwer::appearance.mode=gtk_combo_box_get_active(GTK_COMBO_BOX(state.settings_dither));
    kalwer::appearance.popup_mode=gtk_combo_box_get_active(GTK_COMBO_BOX(state.settings_popup_dither));
    kalwer::appearance.bw=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_bw));
    kalwer::appearance.keep_halftone=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_keep_halftone));
    kalwer::appearance.popup_keep_halftone=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state.settings_popup_halftone));
    kalwer::appearance.theme=gtk_combo_box_get_active(GTK_COMBO_BOX(state.settings_theme));
    kalwer::appearance.opacity=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(state.settings_opacity));
    kalwer::appearance.scale=gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(state.settings_dither_scale));
    save_settings();
    invalidate_finished();
    close_settings_window();
}

gboolean on_settings_key(GtkWidget*, GdkEventKey* event, gpointer) {
    if (event->keyval != GDK_KEY_Escape) return FALSE;
    close_settings_window();
    return TRUE;
}

GtkWidget* settings_spin(double value, double minimum, double maximum,
                         double step, double page) {
    GtkAdjustment* adjustment = gtk_adjustment_new(
        value, minimum, maximum, step, page, 0.0);
    GtkWidget* spin = gtk_spin_button_new(adjustment, 1.0, 0);
    gtk_widget_set_size_request(spin, 118, 34);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(spin), TRUE);
    return spin;
}

void add_settings_row(GtkGrid* grid, int row, const char* title,
                      const char* detail, GtkWidget* control) {
    GtkWidget* labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget* heading = gtk_label_new(title);
    GtkWidget* explanation = gtk_label_new(detail);
    gtk_widget_set_halign(heading, GTK_ALIGN_START);
    gtk_widget_set_halign(explanation, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "setting-title");
    gtk_style_context_add_class(gtk_widget_get_style_context(explanation), "setting-detail");
    gtk_box_pack_start(GTK_BOX(labels), heading, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(labels), explanation, FALSE, FALSE, 0);
    gtk_grid_attach(grid, labels, 0, row, 1, 1);
    gtk_grid_attach(grid, control, 1, row, 1, 1);
}

void show_settings_window() {
    if (state.settings_window) {
        gtk_window_present(GTK_WINDOW(state.settings_window));
        return;
    }
    if (state.window) gtk_widget_hide(state.window);

    state.settings_window = gtk_application_window_new(state.app);
    gtk_widget_set_name(state.settings_window, "kalwer-settings");
    gtk_window_set_title(GTK_WINDOW(state.settings_window), "Kalwer Settings");
    gtk_window_set_default_size(GTK_WINDOW(state.settings_window), 520, 350);
    gtk_window_set_resizable(GTK_WINDOW(state.settings_window), FALSE);
    gtk_window_set_decorated(GTK_WINDOW(state.settings_window), FALSE);
    gtk_window_set_position(GTK_WINDOW(state.settings_window), GTK_WIN_POS_CENTER);
    gtk_window_set_keep_above(GTK_WINDOW(state.settings_window), TRUE);
    gtk_widget_add_events(state.settings_window, GDK_KEY_PRESS_MASK);

    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,kalwer::theme_css(
        "#kalwer-settings { background: #00130b; border: 2px solid #4fd079; }"
        "#kalwer-settings label { color: #cfe3d2; font-family: 'JetBrainsMono Nerd Font'; }"
        "#kalwer-settings .settings-kicker { color: #4fae78; font-size: 10px; font-weight: bold; }"
        "#kalwer-settings .settings-heading { color: #9ee8b4; font-size: 20px; font-weight: bold; }"
        "#kalwer-settings .setting-title { color: #cfe3d2; font-size: 13px; font-weight: bold; }"
        "#kalwer-settings .setting-detail { color: #76aa85; font-size: 10px; }"
        "#kalwer-settings spinbutton { color: #cfe3d2; background: #001a0e; border: 1px solid #4fae78; border-radius: 0; }"
        "#kalwer-settings spinbutton button { color: #9ee8b4; background: #002414; border: 0; }"
        "#kalwer-settings button.save { color: #00130b; background: #6cd590; border: 0; border-radius: 0; font-weight: bold; padding: 9px 18px; }").c_str(),
        -1, nullptr);
    if (kalwer::appearance.windows()) {
        auto* controls=gtk_css_provider_new();
        auto style=kalwer::theme_css(
            "#kalwer-settings {border:1px solid #004221;border-radius:8px;}"
            "#kalwer-settings label {font-family:'Segoe UI','Adwaita Sans',sans-serif;}"
            "#kalwer-settings spinbutton,#kalwer-settings button.save {border-radius:5px;}"
            "#kalwer-settings spinbutton, #kalwer-settings combobox button {background:#002e18;color:#cfe3d2;}"
            "#kalwer-settings button.save {background:#4fae78;color:#00130b;}");
        gtk_css_provider_load_from_data(controls,style.c_str(),-1,nullptr);
        gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(state.settings_window),
            GTK_STYLE_PROVIDER(controls),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
        g_signal_connect(state.settings_window,"destroy",G_CALLBACK(+[](GtkWidget* widget,gpointer provider) {
            gtk_style_context_remove_provider_for_screen(gtk_widget_get_screen(widget),GTK_STYLE_PROVIDER(provider));
        }),controls);
        g_object_unref(controls);
    }
    gtk_style_context_add_provider_for_screen(
        gtk_widget_get_screen(state.settings_window), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_signal_connect(state.settings_window, "destroy", G_CALLBACK(+[](GtkWidget* widget,gpointer provider) {
        gtk_style_context_remove_provider_for_screen(gtk_widget_get_screen(widget),GTK_STYLE_PROVIDER(provider));
    }),css);
    g_object_unref(css);

    GtkWidget* outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(outer), 22);
    GtkWidget* kicker = gtk_label_new("KALWER / SETTINGS");
    GtkWidget* heading = gtk_label_new("APPEARANCE & TIMING");
    gtk_widget_set_halign(kicker, GTK_ALIGN_START);
    gtk_widget_set_halign(heading, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(kicker), "settings-kicker");
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "settings-heading");
    gtk_box_pack_start(GTK_BOX(outer), kicker, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), heading, FALSE, FALSE, 0);

    GtkWidget* grid_widget = gtk_grid_new();
    GtkGrid* grid = GTK_GRID(grid_widget);
    gtk_grid_set_row_spacing(grid, 12);
    gtk_grid_set_column_spacing(grid, 28);
    state.settings_prompt_retention = settings_spin(
        state.prompt_retention_ms, 0.0, 30000.0, 250.0, 1000.0);
    state.settings_popup_line = settings_spin(
        state.popup_line_ms, 50.0, 2000.0, 25.0, 100.0);
    state.settings_popup_expand = settings_spin(
        state.popup_expand_ms, 50.0, 2500.0, 25.0, 100.0);
    state.settings_output_close = settings_spin(
        state.output_close_ms, 0.0, 30000.0, 250.0, 1000.0);
    add_settings_row(grid, 0, "PROMPT RETENTION", "Restore the last query after reopening (ms)",
                     state.settings_prompt_retention);
    add_settings_row(grid, 1, "PTY LINE EXTENSION", "Horizontal connector phase (ms)",
                     state.settings_popup_line);
    add_settings_row(grid, 2, "PTY VERTICAL EXPANSION", "Rectangle and content stretch phase (ms)",
                     state.settings_popup_expand);
    add_settings_row(grid, 3, "COMMAND AUTO-CLOSE", "Delay after a finished untouched command (ms)",
                     state.settings_output_close);
    state.settings_dither=gtk_combo_box_text_new();
    for(auto name:kalwer::dithers)gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(state.settings_dither),name);
    gtk_combo_box_set_active(GTK_COMBO_BOX(state.settings_dither),kalwer::appearance.mode);
    state.settings_theme=gtk_combo_box_text_new();
    for(auto theme:kalwer::themes)gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(state.settings_theme),theme.name);
    gtk_combo_box_set_active(GTK_COMBO_BOX(state.settings_theme),kalwer::appearance.theme);
    state.settings_opacity=settings_spin(kalwer::appearance.opacity,30,95,1,5);
    state.settings_dither_scale=settings_spin(kalwer::appearance.scale,1,8,1,1);
    add_settings_row(grid,4,"KALWER DITHER","Live app backdrop on Hyprland",state.settings_dither);
    add_settings_row(grid,5,"COLOR THEME","Launcher, popups and games",state.settings_theme);
    add_settings_row(grid,6,"SURFACE OPACITY","Percent (30-95)",state.settings_opacity);
    add_settings_row(grid,7,"DITHER PIXEL SIZE","Logical pixels (1-8)",state.settings_dither_scale);
    state.settings_popup_dither=gtk_combo_box_text_new();
    for(auto name:kalwer::dithers)gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(state.settings_popup_dither),name);
    gtk_combo_box_set_active(GTK_COMBO_BOX(state.settings_popup_dither),kalwer::appearance.popup_mode);
    add_settings_row(grid,8,"POPUP DITHER","Independent of the main launcher",state.settings_popup_dither);
    state.settings_bw=gtk_check_button_new();gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_bw),kalwer::appearance.bw);
    add_settings_row(grid,9,"BLACK-AND-WHITE BACKDROP","Threshold is always black and white",state.settings_bw);
    state.settings_keep_halftone=gtk_check_button_new();gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_keep_halftone),kalwer::appearance.keep_halftone);
    add_settings_row(grid,10,"KEEP KALWER HALFTONE","Combine halftone transparency with a dither",state.settings_keep_halftone);
    state.settings_popup_halftone=gtk_check_button_new();gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_popup_halftone),kalwer::appearance.popup_keep_halftone);
    add_settings_row(grid,11,"KEEP POPUP HALFTONE","Combine halftone transparency with a dither",state.settings_popup_halftone);
    state.settings_blur=gtk_check_button_new();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_blur),state.hide_on_blur);
    add_settings_row(grid,12,"HIDE ON FOCUS LOSS","Dismiss the launcher when you switch apps",state.settings_blur);
    state.settings_notice_wide=gtk_check_button_new();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_notice_wide),state.notice_wide);
    add_settings_row(grid,13,"WIDE DELAYPRESS POPUP","Center the countdown across the search bar",state.settings_notice_wide);
    state.settings_outline=settings_spin(state.notice_outline,1,8,1,1);
    add_settings_row(grid,14,"NOTIFICATION OUTLINE","Width in logical pixels",state.settings_outline);
    state.settings_notice_icon=gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(state.settings_notice_icon),state.notice_icon.c_str());
    add_settings_row(grid,15,"DELAYPRESS ICON","timer, an icon name, or an image path (empty: Kalwer)",state.settings_notice_icon);
    state.settings_startup = gtk_check_button_new();
    const bool managed_startup = systemd_autostart_enabled();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_startup),
        managed_startup || g_file_test(autostart_path().c_str(), G_FILE_TEST_EXISTS));
    gtk_widget_set_sensitive(state.settings_startup, !managed_startup);
    add_settings_row(grid, 16, "START AT SIGN-IN",
                     managed_startup ? "Managed by the Kalwer user service" : "Launch Kalwer in the background",
                     state.settings_startup);
    state.settings_updates = gtk_check_button_new();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_updates),automatic_updates.load());
    add_settings_row(grid,17,"AUTOMATIC UPDATES","Stable releases only. Use /updates for manual checks.",state.settings_updates);
    auto* scroll=gtk_scrolled_window_new(nullptr,nullptr);gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scroll,-1,400);gtk_container_add(GTK_CONTAINER(scroll),grid_widget);gtk_box_pack_start(GTK_BOX(outer),scroll,TRUE,TRUE,0);
    GtkWidget* config_hint=gtk_label_new("/config-save and /config-load save and restore your preset");
    gtk_box_pack_start(GTK_BOX(outer),config_hint,FALSE,FALSE,0);

    GtkWidget* save = gtk_button_new_with_label("SAVE & CLOSE");
    gtk_style_context_add_class(gtk_widget_get_style_context(save), "save");
    gtk_widget_set_halign(save, GTK_ALIGN_END);
    gtk_box_pack_end(GTK_BOX(outer), save, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(state.settings_window), outer);
    g_signal_connect(save, "clicked", G_CALLBACK(save_settings_window), nullptr);
    g_signal_connect(state.settings_window, "key-press-event",
                     G_CALLBACK(on_settings_key), nullptr);
    g_signal_connect(state.settings_window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {
        clear_settings_widgets();
    }), nullptr);
    gtk_widget_show_all(state.settings_window);
    gtk_window_present(GTK_WINDOW(state.settings_window));
}

void start_elevated_command(const std::string& command) {
    if (command.empty() || state.output_window || sudo_prompt::password || sudo_prompt::hide_source) return;
    gchar* executable = g_file_read_link("/proc/self/exe", nullptr);
    const std::string session = executable && sudo_prompt::listen()
        ? create_command_job(command, kalwer::sudo_command(command, executable, sudo_prompt::socket_path))
        : std::string{};
    g_free(executable);
    if (session.empty()) {
        open_popup({"SUDO", "Could not start the background terminal. Check that tmux is installed."});
        return;
    }
    // Cached credentials may let sudo start without opening a password card.
    sudo_prompt::hide_source = g_timeout_add(450, +[](gpointer) -> gboolean {
        sudo_prompt::hide_source = 0;
        hide_kalwer();
        return G_SOURCE_REMOVE;
    }, nullptr);
}

void launch_app_with_sudo(const Result& result) {
    const auto command = kalwer::desktop_command(result.identifier);
    if (command.empty()) open_popup({"SUDO", "Could not resolve an executable command for this desktop entry."});
    else start_elevated_command(command);
}

void activate_selection(bool elevated = false) {
    if (sudo_prompt::password) return;
    if (state.selection < 0 || state.selection >= static_cast<int>(state.results.size())) return;
    const Result result = state.results[state.selection];
    if (result.provider == "kalwer-notes") { notes_activate(result); return; }
    if (result.provider == "kalwer-category") {
        gtk_entry_set_text(GTK_ENTRY(state.entry), ("&"+result.identifier).c_str());return;
    }
    if (result.provider == "kalwer-category-edit") {
        kalwer::categories::edit(GTK_WINDOW(state.window),result.identifier);
        g_signal_emit_by_name(state.entry,"changed");return;
    }
    if (result.provider == "kalwer-category-app") {
        if (elevated) { launch_app_with_sudo(result); return; }
        auto* app=g_desktop_app_info_new(result.identifier.c_str());GError* error=nullptr;
        if(app && g_app_info_launch(G_APP_INFO(app),nullptr,nullptr,&error))hide_kalwer();
        else open_popup({"APPLICATION",error?error->message:"Application is no longer installed."});
        g_clear_error(&error);if(app)g_object_unref(app);return;
    }
    if (result.provider == "kalwer-slash") {
        const auto& name = result.identifier;
        if (availability_command(name)) {
            if (availability::enabled()) availability::open_picker();
        }
        else if (name == "/manualpaste") {
            notice::manualpaste();
        }
        else if (name == "/delaypress") {
            notice::start(gtk_entry_get_text(GTK_ENTRY(state.entry)));
        }
        else if (name == kalwer::video_download::command || name == kalwer::video_download::server_command) {
            open_video_download(name == kalwer::video_download::server_command);
        }
        else if (name == "/file" || name=="/memes" || name=="/binup") {
            auto input=std::string(gtk_entry_get_text(GTK_ENTRY(state.entry)));
            open_popup({name,input.size()>name.size()?trim_copy(input.substr(name.size())):std::string{}},{},std::nullopt,false,true);
            stop_query(); state.opening=state.closing=false;
        }
        else if (name == "/fred") {
            open_popup({"FRED", ""}, {}, std::nullopt, true);
            stop_query(); state.opening = state.closing = false;
            state.hidden_us = g_get_monotonic_time(); gtk_widget_hide(state.window);
        }
        else if (kalwer::games::is_command(name)) {
            auto kind=kalwer::games::command_kind(name);
            open_popup({kalwer::games::name(kind), ""}, {}, kind);
            stop_query(); state.opening = state.closing = false;
            state.hidden_us = g_get_monotonic_time(); gtk_widget_hide(state.window);
        }
        else if(name=="/kar-import") {
            std::string path=trim_copy(std::string(gtk_entry_get_text(GTK_ENTRY(state.entry))).substr(std::min<size_t>(11,std::strlen(gtk_entry_get_text(GTK_ENTRY(state.entry))))));
            if(path.size()>1 && ((path.front()=='"' && path.back()=='"') || (path.front()=='\'' && path.back()=='\'')))path=path.substr(1,path.size()-2);
            open_popup({"KAR ARTWORK",path.empty()?"Use /kar-import <path to art.karp>":kalwer::games::kar_pixels::import_art(kalwer::koom::utf8_path(path),kalwer::wallet.path.parent_path()/"kar")});
        }
        else if(name=="/wad-import") {
            std::string path=trim_copy(std::string(gtk_entry_get_text(GTK_ENTRY(state.entry))).substr(std::min<size_t>(11,std::strlen(gtk_entry_get_text(GTK_ENTRY(state.entry))))));
            if(path.size()>1 && ((path.front()=='"' && path.back()=='"') || (path.front()=='\'' && path.back()=='\'')))path=path.substr(1,path.size()-2);
            open_popup({"WAD IMPORT",path.empty()?"Use /wad-import <path to .wad>":kalwer::koom::import_wad(kalwer::koom::utf8_path(path))});
        }
        else if (name == "/unlockall") {open_popup({"GAMES",kalwer::wallet.unlock_games()?"All games are unlocked.":"Could not save unlocks. Nothing changed."});}
        else if (name == "/koins") open_popup({"KOINS",std::to_string(kalwer::wallet.balance)+" koins\n"+std::to_string(kalwer::wallet.wins)+" wins\n\nUse /shop for permanent minigame boards, variants and cosmetics. Base games and retries are free."});
        else if (name == "/malcip") {
#ifdef G_OS_WIN32
            open_popup({"MALCIP", "MALCIP is currently available on Linux desktops."});
#else
            gchar* launcher = g_build_filename(g_get_user_data_dir(), "malcip", "run.sh", nullptr);
            if (!g_file_test(launcher, G_FILE_TEST_IS_EXECUTABLE)) {
                open_popup({"MALCIP", "MALCIP is not installed. Install it first, then run /malcip again."});
            } else {
                gchar* argv[] = {launcher, const_cast<gchar*>("toggle"), nullptr};
                GError* error = nullptr;
                const gboolean spawned = g_spawn_async(
                    g_get_home_dir(), argv, nullptr,
                    static_cast<GSpawnFlags>(G_SPAWN_STDOUT_TO_DEV_NULL |
                                             G_SPAWN_STDERR_TO_DEV_NULL),
                    nullptr, nullptr, nullptr, &error);
                if (spawned) {
                    hide_kalwer();
                } else {
                    open_popup({"MALCIP", error ? error->message : "Could not start MALCIP."});
                }
                if (error) g_error_free(error);
            }
            g_free(launcher);
#endif
        }
        else if (name == "/config-save") open_popup({"CONFIG",kalwer::appearance.save("preset.ini")?"Appearance preset saved.":"Could not save preset."});
        else if (name == "/config-load") { bool ok=kalwer::appearance.load("preset.ini");if(ok)save_settings();open_popup({"CONFIG",ok?"Preset restored. Reopen Kalwer to see it.":"No readable preset found."}); }
        else if (name == "/bluetooth") {
            stop_query();
            state.opening = state.closing = false;
            state.hidden_us = g_get_monotonic_time();
            gtk_widget_hide(state.window);
            kalwer::bluetooth::show(state.app);
        }
        else if (name == "/categories") kalwer::categories::edit(GTK_WINDOW(state.window));
        else if (name == "/config") show_settings_window();
        else if (name == "/help") { auto help=kalwer::help(availability::enabled());help.body+="\nNOTES (Linux)\n";help.body+=kalwer::notes::help;open_popup(help); }
        else if (name == "/updates") { request_update_check(true); open_popup({"KALWER UPDATES", std::string("Running v") + kKalwerVersion + "\n\n" + update_status.get()}); state.output_updates = true; }
        else if (name == "/index") open_popup({"SYSTEM FILE SEARCH", file_index.status() + "\n\nplocate indexes readable local filesystems, including home and mounted local drives. Virtual filesystems and network filesystems are excluded.\n\n/index-setup: install plocate if needed\n/reindex: refresh the incremental index\n\nUpdates run every 15 minutes while Kalwer is running."});
        else if (name == "/index-setup") {
            gchar* program = g_find_program_in_path("plocate");
            if (program) { g_free(program); file_index.refresh(); open_popup({"SYSTEM FILE SEARCH", "plocate is installed. A system-wide incremental refresh has started. Use :query while it builds."}); }
            else {
                std::string command;
                for (const auto& package : std::vector<std::pair<std::string,std::string>>{{"pacman","sudo pacman -S --needed plocate"},{"apt-get","sudo apt-get install plocate"},{"dnf","sudo dnf install plocate"},{"zypper","sudo zypper install plocate"}}) {
                    program = g_find_program_in_path(package.first.c_str());
                    if (program) { g_free(program); command = package.second; break; }
                }
                if (command.empty()) open_popup({"SYSTEM FILE SEARCH", "Install plocate with your distribution's package manager, then run /reindex."});
                else start_command_popup(command + " && printf '\nInstalled. Run /reindex in Kalwer to build the system-wide index.\n'");
            }
        }
        else if (name == "/about") open_popup(kalwer::about());
        else if (name == "/settings") show_settings_window();
        else if (name == "/exit") g_application_quit(G_APPLICATION(state.app));
        else if (name == "/reindex") {
            file_index.refresh();
            open_popup({"FILE INDEX", "A system-wide plocate refresh was requested.\n\nUse :query while it runs. New results become available when the updated database is ready.\n"});
        } else for (const auto& c : kalwer::commands) if (c.name == name) {
            gtk_entry_set_text(GTK_ENTRY(state.entry), std::string(c.replacement).c_str());
            gtk_editable_set_position(GTK_EDITABLE(state.entry), -1);
            break;
        }
        return;
    }
    if (result.provider == "kalwer-file") {
        gchar* uri = g_filename_to_uri(result.identifier.c_str(), nullptr, nullptr);
        GError* error = nullptr;
        if (uri && g_app_info_launch_default_for_uri(uri, nullptr, &error)) {kalwer::wallet.credit(1,false);hide_kalwer();}
        else {
            file_status = error ? error->message : "Unable to open file";
            show_local_results({});
        }
        g_clear_error(&error);
        g_free(uri);
        return;
    }
    if (result.provider == "kalwer-exit") {
        g_application_quit(G_APPLICATION(state.app));
        return;
    }
    if (result.provider == "kalwer-settings") {
        show_settings_window();
        return;
    }
    if (result.provider == "kalwer-command") {
        const auto command = trim_copy(result.identifier);
        if (elevated) start_elevated_command(command);
        else start_command_popup(command);
        return;
    }
    if (result.provider == "kalwer-google") {
        open_google_in_firefox(result.identifier);
        return;
    }
    if (result.provider == "kalwer-background") {
        CommandJob* job = find_job(result.identifier);
        if (job) start_command_popup(job->command, job->session);
        return;
    }
    if (result.provider == "kalwer-info") return;
    if (result.provider == "kalwer-ssh") {
        // Only validated concrete aliases are accepted; OpenSSH resolves all
        // connection options, keys and proxy settings from the user's config.
        if(kalwer::ssh::safe_alias(result.identifier)) start_command_popup("ssh " + result.identifier);
        return;
    }
    if (result.provider == "kalwer-copy" || result.provider == "kalwer-calculator") {
        GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        gtk_clipboard_set_text(clipboard, result.identifier.c_str(), -1);
        gtk_clipboard_store(clipboard);
        if(result.provider=="kalwer-calculator") kalwer::calculator_completed(gtk_entry_get_text(GTK_ENTRY(state.entry)));
        hide_kalwer();
        return;
    }
    if (elevated) { launch_app_with_sudo(result); return; }
    const std::string query = clean_field(gtk_entry_get_text(GTK_ENTRY(state.entry)));
    const std::string request = clean_field(result.provider) + ";" +
                                clean_field(result.identifier) + ";" +
                                clean_field(result.action) + ";" + query + ";";
    GError* error = nullptr;
    gchar* argv[] = {
        const_cast<gchar*>("elephant"),
        const_cast<gchar*>("activate"),
        const_cast<gchar*>(request.c_str()),
        nullptr,
    };
    GPid child=0;
    if(g_spawn_async(nullptr,argv,nullptr,static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH|G_SPAWN_DO_NOT_REAP_CHILD),nullptr,nullptr,&child,&error)) {
        g_child_watch_add(child,+[](GPid pid,gint status,gpointer){
            if(g_spawn_check_wait_status(status,nullptr))kalwer::wallet.credit(2,false);
            g_spawn_close_pid(pid);
        },nullptr);
    }
    if(error)g_error_free(error);
    dismiss_popup();
}

void toggle_favorite() {
    if (state.selection < 0 || state.selection >= static_cast<int>(state.results.size())) return;
    const Result chosen = state.results[state.selection];
    if (chosen.provider.rfind("kalwer-", 0) == 0) return;
    const std::string key = favorite_key(chosen);
    const auto existing = std::find(
        state.favorite_keys.begin(), state.favorite_keys.end(), key);
    if (existing == state.favorite_keys.end()) {
        state.favorite_keys.insert(state.favorite_keys.begin(), key);
    } else {
        state.favorite_keys.erase(existing);
    }
    save_favorites();
    apply_favorite_order(state.results);
    apply_favorite_order(state.default_results);
    const auto selected = std::find_if(
        state.results.begin(), state.results.end(), [&](const Result& result) {
            return favorite_key(result) == key;
        });
    state.selection = selected == state.results.end()
                          ? 0
                          : static_cast<int>(selected - state.results.begin());
    state.scroll_offset = std::clamp(
        state.selection - kSelectableResults + 1, 0,
        std::max(0, static_cast<int>(state.results.size()) - kSelectableResults));
    if (state.selection < kSelectableResults) state.scroll_offset = 0;
    state.selection_visual = state.selection;
    state.scroll_visual = state.scroll_offset;
    invalidate_finished();
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
}

void move_selection(int delta) {
    if (state.results.empty()) return;
    const int count = static_cast<int>(state.results.size());
    state.selection = std::clamp(state.selection + delta, 0, count - 1);
    if (state.selection < state.scroll_offset) {
        state.scroll_offset = state.selection;
    } else if (state.selection >= state.scroll_offset + kSelectableResults) {
        state.scroll_offset = state.selection - kSelectableResults + 1;
    }
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
}

gboolean animation_tick(GtkWidget*, GdkFrameClock* clock, gpointer) {
    const gint64 now = gdk_frame_clock_get_frame_time(clock);
    const double elapsed_ms = std::clamp(
        state.animation_last_us ? (now - state.animation_last_us) / 1000.0 : 16.0,
        1.0, 80.0);
    state.animation_last_us = now;
    bool continue_animation = false;

    if (state.closing) {
        const double closing_ms = std::max(0.0, (now - state.closing_us) / 1000.0);
        state.reveal_visual = std::max(0.0, 1.0 - closing_ms / 280.0);
        if (state.reveal_visual <= 0.0) {
            state.animation_source = 0;
            state.animation_last_us = 0;
            finish_hide_kalwer();
            return G_SOURCE_REMOVE;
        }
        continue_animation = true;
    }

    if (state.opening) {
        const double opening_ms = std::max(0.0, (now - state.opened_us) / 1000.0);
        state.reveal_visual = std::min(1.0, opening_ms / 145.0);
        if (state.reveal_visual >= 1.0) {
            state.opening = false;
        } else {
            continue_animation = true;
        }
    }

    if(state.inline_scroll)gtk_widget_set_opacity(state.inline_scroll,clamp01((state.reveal_visual-.85)/.15));
    const double response = 1.0 - std::exp(-elapsed_ms / 72.0);
    const double selection_target = static_cast<double>(state.selection);
    const double selection_difference = selection_target - state.selection_visual;
    if (std::abs(selection_difference) > 0.002) {
        state.selection_visual += selection_difference * response;
        continue_animation = true;
    } else {
        state.selection_visual = selection_target;
    }

    const double scroll_target = static_cast<double>(state.scroll_offset);
    const double scroll_difference = scroll_target - state.scroll_visual;
    bool scroll_changed = false;
    if (std::abs(scroll_difference) > 0.002) {
        state.scroll_visual += scroll_difference * response;
        scroll_changed = true;
        continue_animation = true;
    } else if (state.scroll_visual != scroll_target) {
        state.scroll_visual = scroll_target;
        scroll_changed = true;
    }
    if (scroll_changed) repaint_finished_surface();

    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
    if (!continue_animation) {
        state.animation_source = 0;
        state.animation_last_us = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

void ensure_animation() {
    if (state.animation_source || !state.canvas) return;
    state.animation_last_us = g_get_monotonic_time();
    state.animation_source = gtk_widget_add_tick_callback(
        state.canvas, animation_tick, nullptr, nullptr);
}

void clear_completion() {
    state.completion_candidates.clear();
    state.completion_source.clear();
    state.completion_index = -1;
    state.completion_start = 0;
    state.completion_end = 0;
}

std::vector<std::string> zsh_completions(const std::string& prefix,
                                         bool command_position) {
    if (prefix.empty()) return {};
    static constexpr const char* script =
        "p=$1; mode=$2; "
        "if [[ $mode == command ]]; then "
        "typeset -a matches; "
        "matches=( ${(ok)commands[(I)${p}*]} ${(ok)builtins[(I)${p}*]} ); "
        "print -rl -- ${(u)matches}; "
        "else "
        "pattern=${p}*; matches=( ${~pattern}(N) ); "
        "for match in $matches; do "
        "[[ -d $match ]] && match+=/; print -r -- ${(q)match}; "
        "done; fi";
    gchar* output = nullptr;
    gchar* error_output = nullptr;
    gint status = 0;
    gchar* argv[] = {
        const_cast<gchar*>("/usr/bin/zsh"),
        const_cast<gchar*>("-fc"),
        const_cast<gchar*>(script),
        const_cast<gchar*>("--"),
        const_cast<gchar*>(prefix.c_str()),
        const_cast<gchar*>(command_position ? "command" : "path"),
        nullptr,
    };
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        g_get_home_dir(), argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr,
        &output, &error_output, &status, &error);
    std::vector<std::string> candidates;
    if (spawned && status == 0 && output) {
        gchar** lines = g_strsplit(output, "\n", 0);
        for (int index = 0; lines[index] && candidates.size() < 256; ++index) {
            std::string candidate = lines[index];
            if (candidate.empty()) continue;
            if (command_position || candidate.back() != '/') candidate += ' ';
            if (std::find(candidates.begin(), candidates.end(), candidate) ==
                candidates.end()) {
                candidates.push_back(std::move(candidate));
            }
        }
        g_strfreev(lines);
    }
    if (error) g_error_free(error);
    g_free(output);
    g_free(error_output);
    return candidates;
}

bool complete_command(bool backwards) {
    if (!state.entry) return false;
    const std::string input = gtk_entry_get_text(GTK_ENTRY(state.entry));
    if (input.empty() || input.front() != '>') return false;

    if (state.completion_candidates.empty()) {
        const int cursor_character = gtk_editable_get_position(GTK_EDITABLE(state.entry));
        const std::size_t cursor_byte = byte_offset_for_character(input, cursor_character);
        std::size_t start_byte = cursor_byte;
        while (start_byte > 1 &&
               !g_ascii_isspace(static_cast<guchar>(input[start_byte - 1]))) {
            --start_byte;
        }
        std::size_t end_byte = cursor_byte;
        while (end_byte < input.size() &&
               !g_ascii_isspace(static_cast<guchar>(input[end_byte]))) {
            ++end_byte;
        }
        const std::string before = input.substr(1, start_byte > 1 ? start_byte - 1 : 0);
        const bool command_position = trim_copy(before).empty();
        const std::string prefix = input.substr(start_byte, cursor_byte - start_byte);
        state.completion_candidates = zsh_completions(prefix, command_position);
        if (state.completion_candidates.empty()) return false;
        state.completion_source = input;
        state.completion_start = static_cast<int>(
            g_utf8_strlen(input.c_str(), static_cast<gssize>(start_byte)));
        state.completion_end = static_cast<int>(
            g_utf8_strlen(input.c_str(), static_cast<gssize>(end_byte)));
        state.completion_index = backwards
                                     ? static_cast<int>(state.completion_candidates.size()) - 1
                                     : 0;
    } else {
        const int count = static_cast<int>(state.completion_candidates.size());
        state.completion_index = (state.completion_index + (backwards ? -1 : 1) + count) % count;
    }

    const std::string replacement = state.completion_candidates[state.completion_index];
    state.applying_completion = true;
    gtk_editable_delete_text(GTK_EDITABLE(state.entry),
                             state.completion_start, state.completion_end);
    gint position = state.completion_start;
    gtk_editable_insert_text(GTK_EDITABLE(state.entry), replacement.c_str(),
                             static_cast<gint>(replacement.size()), &position);
    state.completion_end = position;
    gtk_editable_set_position(GTK_EDITABLE(state.entry), position);
    state.applying_completion = false;
    invalidate_finished();
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
    return true;
}

GtkWidget* multiline_editor=nullptr;
std::string terminal_multiline_draft,terminal_multiline_session;
void style_inline_view(GtkWidget* view,bool terminal=false) {
    GtkCssProvider* css=gtk_css_provider_new();
    const std::string source=kalwer::theme_css(
        "#kalwer-inline-input, #kalwer-inline-input text { background: #00130b; color: #cfe3d2; font-family: monospace; padding: 0; font-size: "+std::string(terminal?"12":"20")+"px; }"
        "#kalwer-inline-input text selection { background: #002e18; color: #cfe3d2; }");
    gtk_css_provider_load_from_data(css,source.c_str(),-1,nullptr);
    gtk_style_context_add_provider(gtk_widget_get_style_context(view),GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
    g_object_unref(css);
}
std::string text_view_text(GtkWidget* view) {
    auto* buffer=gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));GtkTextIter a,b;
    gtk_text_buffer_get_bounds(buffer,&a,&b);
    gchar* raw=gtk_text_buffer_get_text(buffer,&a,&b,FALSE);std::string text=raw;g_free(raw);return text;
}
void resize_inline_input() {
    if(!state.inline_view)return;
    auto* buffer=gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.inline_view));
    // Count wrapped display lines, so a long pasted command remains editable too.
    GtkTextIter it;gtk_text_buffer_get_start_iter(buffer,&it);int lines=1;
    while(lines<8 && gtk_text_view_forward_display_line(GTK_TEXT_VIEW(state.inline_view),&it))++lines;
    lines=std::clamp(std::max(lines,gtk_text_buffer_get_line_count(buffer)),1,8);
    input_extra_height=(lines-1)*25;
    gtk_widget_set_size_request(state.inline_scroll,548,25*lines);
    gtk_widget_set_margin_top(state.inline_scroll,31+update_banner.offset());
    invalidate_finished();if(state.canvas)gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
}
void close_inline_input() {
    if(!state.inline_scroll)return;
    GtkWidget* scroll=state.inline_scroll;state.inline_scroll=state.inline_view=nullptr;
    input_extra_height=0;gtk_widget_destroy(scroll);gtk_widget_show(state.entry);
}
void finish_multiline_editor(GtkWidget* editor,bool submit,bool=false) {
    auto* view=GTK_WIDGET(g_object_get_data(G_OBJECT(editor),"input-view"));
    terminal_multiline_draft=text_view_text(view);
    const char* session=static_cast<const char*>(g_object_get_data(G_OBJECT(editor),"terminal-session"));
    terminal_multiline_session=session?session:"";
    if(submit && state.output_terminal && state.output_session==terminal_multiline_session){
        vte_terminal_paste_text(VTE_TERMINAL(state.output_terminal),terminal_multiline_draft.c_str());
        vte_terminal_feed_child(VTE_TERMINAL(state.output_terminal),"\r",1);terminal_multiline_draft.clear();
    }
    gtk_widget_destroy(editor);
    if(state.output_terminal)gtk_widget_grab_focus(state.output_terminal);
}
void open_inline_input(bool newline) {
    if(state.inline_view){if(newline)gtk_text_buffer_insert_at_cursor(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.inline_view)),"\n",1);gtk_widget_grab_focus(state.inline_view);return;}
    state.inline_scroll=gtk_scrolled_window_new(nullptr,nullptr);
    state.inline_view=gtk_text_view_new();
    gtk_widget_set_name(state.inline_view,"kalwer-inline-input");style_inline_view(state.inline_view);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(state.inline_view),TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(state.inline_view),GTK_WRAP_WORD_CHAR);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(state.inline_scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    gtk_widget_set_halign(state.inline_scroll,GTK_ALIGN_START);gtk_widget_set_valign(state.inline_scroll,GTK_ALIGN_START);
    gtk_widget_set_margin_start(state.inline_scroll,67);
    gtk_container_add(GTK_CONTAINER(state.inline_scroll),state.inline_view);
    gtk_overlay_add_overlay(GTK_OVERLAY(state.overlay),state.inline_scroll);
    auto* buffer=gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.inline_view));
    gtk_text_buffer_set_text(buffer,gtk_entry_get_text(GTK_ENTRY(state.entry)),-1);
    gint start=gtk_editable_get_position(GTK_EDITABLE(state.entry)),end=start;
    gtk_editable_get_selection_bounds(GTK_EDITABLE(state.entry),&start,&end);
    GtkTextIter first,last;gtk_text_buffer_get_iter_at_offset(buffer,&first,start);gtk_text_buffer_get_iter_at_offset(buffer,&last,end);
    gtk_text_buffer_select_range(buffer,&last,&first);
    g_signal_connect(buffer,"changed",G_CALLBACK(+[](GtkTextBuffer*,gpointer){
        if(state.syncing_input)return;
        state.syncing_input=true;auto text=text_view_text(state.inline_view);
        gtk_entry_set_text(GTK_ENTRY(state.entry),text.c_str());state.syncing_input=false;
        resize_inline_input();
    }),nullptr);
    g_signal_connect(buffer,"mark-set",G_CALLBACK(+[](GtkTextBuffer* buffer,GtkTextIter*,GtkTextMark*,gpointer){
        if(state.syncing_input)return;
        GtkTextIter cursor;gtk_text_buffer_get_iter_at_mark(buffer,&cursor,gtk_text_buffer_get_insert(buffer));
        gtk_editable_set_position(GTK_EDITABLE(state.entry),gtk_text_iter_get_offset(&cursor));
    }),nullptr);
    g_signal_connect(state.inline_view,"key-press-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,gpointer)->gboolean {
        if(event->keyval==GDK_KEY_Escape){dismiss_popup();return TRUE;}
        bool enter=event->keyval==GDK_KEY_Return || event->keyval==GDK_KEY_KP_Enter;
        if(enter && !(event->state&GDK_SHIFT_MASK)){activate_selection((event->state&GDK_CONTROL_MASK)!=0);return TRUE;}
        if((event->state&GDK_CONTROL_MASK) && (event->keyval==GDK_KEY_Up || event->keyval==GDK_KEY_Down)){
            move_selection(event->keyval==GDK_KEY_Up?-1:1);ensure_animation();return TRUE;
        }
        return FALSE;
    }),nullptr);
    kalwer::TextHistory::attach(state.inline_view);
    if(newline){gtk_text_buffer_begin_user_action(buffer);gtk_text_buffer_delete_selection(buffer,TRUE,TRUE);gtk_text_buffer_insert_at_cursor(buffer,"\n",1);gtk_text_buffer_end_user_action(buffer);}
    gtk_widget_hide(state.entry);gtk_widget_show_all(state.inline_scroll);resize_inline_input();gtk_widget_grab_focus(state.inline_view);
}
void open_multiline_editor(bool terminal) {
    if(!terminal){open_inline_input(true);return;}
    if(multiline_editor){gtk_widget_grab_focus(GTK_WIDGET(g_object_get_data(G_OBJECT(multiline_editor),"input-view")));return;}
    if(!state.output_terminal || !state.output_content)return;
    GtkWidget* box=gtk_box_new(GTK_ORIENTATION_VERTICAL,3);multiline_editor=box;
    GtkWidget* hint=gtk_label_new("Enter: send · Shift+Enter: newline · Esc: draft");
    gtk_label_set_ellipsize(GTK_LABEL(hint),PANGO_ELLIPSIZE_END);gtk_widget_set_tooltip_text(hint,"Enter: send · Shift+Enter: newline · Escape: keep draft");
    GtkWidget* scroll=gtk_scrolled_window_new(nullptr,nullptr);GtkWidget* view=gtk_text_view_new();
    gtk_widget_set_name(view,"kalwer-inline-input");style_inline_view(view,true);
    gtk_widget_set_size_request(scroll,-1,110);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view),TRUE);gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view),GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)),terminal_multiline_session==state.output_session?terminal_multiline_draft.c_str():"",-1);
    g_object_set_data(G_OBJECT(box),"input-view",view);
    g_object_set_data_full(G_OBJECT(box),"terminal-session",g_strdup(state.output_session.c_str()),g_free);
    gtk_container_add(GTK_CONTAINER(scroll),view);gtk_box_pack_start(GTK_BOX(box),hint,FALSE,FALSE,0);gtk_box_pack_start(GTK_BOX(box),scroll,TRUE,TRUE,0);
    gtk_box_pack_end(GTK_BOX(state.output_content),box,FALSE,FALSE,0);
    g_signal_connect(box,"destroy",G_CALLBACK(+[](GtkWidget*,gpointer){multiline_editor=nullptr;}),nullptr);
    g_signal_connect(view,"key-press-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,gpointer editor)->gboolean {
        bool enter=event->keyval==GDK_KEY_Return || event->keyval==GDK_KEY_KP_Enter;
        if(event->keyval==GDK_KEY_Escape || (enter && !(event->state&GDK_SHIFT_MASK))){finish_multiline_editor(GTK_WIDGET(editor),enter);return TRUE;}
        return FALSE;
    }),box);
    kalwer::TextHistory::attach(view);
    gtk_widget_show_all(box);gtk_widget_grab_focus(view);
}

gboolean on_entry_key(GtkWidget*, GdkEventKey* event, gpointer) {
    switch (event->keyval) {
        case GDK_KEY_Escape:
            dismiss_popup();
            return TRUE;
        case GDK_KEY_Up:
        case GDK_KEY_KP_Up:
            move_selection(-1);
            ensure_animation();
            return TRUE;
        case GDK_KEY_Down:
        case GDK_KEY_KP_Down:
            move_selection(1);
            ensure_animation();
            return TRUE;
        case GDK_KEY_Page_Up:
        case GDK_KEY_KP_Page_Up:
            move_selection(-kSelectableResults);
            ensure_animation();
            return TRUE;
        case GDK_KEY_Page_Down:
        case GDK_KEY_KP_Page_Down:
            move_selection(kSelectableResults);
            ensure_animation();
            return TRUE;
        case GDK_KEY_Tab:
        case GDK_KEY_ISO_Left_Tab: {
            if (state.selection>=0 && state.selection<static_cast<int>(state.results.size()) && state.results[state.selection].provider=="kalwer-category") {
                activate_selection();gtk_editable_set_position(GTK_EDITABLE(state.entry),-1);return TRUE;
            }
            const std::string suggestion = suggested_completion();
            if (!suggestion.empty()) {
                gtk_entry_set_text(GTK_ENTRY(state.entry), suggestion.c_str());
                gtk_editable_set_position(GTK_EDITABLE(state.entry), -1);
                return TRUE;
            }
            complete_command((event->state & GDK_SHIFT_MASK) != 0 ||
                             event->keyval == GDK_KEY_ISO_Left_Tab);
            return TRUE;
        }
        case GDK_KEY_Return:
        case GDK_KEY_KP_Enter:
            if (event->state & GDK_MOD1_MASK) toggle_favorite();
            else if (event->state & GDK_SHIFT_MASK) open_multiline_editor();
            else activate_selection((event->state & GDK_CONTROL_MASK) != 0);
            return TRUE;
        case GDK_KEY_p:
        case GDK_KEY_P:
            if (event->state & GDK_CONTROL_MASK) {
                move_selection(-1);
                ensure_animation();
                return TRUE;
            }
            break;
        case GDK_KEY_n:
        case GDK_KEY_N:
            if (event->state & GDK_CONTROL_MASK) {
                move_selection(1);
                ensure_animation();
                return TRUE;
            }
            break;
        default:
            break;
    }
    return FALSE;
}

void on_entry_changed(GtkEditable*, gpointer) {
    if(state.inline_view && !state.syncing_input){
        const std::string text=gtk_entry_get_text(GTK_ENTRY(state.entry));
        if(text.empty())close_inline_input();
        else if(text!=text_view_text(state.inline_view)){
            state.syncing_input=true;gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.inline_view)),text.c_str(),-1);state.syncing_input=false;resize_inline_input();
        }
    }
    if (!state.applying_completion) clear_completion();
    const std::string input = gtk_entry_get_text(GTK_ENTRY(state.entry));
    if (input.starts_with('*')) { notes_results(); return; }
    if (input.starts_with("&")) {
        const auto cats=kalwer::categories::load(kalwer::categories::config_path());
        const auto tail=input.substr(1);const auto space=tail.find_first_of(" \t");
        const auto name=kalwer::categories::lower(tail.substr(0,space));
        const auto query=space==std::string::npos?std::string{}:trim_copy(tail.substr(space+1));
        auto found=std::find_if(cats.begin(),cats.end(),[&](const auto& c){return c.name==name;});
        std::vector<Result> rows;
        auto add=[&](std::string id,std::string title,std::string sub,std::string provider,std::string icon){Result r;r.identifier=std::move(id);r.text=std::move(title);r.subtext=std::move(sub);r.provider=std::move(provider);r.icon=std::move(icon);rows.push_back(std::move(r));};
        if(found!=cats.end()) {
            for(const auto& a:kalwer::categories::members(*found,kalwer::categories::installed_apps(),query))
                add(a.id,a.name,"&"+name,a.id.starts_with("/")?"kalwer-slash":"kalwer-category-app",a.icon);
            if(rows.empty())add({},"No matching applications","Use Edit category to choose apps or change automatic grouping.","kalwer-info","applications-other");
            add(name,"Edit &"+name,"Automatic grouping, manual selection and ordering","kalwer-category-edit","preferences-system");
        } else {
            for(const auto& c:cats)if(c.name.starts_with(name))add(c.name,"&"+c.name,c.automatic?"Automatic category":"Manual category","kalwer-category","folder");
            add({},"Manage categories","Create a category, choose apps, or arrange their order","kalwer-category-edit","preferences-system");
        }
        show_local_results(std::move(rows));return;
    }
    if (auto rows = kalwer::native::search(input, g_get_home_dir())) {
        std::vector<Result> results;
        for (const auto& row : *rows) {
            Result r; r.text=row.title; r.subtext=row.subtitle; r.identifier=row.payload; r.character_preview=row.preview;
            r.provider=row.action==kalwer::native::Action::Copy?"kalwer-copy":row.action==kalwer::native::Action::Ssh?"kalwer-ssh":"kalwer-info";
            r.icon=row.action==kalwer::native::Action::Ssh?"utilities-terminal":"accessories-character-map";
            results.push_back(std::move(r));
        }
        show_local_results(std::move(results));return;
    }
    if (!input.empty() && input.front() == ':') {
        file_request = file_index.request(input.substr(1));
        file_status = "Searching indexed files…";
        show_local_results({});
        return;
    }
    if (!input.empty() && input.front() == '/') {
        std::vector<Result> commands;
        for (const auto* c : kalwer::matching_commands(input,availability::enabled())) {
            Result r; r.identifier = c->name; r.text = c->name; r.subtext = c->description;
            r.provider = "kalwer-slash";
            commands.push_back(std::move(r));
        }
        show_local_results(std::move(commands));
        return;
    }
    if (!input.empty() && input.front() == '<') {
        show_local_results(background_job_results(input.substr(1)));
        return;
    }
    if (!input.empty() && (input.front() == '>' || input.front() == '?')) {
        const bool command_mode = input.front() == '>';
        const std::string payload = trim_copy(input.substr(1));
        Result action;
        action.identifier = payload;
        action.text = command_mode ? "RUN IN INTERACTIVE SHELL"
                                   : "SEARCH GOOGLE IN FIREFOX";
        action.subtext = payload.empty()
                             ? (command_mode ? "Type a command after >"
                                             : "Type a search after ?")
                             : payload;
        action.icon = command_mode ? "utilities-terminal" : "firefox";
        action.provider = command_mode ? "kalwer-command" : "kalwer-google";
        action.action = "start";
        show_local_results({std::move(action)});
        return;
    }
    std::vector<Result> calculation = calculator_results(input);
    if (!calculation.empty()) {
        show_local_results(std::move(calculation));
        return;
    }
    invalidate_finished();
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
    schedule_query(24);
}

void on_entry_cursor_changed(GObject*, GParamSpec*, gpointer) {
    invalidate_finished();
    if (state.canvas) gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
}

int pointer_result(double x, double y) {
    if (x < kResultX || x > kResultX + kResultWidth || y < results_y()) return -1;
    const int row = static_cast<int>((y - results_y()) / kRowPitch);
    if (row < 0 || row >= kSelectableResults) return -1;
    const double list_position = (y - results_y()) / kRowPitch + state.scroll_visual;
    const int result = static_cast<int>(std::floor(list_position));
    const double local_y = (list_position - result) * kRowPitch;
    if (result < 0) return -1;
    if (result >= static_cast<int>(state.results.size())) return -1;
    return local_y <= kRowHeight ? result : -1;
}

gboolean on_motion(GtkWidget*, GdkEventMotion* event, gpointer) {
    const int row = pointer_result(event->x, event->y - update_banner.offset());
    if (row >= 0 && row != state.selection) {
        state.selection = row;
        ensure_animation();
    }
    return TRUE;
}

gboolean on_button(GtkWidget*, GdkEventButton* event, gpointer) {
    if (event->button != GDK_BUTTON_PRIMARY) return FALSE;
    const int row = pointer_result(event->x, event->y - update_banner.offset());
    if (row < 0) return FALSE;
    state.selection = row;
    activate_selection();
    return TRUE;
}

void focus_launcher_input() {
    GtkWidget* input = state.inline_view ? state.inline_view : state.entry;
    if (input && gtk_widget_get_visible(input)) gtk_widget_grab_focus(input);
}

gboolean focus_kalwer(gpointer) {
    if (!state.window || !gtk_widget_get_visible(state.window) || state.closing || state.blur_source || state.output_window ||
        sudo_prompt::password) {
        return G_SOURCE_REMOVE;
    }
    const char* selector = "title:^Kalwer$";
    gchar* argv[] = {
        const_cast<gchar*>("hyprctl"),
        const_cast<gchar*>("dispatch"),
        const_cast<gchar*>("focuswindow"),
        const_cast<gchar*>(selector),
        nullptr,
    };
    GError* error = nullptr;
    g_spawn_async(nullptr, argv, nullptr,
                  static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH |
                                           G_SPAWN_STDOUT_TO_DEV_NULL |
                                           G_SPAWN_STDERR_TO_DEV_NULL),
                  nullptr, nullptr, nullptr, &error);
    if (error) g_error_free(error);
    gtk_window_present(GTK_WINDOW(state.window));
    focus_launcher_input();
    return G_SOURCE_REMOVE;
}

gboolean on_scroll(GtkWidget*, GdkEventScroll* event, gpointer) {
    int steps = 0;
    if (event->direction == GDK_SCROLL_UP) steps = -1;
    else if (event->direction == GDK_SCROLL_DOWN) steps = 1;
    else if (event->direction == GDK_SCROLL_SMOOTH) {
        double delta_x = 0.0;
        double delta_y = 0.0;
        if (gdk_event_get_scroll_deltas(reinterpret_cast<GdkEvent*>(event),
                                        &delta_x, &delta_y)) {
            state.scroll_accumulator += delta_y;
            if (std::abs(state.scroll_accumulator) >= 0.55) {
                steps = state.scroll_accumulator > 0 ? 1 : -1;
                state.scroll_accumulator = 0.0;
            }
        }
    }
    if (!steps) return FALSE;
    move_selection(steps);
    ensure_animation();
    return TRUE;
}

void show_popup() {
    if (kalwer::appearance.windows()) refresh_windows_theme(state.window);
    const int previous_banner_offset = update_banner.offset();
    update_banner.opened();
    gtk_widget_set_margin_top(state.entry, static_cast<int>(kSearchY) + update_banner.offset());
    clear_completion();
    const gint64 now = g_get_monotonic_time();
    const std::string previous_query = gtk_entry_get_text(GTK_ENTRY(state.entry));
    const bool restore_recent = state.hidden_us > 0 && !previous_query.empty() &&
                                now - state.hidden_us <=
                                    static_cast<gint64>(state.prompt_retention_ms * 1000.0);
    const bool reset_results = !restore_recent && (!previous_query.empty() ||
        state.selection != 0 || state.scroll_offset != 0 || state.query_failed);
    if (!restore_recent) {
        gtk_entry_set_text(GTK_ENTRY(state.entry), "");
        state.results = state.default_results;
        state.query_pending = state.results.empty();
        state.query_failed = false;
        state.selection = 0;
        state.scroll_offset = 0;
        state.selection_visual = 0.0;
        state.scroll_visual = 0.0;
    }
    state.scroll_accumulator = 0.0;
    state.closing = false;
    state.opening = true;
    state.reveal_visual = 0.0;
    state.opened_us = now;
    kalwer::live_backdrop.configure(false,0,0,1);
    if (reset_results || previous_banner_offset != update_banner.offset()) invalidate_finished();
    gtk_widget_show_all(state.window);
    if(state.inline_view){gtk_widget_hide(state.entry);style_inline_view(state.inline_view);resize_inline_input();gtk_widget_set_opacity(state.inline_scroll,0);}
    gtk_window_present(GTK_WINDOW(state.window));
    focus_launcher_input();
    g_timeout_add(35, focus_kalwer, nullptr);
    g_timeout_add(180, focus_kalwer, nullptr);
    if (!state.startup_answered) {
        g_timeout_add(260, +[](gpointer) -> gboolean {
            if (state.window && gtk_widget_get_visible(state.window) && !state.closing &&
                !state.output_window && !gtk_entry_get_text_length(GTK_ENTRY(state.entry)))
                startup_prompt::show();
            return G_SOURCE_REMOVE;
        }, nullptr);
    }
    ensure_animation();
    if (std::string(gtk_entry_get_text(GTK_ENTRY(state.entry))).starts_with('*')) notes_results();
    else if (!restore_recent || state.query_pending) schedule_query(8);
}

void activate(GtkApplication* app, gpointer) {
    if (kalwer::bluetooth::panel) { kalwer::bluetooth::show(app); return; }
    if(kalwer::files::window){gtk_window_present(GTK_WINDOW(kalwer::files::window));return;}
    if ((state.output_game || state.output_fred) && state.output_window) { gtk_window_present(GTK_WINDOW(state.output_window)); return; }
    if (state.window) {
        if (gtk_widget_get_visible(state.window)) dismiss_popup();
        else show_popup();
        return;
    }

    state.app = app;
    load_favorites();
    load_settings();
    kalwer::live_backdrop.start();
    g_timeout_add(160,+[](gpointer)->gboolean {
        bool visible=(state.window && gtk_widget_get_visible(state.window)) || (state.output_window && gtk_widget_get_visible(state.output_window));
        int mode=state.output_game?kalwer::appearance.popup_mode:kalwer::appearance.mode;
        bool settled=state.output_game
            ? !state.output_closing && output_elapsed_ms()>state.popup_line_ms+170+state.popup_expand_ms+200
            : !state.opening && !state.closing && g_get_monotonic_time()-state.opened_us>=650000;
        kalwer::live_backdrop.configure(visible && settled && !state.output_files,mode,kalwer::appearance.theme,kalwer::appearance.scale);
        if(visible && settled && mode) {if(state.window && gtk_widget_get_visible(state.window)){gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));}if(state.output_game)gtk_widget_queue_draw(state.output_game);}
        return G_SOURCE_CONTINUE;
    },nullptr);
    start_update_check();
    g_timeout_add(30, poll_files, nullptr);
    g_timeout_add_seconds(1, +[](gpointer) -> gboolean {
        if (availability::picker.window || availability::suggestion.window || notice::timer.source || !update_ready || update_status.checking() || update_restart_path.empty() || state.output_window || file_index.busy() || notes_busy || notes_login_window || kalwer::files::window ||
            (state.window && gtk_widget_get_visible(state.window)) || state.settings_window || kalwer::bluetooth::panel) return G_SOURCE_CONTINUE;
        for (const auto& job : state.jobs) {
            int status = 0;
            if (!read_job_status(job.session, status) && tmux_session_exists(job.session)) return G_SOURCE_CONTINUE;
        }
        update_ready = false;
        execl(update_restart_path.c_str(), update_restart_path.c_str(), "--daemon", static_cast<char*>(nullptr));
        update_status.set("Could not activate the installed update. Run /updates to retry.");
        return G_SOURCE_CONTINUE;
    }, nullptr);
    g_timeout_add_seconds(3600, +[](gpointer) -> gboolean { request_update_check(); return G_SOURCE_CONTINUE; }, nullptr);
    g_timeout_add(150, +[](gpointer) -> gboolean {
        if (state.output_updates && state.output_text) {
            GtkTextBuffer* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.output_text));
            GtkTextIter start, end; gtk_text_buffer_get_bounds(buffer, &start, &end);
            gchar* previous = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
            const std::string body = std::string("Running v") + kKalwerVersion + "\n\n" + update_status.get();
            if (body != previous) gtk_text_buffer_set_text(buffer, body.c_str(), -1);
            g_free(previous);
        }
        return G_SOURCE_CONTINUE;
    }, nullptr);
    state.window = gtk_application_window_new(app);
    g_signal_connect(state.window, "notify::is-active", G_CALLBACK(+[](
            GtkWindow* window, GParamSpec*, gpointer) {
        if (gtk_window_is_active(window) && !state.closing) focus_launcher_input();
    }), nullptr);
    g_signal_connect(state.window,"focus-out-event",G_CALLBACK(+[](GtkWidget*,GdkEventFocus*,gpointer)->gboolean {
        if (!state.hide_on_blur || state.blur_source) return FALSE;
        state.blur_source=g_timeout_add(40,+[](gpointer)->gboolean {
            state.blur_source=0;
            if (!state.window || !gtk_widget_get_visible(state.window) || !state.hide_on_blur ||
                sudo_prompt::password || availability::choices) return G_SOURCE_REMOVE;
            GList* windows=gtk_window_list_toplevels();
            bool owned_focus=false;
            for (GList* it=windows;it;it=it->next)
                if (gtk_window_is_active(GTK_WINDOW(it->data))) { owned_focus=true; break; }
            g_list_free(windows);
            if (!owned_focus) {
                if (notice::timer.hide_after) notice::timer.hide_parent();
                else hide_kalwer();
            }
            return G_SOURCE_REMOVE;
        },nullptr);
        return FALSE;
    }),nullptr);
    gtk_window_set_title(GTK_WINDOW(state.window), "Kalwer");
    refresh_windows_theme(state.window);
    g_signal_connect(state.window,"style-updated",G_CALLBACK(+[](GtkWidget* widget,gpointer) {
        refresh_windows_theme(widget);
    }),nullptr);
    gtk_window_set_icon_name(GTK_WINDOW(state.window), "kalwer");
    gtk_window_set_default_size(GTK_WINDOW(state.window), kWindowWidth, kWindowHeight);
    gtk_window_set_resizable(GTK_WINDOW(state.window), FALSE);
    gtk_window_set_decorated(GTK_WINDOW(state.window), FALSE);
    gtk_window_set_position(GTK_WINDOW(state.window), GTK_WIN_POS_CENTER);
    gtk_window_set_keep_above(GTK_WINDOW(state.window), TRUE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(state.window), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(state.window), TRUE);
    gtk_widget_set_app_paintable(state.window, TRUE);

    GdkScreen* screen = gtk_widget_get_screen(state.window);
    if (GdkVisual* visual = gdk_screen_get_rgba_visual(screen)) {
        gtk_widget_set_visual(state.window, visual);
    }

    state.overlay = gtk_overlay_new();
    state.canvas = gtk_gl_area_new();
    gtk_gl_area_set_has_alpha(GTK_GL_AREA(state.canvas), TRUE);
    gtk_gl_area_set_auto_render(GTK_GL_AREA(state.canvas), FALSE);
    gtk_gl_area_set_required_version(GTK_GL_AREA(state.canvas), 4, 3);
    gtk_widget_set_size_request(state.canvas, kWindowWidth, kWindowHeight);
    gtk_widget_add_events(state.canvas, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                                        GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
    gtk_container_add(GTK_CONTAINER(state.overlay), state.canvas);

    state.entry = gtk_entry_new();
    gtk_widget_set_name(state.entry, "kalwer-input-proxy");
    gtk_widget_set_size_request(state.entry, static_cast<int>(kSearchWidth),
                                static_cast<int>(search_height()));
    gtk_widget_set_halign(state.entry, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(state.entry, GTK_ALIGN_START);
    gtk_widget_set_margin_top(state.entry, static_cast<int>(kSearchY));
    gtk_widget_set_opacity(state.entry, 0.0);
    gtk_overlay_add_overlay(GTK_OVERLAY(state.overlay), state.entry);
    gtk_container_add(GTK_CONTAINER(state.window), state.overlay);
    state.icon_theme = gtk_icon_theme_get_default();

    GtkCssProvider* input_css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(input_css,
        "#kalwer-input-proxy { padding-left: 50px; padding-right: 18px; "
        "font-family: 'JetBrainsMono Nerd Font'; font-size: 15px; "
        "background: transparent; border: 0; box-shadow: none; }", -1, nullptr);
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(input_css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(input_css);

    g_signal_connect(state.canvas, "render", G_CALLBACK(on_render), nullptr);
    g_signal_connect(state.canvas, "motion-notify-event", G_CALLBACK(on_motion), nullptr);
    g_signal_connect(state.canvas, "button-press-event", G_CALLBACK(on_button), nullptr);
    g_signal_connect(state.canvas, "scroll-event", G_CALLBACK(on_scroll), nullptr);
    g_signal_connect(state.entry, "key-press-event", G_CALLBACK(on_entry_key), nullptr);
    g_signal_connect(state.entry,"paste-clipboard",G_CALLBACK(+[](GtkEntry* entry,gpointer){
        g_signal_stop_emission_by_name(entry,"paste-clipboard");
        gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),+[](GtkClipboard*,const gchar* raw,gpointer){
            if(!raw || !state.entry)return;
            if(state.inline_view || strchr(raw,'\n') || strchr(raw,'\r')){
                open_inline_input(false);
                auto* buffer=gtk_text_view_get_buffer(GTK_TEXT_VIEW(state.inline_view));
                gtk_text_buffer_begin_user_action(buffer);gtk_text_buffer_delete_selection(buffer,TRUE,TRUE);gtk_text_buffer_insert_at_cursor(buffer,raw,-1);gtk_text_buffer_end_user_action(buffer);
            }else{
                auto* editable=GTK_EDITABLE(state.entry);gint start,end;
                if(gtk_editable_get_selection_bounds(editable,&start,&end))gtk_editable_delete_text(editable,start,end);
                gint position=gtk_editable_get_position(editable);gtk_editable_insert_text(editable,raw,-1,&position);gtk_editable_set_position(editable,position);
            }
        },nullptr);
    }),nullptr);
    g_signal_connect(state.entry, "changed", G_CALLBACK(on_entry_changed), nullptr);
    g_signal_connect(state.entry, "notify::cursor-position",
                     G_CALLBACK(on_entry_cursor_changed), nullptr);
    g_signal_connect(state.entry, "notify::selection-bound",
                     G_CALLBACK(on_entry_cursor_changed), nullptr);
    g_signal_connect(state.window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {
        state.window = nullptr;
        state.canvas = nullptr;
        state.entry = nullptr;
    }), nullptr);

    availability::start();
    if (state.resident) {
        if (!state.held) {
            g_application_hold(G_APPLICATION(app));
            state.held = true;
        }
        gtk_widget_realize(state.window);
        gtk_widget_realize(state.canvas);
        gtk_widget_realize(state.entry);
        schedule_query(1);
        g_idle_add(+[](gpointer) -> gboolean {
            if (state.canvas && !gtk_widget_get_mapped(state.canvas)) warm_launcher_surface();
            return G_SOURCE_REMOVE;
        }, nullptr);
    } else {
        show_popup();
    }
}

void cleanup() {
    if (kalwer::bluetooth::panel) gtk_widget_destroy(kalwer::bluetooth::panel->window);
    startup_prompt::card.close();
    launcher_notice::close();
    if (state.blur_source) g_source_remove(state.blur_source);
    sudo_prompt::cleanup();
    availability::stop();
    notice::timer.clear();
    stop_query();
    if (state.query_delay_source) g_source_remove(state.query_delay_source);
    invalidate_surfaces();
    for (auto& [_, icon] : state.icons) {
        if (icon) g_object_unref(icon);
    }
    state.icons.clear();
}

int run_sudo_askpass(const char* path, const char* prompt) {
    auto* address = g_unix_socket_address_new(path);
    auto* client = g_socket_client_new();
    auto* connection = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), nullptr, nullptr);
    g_object_unref(client);
    g_object_unref(address);
    if (!connection) return EXIT_FAILURE;

    auto* output = g_io_stream_get_output_stream(G_IO_STREAM(connection));
    const auto request = std::string(prompt) + "\n";
    int status = EXIT_FAILURE;
    if (g_output_stream_write_all(output, request.data(), request.size(), nullptr, nullptr, nullptr)) {
        auto* input = g_io_stream_get_input_stream(G_IO_STREAM(connection));
        char buffer[1024];
        bool submitted = false;
        gssize size;
        // Sudo connects this stdout to its private askpass pipe.
        while ((size = g_input_stream_read(input, buffer, sizeof(buffer), nullptr, nullptr)) > 0) {
            submitted = std::fwrite(buffer, 1, size, stdout) == static_cast<size_t>(size);
            explicit_bzero(buffer, sizeof(buffer));
            if (!submitted) break;
        }
        if (size == 0 && submitted && std::fflush(stdout) == 0) status = EXIT_SUCCESS;
    }
    g_object_unref(connection);
    return status;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        if (const char* path = g_getenv("KALWER_SUDO_PROMPT")) return run_sudo_askpass(path, argv[1]);
    }

    std::vector<char*> filtered_arguments;
    filtered_arguments.reserve(argc + 1);
    filtered_arguments.push_back(argv[0]);
    for (int index = 1; index < argc; ++index) {
        if (g_strcmp0(argv[index], "--daemon") == 0) state.resident = true;
        else filtered_arguments.push_back(argv[index]);
    }
    filtered_arguments.push_back(nullptr);

    g_set_prgname("elephant-field");
    GtkApplication* app = gtk_application_new(
        "pl.aridlin.ElephantField", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
    const int status = g_application_run(
        G_APPLICATION(app), static_cast<int>(filtered_arguments.size() - 1),
        filtered_arguments.data());
    cleanup();
    g_object_unref(app);
    return status;
}
