// Run in a fresh XDG_CONFIG_HOME under a private graphical session.
#define main kalwer_launcher_main
#include "../main.cpp"
#undef main
#include <cassert>
int main(int argc,char** argv) {
    gtk_init(&argc,&argv);
    state.app=gtk_application_new("pl.aridlin.KalwerSettingsTest",G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(state.app),nullptr,nullptr));
    load_settings();
    assert(!state.hide_on_blur && !state.notice_wide && state.notice_outline==kBarOutline);
    assert(state.notice_icon=="timer");
    state.resident=true;
    assert(automatic_updates);
    assert(kalwer::appearance.theme==0);
    show_settings_window();
    auto* combo=GTK_COMBO_BOX(state.settings_theme);
    assert(gtk_combo_box_get_active(combo)==0);
    gtk_combo_box_set_active(combo,kalwer::windows_theme);
    gchar* name=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(combo));
    assert(g_strcmp0(name,"Windows")==0);
    g_free(name);
    save_settings_window(nullptr,nullptr);
    kalwer::appearance.theme=0;
    load_settings();
    assert(kalwer::appearance.windows());
    show_settings_window();
    assert(gtk_combo_box_get_active(GTK_COMBO_BOX(state.settings_theme))==kalwer::windows_theme);
    gtk_combo_box_set_active(GTK_COMBO_BOX(state.settings_theme),7);
    save_settings_window(nullptr,nullptr);
    show_settings_window();
    assert(gtk_combo_box_get_active(GTK_COMBO_BOX(state.settings_theme))==7);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_updates),FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_blur),TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(state.settings_notice_wide),TRUE);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(state.settings_outline),4);
    gtk_entry_set_text(GTK_ENTRY(state.settings_notice_icon),"");
    save_settings_window(nullptr,nullptr);
    automatic_updates=true; kalwer::appearance.theme=0;
    state.hide_on_blur=false; state.notice_wide=false; state.notice_outline=2; state.notice_icon="timer";
    load_settings();
    assert(!automatic_updates && kalwer::appearance.press());
    assert(state.hide_on_blur && state.notice_wide && state.notice_outline==4 && state.notice_icon.empty());
    g_object_unref(state.app);
}
