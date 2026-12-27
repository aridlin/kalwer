#pragma once
#include "appearance.hpp"
#include "bluetooth.hpp"
#include <gtk/gtk.h>
#include <memory>

namespace kalwer::bluetooth {
struct Panel;
inline std::shared_ptr<Panel> panel;

struct Panel : std::enable_shared_from_this<Panel> {
    GtkWidget *window, *chooser, *power, *scan, *search, *list, *empty, *status;
    GtkWidget *primary, *trust, *forget;
    GDBusObjectManager* manager = nullptr;
    std::vector<Adapter> adapters;
    std::vector<Device> devices;
    std::string adapter, scanning, pairing, message, confirm;
    bool powered = false, busy = false, updating = false;
    guint refresh_source = 0, scan_timeout = 0;

    static GtkWidget* label(GtkWidget* box, const std::string& text, const char* style, bool expand=false) {
        auto* widget = gtk_label_new(text.c_str());
        gtk_label_set_xalign(GTK_LABEL(widget),0);
        gtk_label_set_ellipsize(GTK_LABEL(widget),PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(widget),style);
        gtk_box_pack_start(GTK_BOX(box),widget,expand,expand,0);
        return widget;
    }

    GtkWidget* button(GtkWidget* box, const char* title, void (*action)(Panel*)) {
        auto* widget = gtk_button_new_with_label(title);
        gtk_box_pack_start(GTK_BOX(box),widget,FALSE,FALSE,0);
        g_signal_connect_swapped(widget,"clicked",G_CALLBACK(action),this);
        return widget;
    }

