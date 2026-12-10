#include "../popup_placement.hpp"
#include <cassert>
#include <iostream>
void settle() {
  auto until = g_get_monotonic_time() + 300000;
  do {
    while (g_main_context_iteration(nullptr, FALSE)) {
    }
    g_usleep(1000);
  } while (g_get_monotonic_time() < until);
}
int main(int argc, char **argv) {
  gtk_init(&argc, &argv);
  auto launcher = GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));
  gtk_window_set_default_size(launcher, 650, 632);
  gtk_window_move(launcher, 635, 720);
  gtk_widget_show_all(GTK_WIDGET(launcher));
  settle();
  auto popup = GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));
  gtk_window_set_default_size(popup, 480, 430);
  gtk_window_set_decorated(popup, FALSE);
  kalwer::place_output_popup(popup, launcher, 635, 27);
  gtk_widget_show_all(GTK_WIDGET(popup));
  settle();
  auto p = static_cast<kalwer::PopupPlacement *>(
      g_object_get_data(G_OBJECT(popup), "kalwer-popup-placement"));
  assert(p);
  GdkRectangle area{};
  gdk_monitor_get_workarea(p->monitor, &area);
  int width = 0, height = 0;
  gtk_window_get_size(popup, &width, &height);
  int launcher_x = 0, launcher_y = 0;
  gtk_window_get_position(launcher, &launcher_x, &launcher_y);
  const auto reveal = kalwer::popup_beside_launcher(
      area, {launcher_x, launcher_y, 650, 632}, width, height, 635, 27);
  const auto offset = kalwer::popup_reveal_offset(popup);
  assert(offset.y > 0);
  assert(reveal.x + offset.x == launcher_x + 635);
  assert(reveal.y + offset.y == launcher_y + 27);

  // The window manager may reposition the launcher as it is dismissed.
  gtk_window_move(launcher, 40, 50);
  settle();
  gtk_widget_hide(GTK_WIDGET(launcher));
  settle();

  const auto corner = kalwer::popup_geometry(area, width, height);
  for (double elapsed : {500., 800., 830., 1010., 1220.}) {
    const double progress = kalwer::popup_corner_progress(elapsed, 800., true);
    kalwer::animate_popup_position(popup, progress);
    settle();
    int x = 0, y = 0;
    gtk_window_get_position(popup, &x, &y);
    const auto expected = kalwer::popup_interpolate(reveal, corner, progress);
    assert(x == expected.x && y == expected.y);
  }
  gtk_widget_destroy(GTK_WIDGET(popup));
  gtk_widget_destroy(GTK_WIDGET(launcher));
  std::cout << "File popup reveals at the launcher and moves to the corner\n";
}
