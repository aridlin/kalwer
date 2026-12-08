#include "../service_popup_gtk.hpp"
#include <cassert>
#include <iostream>
#include <utility>
void wait(const std::function<bool()> &ready) {
  auto end = g_get_monotonic_time() + 30000000;
  while (!ready() && g_get_monotonic_time() < end) {
    while (gtk_events_pending())
      gtk_main_iteration();
    g_usleep(10000);
  }
  assert(ready());
}
int main(int argc, char **argv) {
  gtk_init(&argc, &argv);
  auto host = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  auto root = kalwer::services::create(host, true, [] {});
  gtk_container_add(GTK_CONTAINER(host), root);
  gtk_widget_show_all(host);
  auto ref = static_cast<std::shared_ptr<kalwer::services::Popup> *>(
      g_object_get_data(G_OBJECT(host), "kalwer-service-popup"));
  auto p = *ref;
  wait([&] { return !p->busy; });
  assert(!kalwer::files::entries.empty());
  auto item = std::find_if(kalwer::files::entries.begin(), kalwer::files::entries.end(),
                           [&](const auto &entry) {
    return p->records.at(entry.path).kind == "image";
  });
  assert(item != kalwer::files::entries.end());
  auto path = item->path;
  // Exercise the clipboard without incrementing popularity in production.
  auto &record = p->records.at(path);
  auto id = std::exchange(record.id, "");
  p->open(path, true);
  record.id = std::move(id);
  auto clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  auto link = gtk_clipboard_wait_for_text(clipboard);
  assert(link && p->records.at(path).url == link);
  g_free(link);
  p->open(path, false);
  wait([&] { return !p->busy; });
  assert(g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR));
  assert(gtk_widget_get_visible(p->copy_image_button));
  gtk_button_clicked(GTK_BUTTON(p->copy_image_button));
  auto image = gtk_clipboard_wait_for_image(clipboard);
  assert(image);
  g_object_unref(image);
  p->choose();
  assert(p->choosing);
  p->upload_form(path);
  assert(GTK_IS_ENTRY(gtk_window_get_focus(GTK_WINDOW(host))));
  GdkEventKey typed{};
  typed.keyval = GDK_KEY_a;
  assert(!kalwer::files::key(&typed));
  p->restore();
  wait([&] { return !p->busy; });
  assert(!p->choosing);
  assert(GTK_IS_COMBO_BOX(p->category));
  auto end = g_get_monotonic_time() + 500000;
  while (g_get_monotonic_time() < end) {
    while (gtk_events_pending())
      gtk_main_iteration();
    g_usleep(10000);
  }
  assert(kalwer::files::service_mode);
  assert(!kalwer::files::entries.empty());
  assert(kalwer::files::entries.front().path.find("service-media") !=
         std::string::npos);
  gtk_widget_destroy(host);
  while (gtk_events_pending())
    gtk_main_iteration();
  assert(!p->alive);
  std::cout << "Memes popup catalog, download/copy, upload picker return and "
               "cleanup passed.\n";
}