    void build(GtkApplication* app) {
        window = gtk_application_window_new(app);
        gtk_widget_set_name(window,"kalwer-bt");
        gtk_window_set_title(GTK_WINDOW(window),"Kalwer Bluetooth");
        gtk_window_set_default_size(GTK_WINDOW(window),620,530);
        gtk_window_set_position(GTK_WINDOW(window),GTK_WIN_POS_CENTER);
        gtk_window_set_decorated(GTK_WINDOW(window),FALSE);
        g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
        gtk_css_provider_load_from_data(css,theme_css(R"CSS(
            #kalwer-bt { background: #00130b; border: 2px solid #4fd079; }
            #kalwer-bt * { font-family: 'JetBrainsMono Nerd Font', monospace; font-size: 13px;
                           color: #cfe3d2; text-shadow: none; }
            #kalwer-bt .title { font-size: 23px; font-weight: bold; }
            #kalwer-bt .device { font-weight: bold; }
            #kalwer-bt .detail { font-size: 11px; opacity: 0.8; }
            #kalwer-bt .accent { color: #86ee76; font-weight: bold; }
            #kalwer-bt list { background: #001a0e; }
            #kalwer-bt row { padding: 11px; border-left: 3px solid transparent; }
            #kalwer-bt row:hover { background: #002414; }
            #kalwer-bt row:selected { background: #004221; border-color: #86ee76; }
            #kalwer-bt entry, #kalwer-bt button { background: #002414; border: 1px solid #216c41;
                border-radius: 0; box-shadow: none; padding: 5px 12px; }
            #kalwer-bt button:hover, #kalwer-bt button:focus, #kalwer-bt entry:focus { border-color: #86ee76; }
            #kalwer-bt button:disabled { opacity: 0.45; }
            #kalwer-bt button.primary { background: #86ee76; }
            #kalwer-bt button.primary label { color: #00130b; font-weight: bold; }
            #kalwer-bt button.primary:focus, #kalwer-bt button.primary:hover { border-color: #cfe3d2; }
        )CSS").c_str(),-1,nullptr);
        gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(window),GTK_STYLE_PROVIDER(css),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_signal_connect(window,"destroy",G_CALLBACK(+[](GtkWidget* w,gpointer provider){
            gtk_style_context_remove_provider_for_screen(gtk_widget_get_screen(w),GTK_STYLE_PROVIDER(provider));
            panel->close();
            panel.reset();
        }),css);
        auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL,12);
        gtk_container_set_border_width(GTK_CONTAINER(box),20);
        gtk_container_add(GTK_CONTAINER(window),box);
        auto row = [&]{
            auto* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
            gtk_box_pack_start(GTK_BOX(box),bar,FALSE,FALSE,0);
            return bar;
        };
        auto* top = row();
        label(top,"Bluetooth","title",true);
        power = button(top,"Turn on",[](Panel* p){ p->set(p->adapter,adapter_iface,"Powered",!p->powered); });
        scan = button(top,"Scan",[](Panel* p){ p->toggle_scan(); });
        button(top,"Close",[](Panel* p){ gtk_widget_destroy(p->window); });
        chooser = gtk_combo_box_text_new();
        gtk_box_pack_start(GTK_BOX(box),chooser,FALSE,FALSE,0);
        g_signal_connect(chooser,"changed",G_CALLBACK(+[](GtkComboBox* combo,gpointer data){
            auto& p = *static_cast<Panel*>(data);
            const char* path = gtk_combo_box_get_active_id(combo);
            if (p.updating || !path || p.adapter == path) return;
            p.adapter = path;
            p.message.clear();
            p.refresh();
        }),this);
        search = gtk_search_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(search),"Filter by device name or address");
        gtk_box_pack_start(GTK_BOX(box),search,FALSE,FALSE,0);
        g_signal_connect_swapped(search,"changed",G_CALLBACK(+[](Panel* p){ p->refresh(); }),this);
        auto* scroll = gtk_scrolled_window_new(nullptr,nullptr);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        gtk_box_pack_start(GTK_BOX(box),scroll,TRUE,TRUE,0);
        list = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(list),GTK_SELECTION_BROWSE);
        gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list),FALSE);
        gtk_container_add(GTK_CONTAINER(scroll),list);
        empty = gtk_label_new("Loading Bluetooth devices…");
        gtk_list_box_set_placeholder(GTK_LIST_BOX(list),empty);
        gtk_widget_show(empty);
        g_signal_connect_swapped(list,"row-selected",G_CALLBACK(+[](Panel* p){
            if (!p->updating) { p->confirm.clear(); if (!p->busy) p->message.clear(); p->controls(); }
        }),this);
        g_signal_connect_swapped(list,"row-activated",G_CALLBACK(+[](Panel* p){ p->activate(); }),this);
        g_signal_connect_swapped(search,"activate",G_CALLBACK(+[](Panel* p){ p->activate(); }),this);
        status = label(box,"","detail");
        auto* actions = row();
        primary = button(actions,"Connect",[](Panel* p){ p->activate(); });
        gtk_style_context_add_class(gtk_widget_get_style_context(primary),"primary");
        trust = button(actions,"Trust",[](Panel* p){
            if (auto* d = p->selected()) p->set(d->path,device_iface,"Trusted",!d->trusted);
        });
        forget = button(actions,"Forget…",[](Panel* p){ p->remove(); });
        g_signal_connect(window,"key-press-event",G_CALLBACK(+[](GtkWidget* w,GdkEventKey* e,gpointer data)->gboolean {
            auto& p = *static_cast<Panel*>(data);
            if (e->keyval == GDK_KEY_Escape) {
                if (!p.confirm.empty()) { p.confirm.clear(); p.controls(); }
                else gtk_widget_destroy(w);
                return TRUE;
            }
            if (e->keyval == GDK_KEY_Down && gtk_widget_has_focus(p.search)) {
                if (auto* r = gtk_list_box_get_selected_row(GTK_LIST_BOX(p.list))) gtk_widget_grab_focus(GTK_WIDGET(r));
                return TRUE;
            }
            return FALSE;
        }),this);
        gtk_widget_show_all(window);
        gtk_widget_hide(chooser);
        controls();
        gtk_widget_grab_focus(search);
    }

    const Device* selected() const {
        auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(list));
        if (!row) return nullptr;
        auto i = static_cast<size_t>(gtk_list_box_row_get_index(row));
        return i < devices.size() ? &devices[i] : nullptr;
    }

    void controls() {
        auto* d = selected();
        bool ready = !busy && !adapter.empty();
        gtk_widget_set_sensitive(chooser,ready && scanning.empty());
        gtk_widget_set_sensitive(power,ready && scanning.empty());
        gtk_button_set_label(GTK_BUTTON(power),powered ? "Turn off" : "Turn on");
        gtk_widget_set_sensitive(scan,ready && powered);
        gtk_button_set_label(GTK_BUTTON(scan),scanning.empty() ? "Scan" : "Stop scan");
        gtk_widget_set_sensitive(primary,ready && powered && d && !d->blocked);
        gtk_button_set_label(GTK_BUTTON(primary),d && d->connected ? "Disconnect" : d && !d->paired ? "Pair" : "Connect");
        gtk_widget_set_sensitive(trust,ready && d && (d->paired || d->trusted));
        gtk_button_set_label(GTK_BUTTON(trust),d && d->trusted ? "Untrust" : "Trust");
        gtk_widget_set_sensitive(forget,ready && d && (d->paired || d->trusted));
        gtk_button_set_label(GTK_BUTTON(forget),confirm.empty() ? "Forget…" : "Confirm forget");
        std::string info = message;
        if (info.empty() && !adapter.empty()) {
            if (!powered) info = "Bluetooth is off. Turn it on to connect or scan.";
            else if (!scanning.empty()) info = "Scanning for nearby devices…";
            else info = "Filter by name or address. Select a device and press Enter.";
        }
        if (!confirm.empty() && d) info = "Remove pairing for " + d->address + "?  Esc to cancel.";
        gtk_label_set_text(GTK_LABEL(status),info.c_str());
        gtk_widget_set_tooltip_text(status,info.c_str());
    }

    void render(std::vector<Device> next) {
        if (next == devices) return;
        auto* current = selected();
        std::string id = current ? current->path : "";
        auto* focus = gtk_window_get_focus(GTK_WINDOW(window));
        bool refocus = focus && gtk_widget_is_ancestor(focus,list);
        gtk_container_foreach(GTK_CONTAINER(list),+[](GtkWidget* w,gpointer){ gtk_widget_destroy(w); },nullptr);
        devices = std::move(next);
        int index = 0;
        for (size_t i = 0; i < devices.size(); ++i) {
            const auto& d = devices[i];
            if (d.path == id) index = static_cast<int>(i);
            auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
            auto* image = gtk_image_new_from_icon_name(d.icon.empty() ? "bluetooth-symbolic" : (d.icon+"-symbolic").c_str(),GTK_ICON_SIZE_LARGE_TOOLBAR);
            g_object_set(image,"use-fallback",TRUE,nullptr);
            gtk_box_pack_start(GTK_BOX(line),image,FALSE,FALSE,0);
            auto* names = gtk_box_new(GTK_ORIENTATION_VERTICAL,3);
            gtk_box_pack_start(GTK_BOX(line),names,TRUE,TRUE,0);
            label(names,d.name,"device");
            label(names,d.address,"detail");
            label(line,d.status(),d.connected ? "accent" : "detail");
            gtk_list_box_insert(GTK_LIST_BOX(list),line,-1);
        }
        gtk_widget_show_all(list);
        auto* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list),index);
        gtk_list_box_select_row(GTK_LIST_BOX(list),row);
        if (!row || devices[index].path != confirm) confirm.clear();
        if (row && refocus) gtk_widget_grab_focus(GTK_WIDGET(row));
    }

    void refresh() {
        if (!manager) return;
        updating = true;
        Snapshot data(manager);
        auto active = std::find_if(data.adapters.begin(),data.adapters.end(),[&](auto& a){ return a.path == adapter; });
        if (active == data.adapters.end()) active = data.adapters.begin();
        adapter = data.adapters.empty() ? "" : active->path;
        powered = !adapter.empty() && active->powered;
        // Discovering is shared by all clients and may change after the method reply.
        // Track our own session until we release it or the adapter goes away.
        if (!scanning.empty() && (scanning != adapter || !powered)) clear_scan();
        if (adapters != data.adapters) {
            adapters = data.adapters;
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(chooser));
            for (const auto& a : adapters) {
                auto title = a.name + "  ·  " + a.path.substr(a.path.rfind('/')+1);
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(chooser),a.path.c_str(),title.c_str());
            }
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(chooser),adapter.c_str());
            gtk_widget_set_visible(chooser,adapters.size()>1);
        }
        g_autofree char* query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(search)),-1);
        std::erase_if(data.devices,[&](const Device& d){
            if (d.adapter != adapter) return true;
            if (!*query) return false;
            g_autofree char* text = g_utf8_casefold((d.name+" "+d.address).c_str(),-1);
            return !g_strstr_len(text,-1,query);
        });
        g_autofree char* owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
        const char* hint = !owner ? "Bluetooth service unavailable. Start bluetooth.service." :
            adapter.empty() ? "No Bluetooth adapter found." : !powered ? "Bluetooth is off." :
            *query ? "No matching devices." : !scanning.empty() ? "Looking for devices…" : "No devices yet. Select Scan to find one.";
        gtk_label_set_text(GTK_LABEL(empty),hint);
        render(std::move(data.devices));
        updating = false;
        controls();
    }

    void watch() {
        g_dbus_object_manager_client_new_for_bus(G_BUS_TYPE_SYSTEM,G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,
            "org.bluez","/",nullptr,nullptr,nullptr,nullptr,+[](GObject*,GAsyncResult* result,gpointer context){
                std::unique_ptr<std::weak_ptr<Panel>> weak(static_cast<std::weak_ptr<Panel>*>(context));
                auto p = weak->lock();
                g_autoptr(GError) error = nullptr;
                g_autoptr(GDBusObjectManager) objects = g_dbus_object_manager_client_new_for_bus_finish(result,&error);
                if (!p) return;
                if (!objects) {
                    gtk_label_set_text(GTK_LABEL(p->empty),"Could not load Bluetooth devices.");
                    p->message = error->message;
                    p->controls();
                    return;
                }
                p->manager = g_steal_pointer(&objects);
                for (auto signal : {"object-added","object-removed","interface-added","interface-removed",
                                    "interface-proxy-properties-changed","notify::name-owner"}) {
                    g_signal_connect_swapped(p->manager,signal,G_CALLBACK(+[](Panel* self){
                        if (self->refresh_source) return;
                        self->refresh_source = g_timeout_add(75,+[](gpointer data)->gboolean {
                            auto& panel = *static_cast<Panel*>(data);
                            panel.refresh_source = 0;
                            panel.refresh();
                            return G_SOURCE_REMOVE;
                        },self);
                    }),p.get());
                }
                p->refresh();
            },new std::weak_ptr<Panel>(weak_from_this()));
    }

    void send(const std::string& path, const char* iface, const char* method, GVariant* args,
              GAsyncReadyCallback callback=nullptr, gpointer context=nullptr) {
        auto* bus = g_dbus_object_manager_client_get_connection(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
        g_dbus_connection_call(bus,"org.bluez",path.c_str(),iface,method,args,G_VARIANT_TYPE_UNIT,
                               G_DBUS_CALL_FLAGS_NO_AUTO_START,120000,nullptr,callback,context);
    }

    void call(const std::string& path, const char* iface, const char* method, GVariant* args=nullptr) {
        struct Request { std::weak_ptr<Panel> owner; std::string method, path; };
        busy = true;
        confirm.clear();
        message = pairing.empty() ? "Working…" : "Pairing… Check your desktop for a confirmation prompt.";
        controls();
        send(path,iface,method,args,+[](GObject* bus,GAsyncResult* result,gpointer context){
            std::unique_ptr<Request> request(static_cast<Request*>(context));
            g_autoptr(GError) error = nullptr;
            g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus),result,&error);
            auto p = request->owner.lock();
            if (!p) return;
            p->busy = false;
            p->pairing.clear();
            p->message.clear();
            if (error) {
                g_dbus_error_strip_remote_error(error);
                p->message = error->message;
                if (request->method == "Pair") p->message += " · Check pairing mode and your Bluetooth agent.";
            }
            if (request->method == "StartDiscovery" && error) p->clear_scan();
            if (request->method == "StartDiscovery" && !error) {
                p->scanning = request->path;
                p->scan_timeout = g_timeout_add_seconds(30,+[](gpointer data)->gboolean {
                    auto& self = *static_cast<Panel*>(data);
                    self.scan_timeout = 0;
                    self.stop_scan();
                    self.refresh();
                    return G_SOURCE_REMOVE;
                },p.get());
            }
            if (request->method == "StopDiscovery" && !error) p->clear_scan();
            p->refresh();
        },new Request{weak_from_this(),method,path});
    }

    void set(const std::string& path, const char* iface, const char* key, bool value) {
        call(path,"org.freedesktop.DBus.Properties","Set",g_variant_new("(ssv)",iface,key,g_variant_new_boolean(value)));
    }

    void activate() {
        auto* d = selected();
        if (!d || !gtk_widget_get_sensitive(primary)) return;
        if (!d->connected && !d->paired) pairing = d->path;
        call(d->path,device_iface,d->connected ? "Disconnect" : d->paired ? "Connect" : "Pair");
    }

    void remove() {
        auto* d = selected();
        if (!d || !gtk_widget_get_sensitive(forget)) return;
        if (confirm == d->path) call(adapter,adapter_iface,"RemoveDevice",g_variant_new("(o)",d->path.c_str()));
        else { confirm = d->path; controls(); }
    }

    void clear_scan() {
        if (scan_timeout) g_source_remove(scan_timeout);
        scan_timeout = 0;
        scanning.clear();
    }

    void stop_scan() {
        if (!scanning.empty()) send(scanning,adapter_iface,"StopDiscovery",nullptr);
        clear_scan();
    }

    void toggle_scan() {
        if (!scanning.empty()) {
            call(scanning,adapter_iface,"StopDiscovery");
        } else {
            // Remember ownership even if the window closes before BlueZ replies.
            scanning = adapter;
            call(adapter,adapter_iface,"StartDiscovery");
        }
    }

    void close() {
        g_signal_handlers_disconnect_by_data(list,this);
        g_signal_handlers_disconnect_by_data(search,this);
        g_signal_handlers_disconnect_by_data(chooser,this);
        if (refresh_source) g_source_remove(refresh_source);
        if (!manager) return;
        stop_scan();
        if (!pairing.empty()) send(pairing,device_iface,"CancelPairing",nullptr);
        g_signal_handlers_disconnect_by_data(manager,this);
        g_clear_object(&manager);
    }
};

inline void show(GtkApplication* app) {
    if (!panel) {
        panel = std::make_shared<Panel>();
        panel->build(app);
        panel->watch();
    }
    gtk_window_present(GTK_WINDOW(panel->window));
}
}
