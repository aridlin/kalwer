#include "../service_popup_gtk.hpp"
#include <cassert>
#include <iostream>

using namespace kalwer;

// Only the test executable redirects Binup requests to the loopback fixture.
extern "C" CURLcode __real_curl_easy_perform(CURL *);
extern "C" CURLcode __wrap_curl_easy_perform(CURL *curl) {
  char *url = nullptr;
  curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);
  std::string base = services::bin_base;
  if (!url || !std::string_view(url).starts_with(base + "/"))
    return CURLE_URL_MALFORMAT;
  std::string local =
      std::string("http://127.0.0.1:") + g_getenv("PORT") + (url + base.size());
  curl_easy_setopt(curl, CURLOPT_URL, local.c_str());
  curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
  return __real_curl_easy_perform(curl);
}

GtkWidget *button(GtkWidget *root, const char *name) {
  if (GTK_IS_BUTTON(root) &&
      !g_strcmp0(gtk_button_get_label(GTK_BUTTON(root)), name))
    return root;
  if (!GTK_IS_CONTAINER(root))
    return nullptr;
  GtkWidget *found = nullptr;
  auto children = gtk_container_get_children(GTK_CONTAINER(root));
  for (auto child = children; child && !found; child = child->next)
    found = button(GTK_WIDGET(child->data), name);
  g_list_free(children);
  return found;
}

int main(int argc, char **argv) {
  gtk_init(&argc, &argv);
  auto host = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_default_size(GTK_WINDOW(host), 452, 397);
  auto root = services::create(host, false, [] {});
  gtk_container_add(GTK_CONTAINER(host), root);
  gtk_widget_show_all(host);
  auto p = *static_cast<std::shared_ptr<services::Popup> *>(
      g_object_get_data(G_OBJECT(host), "kalwer-service-popup"));
  auto settle = [&] {
    auto until = g_get_monotonic_time() + 5000000;
    while (p->busy && g_get_monotonic_time() < until) {
      while (g_main_context_iteration(nullptr, FALSE)) {
      }
      g_usleep(2000);
    }
    assert(!p->busy);
  };
  auto capture = [&](const char *name) {
    if (!g_getenv("SCREENSHOT"))
      return;
    auto end = g_get_monotonic_time() + 250000;
    while (g_get_monotonic_time() < end) {
      while (g_main_context_iteration(nullptr, FALSE)) {
      }
      g_usleep(2000);
    }
    auto pix = gdk_pixbuf_get_from_window(
        gtk_widget_get_window(host), 0, 0, gtk_widget_get_allocated_width(host),
        gtk_widget_get_allocated_height(host));
    auto path = std::string(g_getenv("SCREENSHOT")) + name + ".png";
    assert(gdk_pixbuf_save(pix, path.c_str(), "png", nullptr, nullptr));
    g_object_unref(pix);
  };
  auto board = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  auto paste = [&] {
    auto control = button(p->controls, "Clipboard");
    assert(control && gtk_widget_get_visible(p->controls));
    gtk_button_clicked(GTK_BUTTON(control));
    settle();
  };
  auto confirm = [&] {
    assert(p->choosing && p->upload_box);
    gtk_button_clicked(GTK_BUTTON(button(p->upload_box, "Upload")));
    settle();
    if (p->choosing)
      std::cerr << gtk_label_get_text(GTK_LABEL(files::status)) << std::endl;
    assert(!p->choosing);
    auto link = gtk_clipboard_wait_for_text(board);
    assert(link && g_str_has_prefix(link, "https://bin.aridlin.pl/file/"));
    g_free(link);
  };
  settle();
  capture("gallery");
  gtk_clipboard_clear(board);
  paste();
  assert(!p->choosing);
  gtk_clipboard_set_text(board, "cancel me", -1);
  gtk_widget_grab_focus(button(p->controls, "Clipboard"));
  GdkEventKey event{};
  event.type = GDK_KEY_PRESS;
  event.state = GDK_CONTROL_MASK;
  event.keyval = GDK_KEY_v;
  gboolean handled = FALSE;
  g_signal_emit_by_name(host, "key-press-event", &event, &handled);
  settle();
  assert(handled && p->choosing);
  gtk_button_clicked(GTK_BUTTON(button(p->upload_box, "Cancel")));
  settle();
  assert(!p->choosing);
  gtk_clipboard_set_text(board, "Zażółć 👋\nhttps://example.org/a?b=1", -1);
  paste();
  capture("text");
  gtk_clipboard_set_text(board, "changed after review", -1);
  confirm();
  auto pix = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 960, 540);
  gdk_pixbuf_fill(pix, 0x9a36db80);
  gtk_clipboard_set_image(board, pix);
  g_object_unref(pix);
  paste();
  capture("image");
  confirm();
  std::string dir = g_getenv("TEST_ROOT");
  files::copy_path(dir);
  paste();
  assert(!p->choosing);
  auto file = dir + "/Łódź #1.bin";
  files::copy_path(file);
  gtk_button_clicked(GTK_BUTTON(button(p->controls, "Upload")));
  auto picker_clipboard = button(files::toolbar, "Clipboard");
  assert(picker_clipboard && gtk_widget_get_visible(picker_clipboard));
  gtk_button_clicked(GTK_BUTTON(picker_clipboard));
  settle();
  confirm();
  GtkTargetEntry target{const_cast<char *>("x-special/gnome-copied-files"), 0,
                        0};
  std::string value =
      "copy\n" + files::uri(file) + "\n" + files::uri(dir + "/b.txt");
  assert(gtk_clipboard_set_with_data(
      board, &target, 1,
      +[](GtkClipboard *, GtkSelectionData *d, guint, gpointer data) {
        auto &list = *static_cast<std::string *>(data);
        gtk_selection_data_set(d, gtk_selection_data_get_target(d), 8,
                               reinterpret_cast<const guchar *>(list.data()),
                               list.size());
      },
      nullptr, &value));
  paste();
  capture("files");
  confirm();
  gtk_widget_destroy(host);
  assert(!p->alive);
  std::cout
      << "Binup clipboard review, cancellation, upload and link copy passed.\n";
}
