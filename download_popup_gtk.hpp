#pragma once
#include "download_service.hpp"
#include "file_browser_gtk.hpp"
#include <unistd.h>
#include <memory>

namespace kalwer::video_download {

struct Popup : std::enable_shared_from_this<Popup> {
    GtkWidget *host, *box, *entry, *choices, *check, *save, *status;
    std::string server, checked_url;
    Options options;
    bool busy = false, alive = true;
    std::atomic<std::uint64_t> received{0};
    GCancellable* cancel = g_cancellable_new();
    std::function<void()> close;

    ~Popup() { g_object_unref(cancel); }

    void message(const std::string& value) {
        gtk_label_set_text(GTK_LABEL(status), value.c_str());
    }

    void controls() {
        gtk_widget_set_sensitive(entry, !busy);
        gtk_widget_set_sensitive(check, !busy);
        gtk_widget_set_sensitive(choices, !busy && !checked_url.empty());
        const char* selected = gtk_combo_box_get_active_id(GTK_COMBO_BOX(choices));
        gtk_widget_set_sensitive(save, !busy && selected &&
                                      checked_url == gtk_entry_get_text(GTK_ENTRY(entry)));
    }

    struct Job {
        std::shared_ptr<Popup> popup;
        std::string url, kind, height, output, error;
        Options options;
    };

    static void execute(Job& job) {
        auto self = job.popup;
        services::Http http;
        http.cancel = self->cancel;
        const auto directory = std::filesystem::path(g_get_user_config_dir()) / "kalwer";
        g_mkdir_with_parents(directory.c_str(), 0700);
        http.cookie_file = (directory / "download-cookies").string();
        services::Json session(http.request(self->server + "session", "GET", {}, {}, nullptr, 8));
        auto token = services::field(session.object(), "token");
        if (token.size() != 64) throw std::runtime_error("Download server returned an invalid session.");
        const auto form = parameters(token, job.url);
        const std::vector<std::string> headers{
            "Content-Type: application/x-www-form-urlencoded", "Accept: application/json"};
        if (job.output.empty()) {
            services::Json json(http.request(self->server + "formats", "POST", form, headers, nullptr, 65));
            auto object = json.object();
            job.options.title = services::field(object, "title");
            job.options.audio = json_object_has_member(object, "audio") && json_object_get_boolean_member(object, "audio");
            if (auto heights = json_object_get_array_member(object, "heights")) {
                for (guint i = 0; i < json_array_get_length(heights); ++i) {
                    const auto h = json_array_get_int_element(heights, i);
                    if (h > 0 && h <= 1080) job.options.heights.push_back(static_cast<int>(h));
                }
            }
            return;
        }

        auto temporary = job.output + ".part-XXXXXX";
        const int fd = g_mkstemp(temporary.data());
        if (fd < 0) throw std::runtime_error("Could not create the download file.");
        ::close(fd);
        try {
            std::ofstream file(temporary, std::ios::binary);
            if (!file) throw std::runtime_error("Could not open the download file.");
            services::Http::Stream stream{file, self->received, job.kind == "mp3" ? "audio/mpeg" : "video/mp4"};
            http.request(self->server + "download", "POST", form + "&kind=" + job.kind + "&height=" +
                         job.height, headers, nullptr, 3700, &stream);
            file.close();
            if (!file || self->received == 0 || g_cancellable_is_cancelled(self->cancel) ||
                g_rename(temporary.c_str(), job.output.c_str()) != 0)
                throw std::runtime_error("The download could not be saved.");
        } catch (...) {
            g_unlink(temporary.c_str());
            throw;
        }
    }

