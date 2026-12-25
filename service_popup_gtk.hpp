#pragma once
#include "file_browser_gtk.hpp"
#include <map>
#include <memory>
#include <string_view>
namespace kalwer::services {
struct Popup : std::enable_shared_from_this<Popup> {
  GtkWidget *host, *root, *controls, *category = nullptr, *upload_box = nullptr;
  GtkWidget *copy_image_button = nullptr;
  bool meme, alive = true, busy = false, choosing = false, pending_open = false;
  bool fetching = false;
  unsigned serial = 0;
  int next = -1;
  std::string query, cat = "all";
  std::map<std::string, Item> records;
  std::vector<std::string> categories;
  GCancellable *cancel = g_cancellable_new();
  std::function<void()> close;
  Popup(GtkWidget *w, bool m, std::function<void()> c)
      : host(w), meme(m), close(std::move(c)) {}
  ~Popup() { g_object_unref(cancel); }
  void status(const std::string &text) {
    gtk_label_set_text(GTK_LABEL(files::status), text.c_str());
  }
  struct Work {
    std::shared_ptr<Popup> session;
    unsigned serial;
    std::function<void()> work, done;
    std::string error;
  };
  void async(std::function<void()> work, std::function<void()> done) {
    auto job = new Work{
        shared_from_this(), serial, std::move(work), std::move(done), {}};
    auto task = g_task_new(
        nullptr, cancel,
        +[](GObject *, GAsyncResult *result, gpointer) {
          auto w = static_cast<Work *>(g_task_get_task_data(G_TASK(result)));
          if (!w->session->alive || w->serial != w->session->serial)
            return;
          w->session->busy = false;
          w->session->fetching = false;
          if (!w->error.empty())
            w->session->status(w->error);
          else
            w->done();
        },
        nullptr);
    g_task_set_task_data(
        task, job, +[](gpointer p) { delete static_cast<Work *>(p); });
    g_task_run_in_thread(
        task, +[](GTask *t, gpointer, gpointer data, GCancellable *) {
          auto w = static_cast<Work *>(data);
          try {
            w->work();
          } catch (const std::exception &e) {
            w->error = e.what();
          }
          g_task_return_boolean(t, TRUE);
        });
    g_object_unref(task);
  }
  void bind() {
    auto weak = weak_from_this();
    files::service_mode = true;
    gtk_widget_hide(files::places);
    gtk_widget_set_no_show_all(files::places, TRUE);
    if (category)
      gtk_widget_show(category);
    gtk_widget_hide(files::toolbar);
    gtk_widget_set_no_show_all(files::toolbar, TRUE);
    gtk_widget_show(controls);
    files::external_open = [weak](const auto &path) {
      if (auto p = weak.lock())
        p->open(path, false);
    };
    files::external_copy = [weak](const auto &path) {
      if (auto p = weak.lock())
        p->open(path, true);
    };
    files::external_search = [weak](const auto &text) {
      if (auto p = weak.lock()) {
        if (p->query == text)
          return;
        p->query = text;
        p->fetch(false);
      }
    };
    files::external_activate = [weak] {
      if (auto p = weak.lock()) {
        auto text = std::string(gtk_entry_get_text(GTK_ENTRY(files::search)));
        if (text != p->query) {
          p->query = text;
          p->pending_open = true;
          p->fetch(false);
        } else if (p->busy)
          p->pending_open = true;
        else
          files::first_match(true);
      }
    };
    files::external_more = [weak] {
      if (auto p = weak.lock()) {
        auto a = gtk_scrolled_window_get_vadjustment(
            GTK_SCROLLED_WINDOW(files::scroller));
        if (p->next >= 0 && !p->busy &&
            gtk_adjustment_get_upper(a) - gtk_adjustment_get_value(a) -
                    gtk_adjustment_get_page_size(a) <
                gtk_adjustment_get_page_size(a))
          p->fetch(true);
      }
    };
    files::external_escape = [weak] {
      if (auto p = weak.lock()) {
        if (p->choosing) {
          p->restore();
          return true;
        }
      }
      return false;
    };
  }
  files::Entry entry(const Item &item) {
    auto path = cached_name(item.url, item.name);
    records[path] = item;
    auto folded = g_utf8_casefold(item.name.c_str(), -1);
    files::Entry e{path,
                   item.name,
                   item.kind == "image"   ? "image-x-generic"
                   : item.kind == "video" ? "video-x-generic"
                                          : "text-x-generic",
                   item.kind == "image" ? item.thumbnail
                                        : item.kind == "video" ? item.url : "",
                   false,
                   item.modified,
                   folded};
    g_free(folded);
    return e;
  }
  void fetch(bool more) {
    if (!alive || choosing || (more && busy))
      return;
    if (!more) {
      ++serial;
      g_cancellable_cancel(cancel);
      g_object_unref(cancel);
      cancel = g_cancellable_new();
      files::entries.clear();
      records.clear();
      files::refill();
      next = -1;
    }
    busy = fetching = true;
    status("Loading…");
    auto page = std::make_shared<Page>();
    auto q = query, c = cat;
    int offset = more ? next : 0;
    auto token = cancel;
    g_object_ref(token);
    async(
        [page, q, c, offset, token, m = meme] {
          try {
            *page = m ? memes(q, c, offset, token) : bin_items(token);
          } catch (...) {
            g_object_unref(token);
            throw;
          }
          g_object_unref(token);
        },
        [self = shared_from_this(), page, more] {
          self->next = page->next;
          if (self->meme && self->categories != page->categories) {
            self->categories = page->categories;
            g_signal_handlers_block_matched(self->category, G_SIGNAL_MATCH_DATA,
                                            0, 0, nullptr, nullptr, self.get());
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(self->category));
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(self->category), "all",
                                      "All categories");
            for (const auto &c : page->categories)
              gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(self->category),
                                        c.c_str(), c.c_str());
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(self->category),
                                        self->cat.c_str());
            g_signal_handlers_unblock_matched(self->category,
                                              G_SIGNAL_MATCH_DATA, 0, 0,
                                              nullptr, nullptr, self.get());
          }
          size_t first = files::entries.size();
          for (const auto &item : page->items)
            files::entries.push_back(self->entry(item));
          if (more) {
            for (size_t i = first; i < files::entries.size(); ++i)
              files::matches.push_back(i);
            files::append_page();
          } else
            files::refill();
          self->status(files::entries.empty() ? "No matching items." : "");
          if (self->pending_open) {
            self->pending_open = false;
            files::first_match(true);
          }
        });
  }
  void enable_drag(const std::string &path) {
    auto children = gtk_container_get_children(GTK_CONTAINER(files::grid));
    for (auto l = children; l; l = l->next) {
      auto value = static_cast<const char *>(
          g_object_get_data(G_OBJECT(l->data), "path"));
      if (value && path == value) {
        auto tile = gtk_bin_get_child(GTK_BIN(l->data));
        if (!g_object_get_data(G_OBJECT(tile), "drag-enabled"))
          files::drag(tile, path);
      }
    }
    g_list_free(children);
  }
  void show_file(const std::string &path) {
    if (copy_image_button)
      gtk_widget_set_visible(
          copy_image_button,
          gdk_pixbuf_get_file_info(path.c_str(), nullptr, nullptr) != nullptr);
    files::show_file(path);
  }
  void copy_image() {
    auto image = gdk_pixbuf_new_from_file(files::selected.c_str(), nullptr);
    if (!image) {
      status("Could not copy this image.");
      return;
    }
    gtk_clipboard_set_image(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), image);
    g_object_unref(image);
  }
  void share_link() {
    auto item = records.find(files::selected);
    if (item == records.end())
      return;
    auto escaped = g_uri_escape_string(item->second.url.c_str(), nullptr, FALSE);
    auto address = std::string("mailto:?body=") + escaped;
    g_free(escaped);
    if (!gtk_show_uri_on_window(GTK_WINDOW(host), address.c_str(),
                                GDK_CURRENT_TIME, nullptr))
      status("Could not open your email app.");
  }
  void open(const std::string &path, bool copy) {
    if (path.empty())
      return;
    auto found = records.find(path);
    if (meme && copy) {
      if (found != records.end()) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                               found->second.url.c_str(), -1);
        if (found->second.id.empty())
          return;
        auto task = g_task_new(nullptr, nullptr, nullptr, nullptr);
        g_task_set_task_data(task, new std::string(found->second.id),
                             +[](gpointer data) { delete static_cast<std::string *>(data); });
        g_task_run_in_thread(task, +[](GTask *job, gpointer, gpointer data, GCancellable *) {
          try {
            count_meme_copy(*static_cast<std::string *>(data));
          } catch (const std::exception &) {
            g_warning("Kalwer could not record a meme copy.");
          }
          g_task_return_boolean(job, TRUE);
        });
        g_object_unref(task);
      }
      return;
    }
    const bool cached = g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR);
    const bool copy_text =
        copy && !meme && found != records.end() && found->second.textual;
    if (cached && !copy_text) {
      if (copy)
        files::copy_path(path);
      else
        show_file(path);
      return;
    }
    if (found == records.end() || busy)
      return;
    busy = true;
    status(cached ? "Loading…" : "Downloading…");
    auto item = found->second;
    auto result = std::make_shared<std::string>();
    auto text = std::make_shared<std::string>();
    auto token = std::shared_ptr<GCancellable>(
        G_CANCELLABLE(g_object_ref(cancel)), g_object_unref);
    async(
        [result, text, item, path, cached, copy_text, token] {
          *result = cached ? path : download(item.url, item.name,
                                              1024ULL * 1024 * 1024, token.get());
          if (copy_text) {
            char *contents = nullptr;
            gsize length = 0;
            if (!g_file_get_contents(result->c_str(), &contents, &length, nullptr))
              throw std::runtime_error("Could not read this text.");
            std::unique_ptr<char, decltype(&g_free)> bytes(contents, g_free);
            std::string_view source(contents, length);
            if (source.starts_with("\xef\xbb\xbf"))
              source.remove_prefix(3);
            if (g_utf8_validate(source.data(), source.size(), nullptr))
              text->assign(source);
            else {
              std::unique_ptr<char, decltype(&g_free)> valid(
                  g_utf8_make_valid(source.data(), source.size()), g_free);
              text->assign(valid.get());
            }
          }
        },
        [self = shared_from_this(), result, text, copy, copy_text] {
          self->status("");
          self->enable_drag(*result);
          if (copy_text)
            gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                   text->c_str(), text->size());
          else if (copy)
            files::copy_path(*result);
          else
            self->show_file(*result);
        });
  }
  void key_dialog() {
    auto dialog = gtk_dialog_new_with_buttons(
        "Memes upload key", GTK_WINDOW(host), GTK_DIALOG_DESTROY_WITH_PARENT,
        "Cancel", GTK_RESPONSE_CANCEL, "Save", GTK_RESPONSE_ACCEPT, nullptr);
    auto box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    auto input = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(input), FALSE);
    gtk_entry_set_text(GTK_ENTRY(input), upload_key().c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(input), "Private upload key");
    gtk_box_pack_start(GTK_BOX(box), input, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(dialog), "key", input);
    g_signal_connect(
        dialog, "response",
        G_CALLBACK(+[](GtkDialog *dialog, int response, gpointer) {
          if (response == GTK_RESPONSE_ACCEPT) {
            auto input = GTK_ENTRY(g_object_get_data(G_OBJECT(dialog), "key"));
            auto key = std::string(gtk_entry_get_text(input));
            if (!std::regex_match(key, std::regex("[a-f0-9]{64}")))
              return;
            auto path = key_path();
            auto parent = g_path_get_dirname(path.c_str());
            g_mkdir_with_parents(parent, 0700);
            g_free(parent);
            g_file_set_contents(path.c_str(), key.c_str(), key.size(), nullptr);
            g_chmod(path.c_str(), 0600);
          }
          gtk_widget_destroy(GTK_WIDGET(dialog));
        }),
        nullptr);
    gtk_widget_show_all(dialog);
  }
  void choose() {
    if (busy)
      return;
    choosing = true;
    ++serial;
    files::external_more = {};
    files::external_search = {};
    files::external_activate = {};
    files::external_copy = {};
    files::service_mode = false;
    gtk_widget_set_no_show_all(files::places, FALSE);
    gtk_widget_show(files::places);
    if (category)
      gtk_widget_hide(category);
    gtk_widget_hide(controls);
    gtk_widget_set_no_show_all(files::toolbar, FALSE);
    gtk_widget_show(files::toolbar);
    auto weak = weak_from_this();
    files::external_open = [weak](const std::string &path) {
      if (auto self = weak.lock()) {
        if (self->busy)
          return;
        if (g_file_test(path.c_str(), G_FILE_TEST_IS_DIR))
          files::browse(path);
        else
          self->upload_form(path);
      }
    };
    gtk_entry_set_text(GTK_ENTRY(files::search), "");
    files::browse("");
  }
  void restore() {
    ++files::generation;
    if (files::listing_cancel)
      g_cancellable_cancel(files::listing_cancel);
    files::pending_preview.clear();
    choosing = false;
    files::previewing = false;
    if (upload_box) {
      gtk_widget_destroy(upload_box);
      upload_box = nullptr;
    }
    bind();
    gtk_widget_show(files::browser_tools);
    gtk_stack_set_visible_child_name(GTK_STACK(files::stack), "files");
    auto text = query;
    gtk_entry_set_text(GTK_ENTRY(files::search), text.c_str());
    fetch(false);
  }
  // GTK may deliver clipboard data after another view has opened.
  struct ClipboardRequest {
    std::shared_ptr<Popup> popup;
    unsigned serial;
    bool current() const { return popup->alive && popup->serial == serial; }
    static std::shared_ptr<Popup> finish(gpointer data) {
      std::unique_ptr<ClipboardRequest> request(
          static_cast<ClipboardRequest *>(data));
      if (!request->current())
        return {};
      request->popup->busy = false;
      return request->popup;
    }
  };
  void clipboard() {
    if (meme || upload_box || (busy && !fetching))
      return;
    if (fetching) {
      g_cancellable_cancel(cancel);
      g_object_unref(cancel);
      cancel = g_cancellable_new();
      fetching = false;
    }
    busy = true;
    pending_open = false;
    status("Reading clipboard…");
    gtk_clipboard_request_targets(
        gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
        +[](GtkClipboard *board, GdkAtom *targets, int count, gpointer data) {
          std::unique_ptr<ClipboardRequest> request(
              static_cast<ClipboardRequest *>(data));
          if (!request->current())
            return;
          auto gnome =
              gdk_atom_intern_static_string("x-special/gnome-copied-files");
          if (count > 0 &&
              (gtk_targets_include_uri(targets, count) ||
               std::find(targets, targets + count, gnome) != targets + count)) {
            auto target = gtk_targets_include_uri(targets, count)
                              ? gdk_atom_intern_static_string("text/uri-list")
                              : gnome;
            gtk_clipboard_request_contents(
                board, target,
                +[](GtkClipboard *, GtkSelectionData *selection,
                    gpointer data) {
                  auto p = ClipboardRequest::finish(data);
                  if (!p)
                    return;
                  auto bytes = gtk_selection_data_get_data(selection);
                  int n = gtk_selection_data_get_length(selection);
                  std::string list;
                  if (bytes && n > 0)
                    list.assign(reinterpret_cast<const char *>(bytes), n);
                  if (list.starts_with("copy\n") || list.starts_with("cut\n"))
                    list.erase(0, list.find('\n') + 1);
                  auto uris = g_uri_list_extract_uris(list.c_str());
                  p->review_uris(uris);
                  g_strfreev(uris);
                },
                request.release());
          } else if (count > 0 &&
                     gtk_targets_include_image(targets, count, FALSE)) {
            gtk_clipboard_request_image(
                board,
                +[](GtkClipboard *, GdkPixbuf *image, gpointer data) {
                  auto p = ClipboardRequest::finish(data);
                  if (!p)
                    return;
                  if (image)
                    p->review({}, image);
                  else
                    p->status("Could not read the clipboard image.");
                },
                request.release());
          } else {
            gtk_clipboard_request_text(
                board,
                +[](GtkClipboard *, const gchar *text, gpointer data) {
                  auto p = ClipboardRequest::finish(data);
                  if (!p)
                    return;
                  if (text && *text)
                    p->review({}, nullptr, text);
                  else
                    p->status("Copy text, an image or files first.");
                },
                request.release());
          }
        },
        new ClipboardRequest{shared_from_this(), ++serial});
  }
  void review_uris(gchar **uris) {
    std::vector<std::string> paths;
    std::string links;
    for (auto it = uris; it && *it; ++it) {
      if (!g_str_has_prefix(*it, "file:")) {
        if (!links.empty())
          links += '\n';
        links += *it;
        continue;
      }
      gchar *host = nullptr;
      auto path = g_filename_from_uri(*it, &host, nullptr);
      bool local = !host || !*host || !g_ascii_strcasecmp(host, "localhost");
      g_free(host);
      if (path && local && g_utf8_validate(path, -1, nullptr) &&
          g_file_test(path, G_FILE_TEST_IS_REGULAR) &&
          g_access(path, R_OK) == 0)
        paths.emplace_back(path);
      else {
        g_free(path);
        status("Copy readable local files only.");
        return;
      }
      g_free(path);
    }
    if (paths.size() > 16)
      status("Choose up to 16 files.");
    else if (!paths.empty() && links.empty())
      review(paths);
    else if (paths.empty() && !links.empty() &&
             g_utf8_validate(links.c_str(), -1, nullptr))
      review({}, nullptr, links.c_str());
    else
      status("Copy text, an image or local files.");
  }
  void upload_form(const std::string &path) { review({path}); }
  struct Upload {
    std::shared_ptr<Popup> self;
    std::vector<std::string> paths;
    std::shared_ptr<GdkPixbuf> image;
    GtkWidget *name = nullptr, *category = nullptr, *text = nullptr;
  };
  void review(const std::vector<std::string> &paths, GdkPixbuf *image = nullptr,
              const char *text = nullptr) {
    // A folder listing started in the picker must not replace the review.
    if (files::listing_cancel) {
      ++files::generation;
      g_cancellable_cancel(files::listing_cancel);
    }
    if (files::previewing)
      files::back();
    choosing = true;
    files::external_more = {};
    files::external_search = {};
    files::external_activate = {};
    gtk_widget_hide(controls);
    status("");
    if (upload_box)
      gtk_widget_destroy(upload_box);
    upload_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_stack_add_named(GTK_STACK(files::stack), upload_box, "upload");
    auto data = new Upload{shared_from_this(), paths, {}};
    auto add = [&](GtkWidget *child, bool expand = false) {
      gtk_box_pack_start(GTK_BOX(upload_box), child, expand, expand, 4);
    };
    if (image) {
      data->image = std::shared_ptr<GdkPixbuf>(GDK_PIXBUF(g_object_ref(image)),
                                               g_object_unref);
      int w = gdk_pixbuf_get_width(image), h = gdk_pixbuf_get_height(image);
      double scale = std::min({1., 300. / w, 160. / h});
      auto thumb = gdk_pixbuf_scale_simple(image, std::max(1, int(w * scale)),
                                           std::max(1, int(h * scale)),
                                           GDK_INTERP_BILINEAR);
      add(gtk_image_new_from_pixbuf(thumb), true);
      g_object_unref(thumb);
    } else if (text) {
      auto scroll = gtk_scrolled_window_new(nullptr, nullptr);
      data->text = gtk_text_view_new();
      auto view = GTK_TEXT_VIEW(data->text);
      gtk_text_view_set_left_margin(view, 8);
      gtk_text_view_set_right_margin(view, 8);
      gtk_text_view_set_top_margin(view, 6);
      gtk_widget_set_name(data->text, "binup-clipboard-text");
      gtk_text_view_set_wrap_mode(view, GTK_WRAP_WORD_CHAR);
      gtk_text_buffer_set_text(gtk_text_view_get_buffer(view), text, -1);
      gtk_container_add(GTK_CONTAINER(scroll), data->text);
      add(scroll, true);
    } else {
      auto box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
      for (const auto &path : paths) {
        auto label =
            gtk_label_new(std::filesystem::path(path).filename().c_str());
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_tooltip_text(label, path.c_str());
        gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
      }
      if (paths.size() > 1) {
        auto scroll = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                       GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_container_add(GTK_CONTAINER(scroll), box);
        add(scroll, true);
      } else
        add(box);
    }
    if (paths.size() <= 1) {
      data->name = gtk_entry_new();
      auto name = paths.empty()
                      ? std::string("clipboard")
                      : std::filesystem::path(paths.front()).stem().string();
      gtk_entry_set_text(GTK_ENTRY(data->name), name.c_str());
      add(data->name);
    }
    if (meme) {
      data->category = gtk_combo_box_text_new();
      for (const auto &c : categories)
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data->category), c.c_str(),
                                  c.c_str());
      gtk_combo_box_set_active(GTK_COMBO_BOX(data->category), 0);
      if (cat != "all")
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(data->category), cat.c_str());
      add(data->category);
    }
    auto actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    add(actions);
    auto send = gtk_button_new_with_label("Upload");
    auto back = gtk_button_new_with_label("Cancel");
    gtk_box_pack_start(GTK_BOX(actions), send, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(actions), back, TRUE, TRUE, 0);
    g_object_set_data_full(
        G_OBJECT(send), "upload", data,
        +[](gpointer p) { delete static_cast<Upload *>(p); });
    g_signal_connect(send, "clicked", G_CALLBACK(+[](GtkWidget *, gpointer p) {
                       auto w = static_cast<Upload *>(p);
                       w->self->send(*w);
                     }),
                     data);
    g_signal_connect_swapped(back, "clicked",
                             G_CALLBACK(+[](Popup *p) { p->restore(); }), this);
    gtk_widget_hide(files::toolbar);
    gtk_widget_hide(files::browser_tools);
    gtk_widget_show_all(upload_box);
    gtk_stack_set_visible_child_name(GTK_STACK(files::stack), "upload");
    gtk_widget_grab_focus(data->name ? data->name : back);
  }
  void send(const Upload &upload) {
    if (busy)
      return;
    if (meme && upload_key().empty()) {
      key_dialog();
      return;
    }
    auto id = upload.category
                  ? gtk_combo_box_get_active_id(GTK_COMBO_BOX(upload.category))
                  : nullptr;
    std::string category = id ? id : "";
    std::string name =
        upload.name ? gtk_entry_get_text(GTK_ENTRY(upload.name)) : "";
    if (!meme && upload.name &&
        (name.empty() || name.find_first_of("/\\\r\n") != std::string::npos)) {
      status("Enter a valid file name.");
      return;
    }
    std::string text;
    if (upload.text) {
      auto buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(upload.text));
      GtkTextIter start, end;
      gtk_text_buffer_get_bounds(buffer, &start, &end);
      auto value = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
      text = value;
      g_free(value);
      if (text.empty()) {
        status("Enter some text first.");
        return;
      }
    }
    busy = true;
    status("Uploading…");
    auto result = std::make_shared<std::string>();
    auto token = std::shared_ptr<GCancellable>(
        G_CANCELLABLE(g_object_ref(cancel)), g_object_unref);
    async(
        [m = meme, result, paths = upload.paths, category, name, token,
         image = upload.image, text = std::move(text)]() mutable {
          if (m) {
            *result = upload_meme(paths.front(), category, name, token.get());
            return;
          }
          std::vector<BinFile> files;
          if (image) {
            gchar *data = nullptr;
            gsize length = 0;
            if (!gdk_pixbuf_save_to_buffer(image.get(), &data, &length, "png",
                                           nullptr, nullptr))
              throw std::runtime_error("Could not encode the clipboard image.");
            std::unique_ptr<gchar, decltype(&g_free)> bytes(data, g_free);
            files.push_back({name + ".png", std::string(data, length)});
          } else if (!text.empty()) {
            files.push_back({name + ".txt", std::move(text)});
          } else {
            for (const std::filesystem::path path : paths) {
              auto filename = paths.size() == 1
                                  ? name + path.extension().string()
                                  : path.filename().string();
              files.push_back({filename, path});
            }
          }
          for (auto &url : upload_bin(std::move(files), token.get())) {
            if (!result->empty())
              *result += '\n';
            *result += url;
          }
        },
        [self = shared_from_this(), result] {
          gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                 result->c_str(), result->size());
          self->restore();
          self->status("Uploaded. Link copied.");
        });
  }
  void text_form() {
    if (busy)
      return;
    choosing = true;
    gtk_widget_hide(controls);
    files::external_more = {};
    files::external_search = {};
    files::external_activate = {};
    upload_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_stack_add_named(GTK_STACK(files::stack), upload_box, "text");
    auto input = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(input), GTK_WRAP_WORD_CHAR);
    auto scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), input);
    gtk_box_pack_start(GTK_BOX(upload_box), scroll, TRUE, TRUE, 0);
    auto button = gtk_button_new_with_label("Continue");
    gtk_box_pack_start(GTK_BOX(upload_box), button, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(button), "input", input);
    g_signal_connect(
        button, "clicked", G_CALLBACK(+[](GtkWidget *button, gpointer data) {
          auto self = static_cast<Popup *>(data);
          auto view =
              GTK_TEXT_VIEW(g_object_get_data(G_OBJECT(button), "input"));
          auto buffer = gtk_text_view_get_buffer(view);
          GtkTextIter a;
          GtkTextIter b;
          gtk_text_buffer_get_bounds(buffer, &a, &b);
          auto text = gtk_text_buffer_get_text(buffer, &a, &b, FALSE);
          auto path = cache_root() + "/text-" +
                      std::to_string(g_get_monotonic_time()) + ".txt";
          if (*text)
            g_file_set_contents(path.c_str(), text, -1, nullptr);
          g_free(text);
          self->upload_form(path);
        }),
        this);
    gtk_widget_hide(files::toolbar);
    gtk_widget_hide(files::browser_tools);
    gtk_widget_show_all(upload_box);
    gtk_stack_set_visible_child_name(GTK_STACK(files::stack), "text");
  }
};
inline GtkWidget *create(GtkWidget *host, bool meme,
                         std::function<void()> close) {
  auto session = std::make_shared<Popup>(host, meme, std::move(close));
  session->root = files::create(host, "", session->close, false);
  if (meme) {
    gtk_style_context_add_class(gtk_widget_get_style_context(session->root), "kalwer-memes");
    auto action = [&](const char *label, GCallback callback) {
      auto button = gtk_button_new_with_label(label);
      gtk_box_pack_start(GTK_BOX(files::preview_actions), button, FALSE, FALSE, 0);
      g_signal_connect_swapped(button, "clicked", callback, session.get());
      return button;
    };
    action("Share", G_CALLBACK(+[](Popup *p) { p->share_link(); }));
    session->copy_image_button =
        action("Copy image", G_CALLBACK(+[](Popup *p) { p->copy_image(); }));
    gtk_widget_set_no_show_all(session->copy_image_button, TRUE);
  }
  session->controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  auto title = gtk_label_new(meme ? "Memes" : "Binup");
  gtk_box_pack_start(GTK_BOX(session->controls), title, TRUE, TRUE, 0);
  auto action = [&](const char *label, GCallback callback) {
    auto b = gtk_button_new_with_label(label);
    gtk_box_pack_start(GTK_BOX(session->controls), b, FALSE, FALSE, 0);
    g_signal_connect_swapped(b, "clicked", callback, session.get());
  };
  action("Upload", G_CALLBACK(+[](Popup *p) { p->choose(); }));
  if (!meme) {
    auto paste = G_CALLBACK(+[](Popup *p) { p->clipboard(); });
    action("Clipboard", paste);
    auto button = gtk_button_new_with_label("Clipboard");
    gtk_box_pack_start(GTK_BOX(files::toolbar), button, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(files::toolbar), button, 3);
    gtk_widget_show(button);
    g_signal_connect_swapped(button, "clicked", paste, session.get());
    g_signal_connect(host, "key-press-event",
                     G_CALLBACK(+[](GtkWidget *host, GdkEventKey *key,
                                    gpointer data) -> gboolean {
                       auto p = static_cast<Popup *>(data);
                       auto focus = gtk_window_get_focus(GTK_WINDOW(host));
                       if (p->upload_box || !(key->state & GDK_CONTROL_MASK) ||
                           gdk_keyval_to_lower(key->keyval) != GDK_KEY_v ||
                           GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus))
                         return FALSE;
                       p->clipboard();
                       return TRUE;
                     }),
                     session.get());
  }
  action("Text", G_CALLBACK(+[](Popup *p) { p->text_form(); }));
  if (meme)
    action("Key", G_CALLBACK(+[](Popup *p) { p->key_dialog(); }));
  action("↻", G_CALLBACK(+[](Popup *p) { p->fetch(false); }));
  action("×", G_CALLBACK(+[](Popup *p) { p->close(); }));
  gtk_box_pack_start(GTK_BOX(session->root), session->controls, FALSE, FALSE,
                     0);
  gtk_box_reorder_child(GTK_BOX(session->root), session->controls, 0);
  files::clear(files::places);
  if (meme) {
    session->category = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(session->category), "all",
                              "All categories");
    gtk_combo_box_set_active(GTK_COMBO_BOX(session->category), 0);
    gtk_box_pack_start(GTK_BOX(session->root), session->category, FALSE, FALSE,
                       0);
    gtk_box_reorder_child(GTK_BOX(session->root), session->category, 1);
    g_signal_connect(session->category, "changed",
                     G_CALLBACK(+[](GtkComboBox *combo, gpointer data) {
                       auto p = static_cast<Popup *>(data);
                       auto id = gtk_combo_box_get_active_id(combo);
                       p->cat = id ? id : "all";
                       p->fetch(false);
                     }),
                     session.get());
  }
  g_object_set_data_full(
      G_OBJECT(host), "kalwer-service-popup",
      new std::shared_ptr<Popup>(session), +[](gpointer p) {
        auto ref = static_cast<std::shared_ptr<Popup> *>(p);
        (*ref)->alive = false;
        g_cancellable_cancel((*ref)->cancel);
        delete ref;
      });
  g_signal_connect(
      host, "destroy", G_CALLBACK(+[](GtkWidget *host, gpointer) {
        auto p = static_cast<std::shared_ptr<Popup> *>(
            g_object_get_data(G_OBJECT(host), "kalwer-service-popup"));
        if (p) {
          (*p)->alive = false;
          g_cancellable_cancel((*p)->cancel);
        }
      }),
      nullptr);
  session->bind();
  session->fetch(false);
  return session->root;
}
} // namespace kalwer::services