    void start(std::string kind = {}, std::string height = {}, std::string output = {}) {
        if (busy) return;
        const std::string url = gtk_entry_get_text(GTK_ENTRY(entry));
        if (url.empty()) {
            message("Paste a video link.");
            gtk_widget_grab_focus(entry);
            return;
        }
        busy = true;
        received = 0;
        if (output.empty()) {
            checked_url.clear();
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(choices));
        } else {
            auto* source = g_timeout_source_new(200);
            g_source_set_callback(source, +[](gpointer data) -> gboolean {
                const auto& p = *static_cast<std::shared_ptr<Popup>*>(data);
                if (!p->alive || !p->busy) return G_SOURCE_REMOVE;
                if (auto bytes = p->received.load())
                    p->message(progress(bytes));
                return G_SOURCE_CONTINUE;
            }, new std::shared_ptr<Popup>(shared_from_this()),
               +[](gpointer p) { delete static_cast<std::shared_ptr<Popup>*>(p); });
            g_source_attach(source, nullptr);
            g_source_unref(source);
        }
        message(output.empty() ? "Checking link…" : "Starting download…");
        controls();
        auto* task = g_task_new(nullptr, cancel, +[](GObject*, GAsyncResult* result, gpointer) {
            auto& job = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
            auto& p = *job.popup;
            if (!p.alive) return;
            p.busy = false;
            if (!job.error.empty()) p.message(job.error);
            else if (!job.output.empty()) p.message("Saved " + std::filesystem::path(job.output).filename().string());
            else {
                p.checked_url = job.url;
                p.options = std::move(job.options);
                for (const int height : p.options.heights) {
                    const auto id = std::to_string(height);
                    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(p.choices), id.c_str(), ("MP4 · " + id + "p").c_str());
                }
                if (p.options.audio)
                    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(p.choices), "mp3", "MP3 audio");
                gtk_combo_box_set_active(GTK_COMBO_BOX(p.choices), 0);
                p.message(p.options.title);
            }
            p.controls();
        }, nullptr);
        auto* job = new Job{shared_from_this(), url, std::move(kind), std::move(height), std::move(output), {}, {}};
        g_task_set_task_data(task, job, +[](gpointer p) { delete static_cast<Job*>(p); });
        g_task_run_in_thread(task, +[](GTask* task, gpointer, gpointer data, GCancellable*) {
            auto& job = *static_cast<Job*>(data);
            try { execute(job); }
            catch (const std::exception& e) { job.error = e.what(); }
            g_task_return_boolean(task, TRUE);
        });
        g_object_unref(task);
    }

    void choose_file() {
        if (busy) return;
        const char* id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(choices));
        if (!id) return;
        const std::string value = id;
        const std::string kind = value == "mp3" ? "mp3" : "mp4";
        auto* dialog = gtk_file_chooser_native_new("Save video download", GTK_WINDOW(host),
                            GTK_FILE_CHOOSER_ACTION_SAVE, "Save", "Cancel");
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), filename(options.title, kind).c_str());
        const char* directory = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
        if (!directory || !g_file_test(directory, G_FILE_TEST_IS_DIR)) {
            const auto downloads = std::filesystem::path(g_get_home_dir()) / "Downloads";
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog),
                g_file_test(downloads.c_str(), G_FILE_TEST_IS_DIR) ? downloads.c_str() : g_get_home_dir());
        } else {
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), directory);
        }
        if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT && alive) {
            auto* path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
            if (path) start(kind, value == "mp3" ? "" : value, path);
            g_free(path);
        }
        g_object_unref(dialog);
    }
};

inline GtkWidget* create(GtkWidget* host, const std::string& server, const std::string& link,
                         std::function<void()> close) {
    auto p = std::make_shared<Popup>();
    p->host = host;
    p->server = server;
    p->close = std::move(close);
    p->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_name(p->box, "kalwer-file-content");
    gtk_style_context_add_class(gtk_widget_get_style_context(host), "kalwer-file-host");
    auto* css = files::apply_file_style(host);
    g_object_set_data_full(G_OBJECT(host), "kalwer-download-style", css, +[](gpointer provider) {
        gtk_style_context_remove_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider));
        g_object_unref(provider);
    });
    gtk_container_set_border_width(GTK_CONTAINER(p->box), 12);
    auto* label = gtk_label_new("Video download");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    auto* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(header), label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(p->box), header, FALSE, FALSE, 0);
    auto* close_button = gtk_button_new_with_label("×");
    gtk_box_pack_start(GTK_BOX(header), close_button, FALSE, FALSE, 0);
    g_signal_connect_swapped(close_button, "clicked", G_CALLBACK(+[](Popup* p) { p->close(); }), p.get());
    p->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), "Paste a video link");
    gtk_entry_set_text(GTK_ENTRY(p->entry), link.c_str());
    gtk_box_pack_start(GTK_BOX(p->box), p->entry, FALSE, FALSE, 0);
    p->check = gtk_button_new_with_label("Check link");
    gtk_box_pack_start(GTK_BOX(p->box), p->check, FALSE, FALSE, 0);
    p->choices = gtk_combo_box_text_new();
    gtk_box_pack_start(GTK_BOX(p->box), p->choices, FALSE, FALSE, 0);
    p->save = gtk_button_new_with_label("Save download…");
    gtk_box_pack_start(GTK_BOX(p->box), p->save, FALSE, FALSE, 0);
    p->status = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(p->status), TRUE);
    gtk_widget_set_halign(p->status, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(p->box), p->status, FALSE, FALSE, 0);
    g_signal_connect_swapped(p->check, "clicked", G_CALLBACK(+[](Popup* p) { p->start(); }), p.get());
    g_signal_connect_swapped(p->entry, "activate", G_CALLBACK(+[](Popup* p) { p->start(); }), p.get());
    g_signal_connect_swapped(p->entry, "changed", G_CALLBACK(+[](Popup* p) { p->controls(); }), p.get());
    g_signal_connect_swapped(p->save, "clicked", G_CALLBACK(+[](Popup* p) {
        auto keep_alive = p->shared_from_this();
        p->choose_file();
    }), p.get());
    g_signal_connect_swapped(host, "destroy", G_CALLBACK(+[](Popup* p) {
        p->alive = false;
        g_cancellable_cancel(p->cancel);
    }), p.get());
    g_object_set_data_full(G_OBJECT(host), "kalwer-video-popup", new std::shared_ptr<Popup>(p),
                           +[](gpointer p) { delete static_cast<std::shared_ptr<Popup>*>(p); });
    p->controls();
    if (!link.empty()) p->start();
    else gtk_window_set_focus(GTK_WINDOW(host), p->entry);
    return p->box;
}
}
