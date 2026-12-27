#include "../bluetooth_gtk.hpp"
#include <cassert>
#include <iostream>

using namespace kalwer::bluetooth;
namespace {
constexpr char adapter[] = "/org/bluez/hci0";
constexpr char headphones[] = "/org/bluez/hci0/dev_01";
constexpr char keyboard[] = "/org/bluez/hci0/dev_02";
int starts = 0, stops = 0, removals = 0;
bool deny = false;
GDBusConnection* service;

void changed(const char* path,const char* iface,const char* name,bool value) {
    GVariantBuilder props;
    g_variant_builder_init(&props,G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&props,"{sv}",name,g_variant_new_boolean(value));
    g_dbus_connection_emit_signal(service,nullptr,path,"org.freedesktop.DBus.Properties","PropertiesChanged",
        g_variant_new("(sa{sv}as)",iface,&props,nullptr),nullptr);
}

void handle(GDBusConnection*,const char*,const char* path,const char*,const char* method,
            GVariant* args,GDBusMethodInvocation* invocation,gpointer) {
    std::string action = method;
    if (action == "GetManagedObjects") {
        GVariant* objects = g_variant_parse(G_VARIANT_TYPE("(a{oa{sa{sv}}})"),R"DBUS(({
          '/org/bluez/hci0': {'org.bluez.Adapter1': {'Alias': <'Laptop'>, 'Powered': <true>, 'Discovering': <false>}},
          '/org/bluez/hci1': {'org.bluez.Adapter1': {'Alias': <'USB'>, 'Powered': <false>}},
          '/org/bluez/hci0/dev_01': {
             'org.bluez.Device1': {'Adapter': <objectpath '/org/bluez/hci0'>, 'Alias': <'Studio headphones'>,
                  'Address': <'00:00:00:00:00:01'>, 'Icon': <'audio-headphones'>,
                  'Paired': <true>, 'Connected': <true>, 'Trusted': <true>},
             'org.bluez.Battery1': {'Percentage': <byte 72>}},
          '/org/bluez/hci0/dev_02': {'org.bluez.Device1': {'Adapter': <objectpath '/org/bluez/hci0'>,
                  'Alias': <'Compact keyboard'>, 'Address': <'00:00:00:00:00:02'>, 'Icon': <'input-keyboard'>}},
          '/org/bluez/hci1/dev_03': {'org.bluez.Device1': {'Adapter': <objectpath '/org/bluez/hci1'>,
                  'Alias': <'Mouse'>, 'Address': <'00:00:00:00:00:03'>}}
        },))DBUS",nullptr,nullptr,nullptr);
        assert(objects);
        g_dbus_method_invocation_return_value(invocation,objects);
        return;
    }
    if (deny) {
        g_dbus_method_invocation_return_dbus_error(invocation,"org.bluez.Error.Failed","Unavailable");
        return;
    }
    if (action == "StartDiscovery" || action == "StopDiscovery") {
        (action == "StartDiscovery" ? starts : stops)++;
        // The adapter's shared Discovering flag need not change with our session.
        if (action == "StopDiscovery") changed(path,adapter_iface,"Discovering",false);
    } else if (action == "Set") {
        const char *iface, *key;
        g_autoptr(GVariant) value = nullptr;
        g_variant_get(args,"(&s&sv)",&iface,&key,&value);
        changed(path,iface,key,g_variant_get_boolean(value));
    } else if (action == "RemoveDevice") {
        const char* target;
        g_variant_get(args,"(&o)",&target);
        assert(std::string(target) == keyboard);
        ++removals;
        const char* names[] = {device_iface,nullptr};
        g_dbus_connection_emit_signal(service,nullptr,"/","org.freedesktop.DBus.ObjectManager","InterfacesRemoved",
                                     g_variant_new("(o^as)",target,names),nullptr);
    } else if (action == "Pair") changed(path,device_iface,"Paired",true);
    else if (action == "Connect" || action == "Disconnect") changed(path,device_iface,"Connected",action=="Connect");
    else assert(false);
    g_dbus_method_invocation_return_value(invocation,nullptr);
}

void mock_bluez() {
    service = g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr);
    assert(service);
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(R"XML(<node>
      <interface name="org.freedesktop.DBus.ObjectManager"><method name="GetManagedObjects">
        <arg direction="out" type="a{oa{sa{sv}}}"/></method></interface>
      <interface name="org.bluez.Adapter1"><method name="StartDiscovery"/><method name="StopDiscovery"/>
        <method name="RemoveDevice"><arg type="o" direction="in"/></method></interface>
      <interface name="org.bluez.Device1"><method name="Pair"/><method name="Connect"/><method name="Disconnect"/></interface>
      <interface name="org.freedesktop.DBus.Properties"><method name="Set">
        <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/></method></interface>
    </node>)XML",nullptr);
    static const GDBusInterfaceVTable vtable{handle,nullptr,nullptr,{}};
    auto publish = [&](const char* path,int i){
        assert(g_dbus_connection_register_object(service,path,node->interfaces[i],&vtable,nullptr,nullptr,nullptr));
    };
    publish("/",0);
    publish(adapter,1);
    publish(adapter,3);
    for (auto path : {headphones,keyboard}) { publish(path,2); publish(path,3); }
    g_bus_own_name_on_connection(service,"org.bluez",G_BUS_NAME_OWNER_FLAGS_NONE,nullptr,nullptr,nullptr,nullptr);
}

void wait_for(auto condition) {
    auto deadline = g_get_monotonic_time()+4000000;
    while (!condition()) {
        assert(g_get_monotonic_time() < deadline);
        g_main_context_iteration(nullptr,FALSE);
        g_usleep(1000);
    }
}
void click(GtkWidget* button) {
    assert(gtk_widget_is_sensitive(button));
    gtk_button_clicked(GTK_BUTTON(button));
    wait_for([]{ return !panel->busy; });
}
}

int main(int argc,char** argv) {
    // All operations must go to a private, disposable session bus.
    assert(g_getenv("DBUS_SESSION_BUS_ADDRESS"));
    g_setenv("DBUS_SYSTEM_BUS_ADDRESS",g_getenv("DBUS_SESSION_BUS_ADDRESS"),TRUE);
    gtk_init(&argc,&argv);
    g_autoptr(GtkApplication) app = gtk_application_new(nullptr,G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app),nullptr,nullptr));
    show(app);
    wait_for([]{ return panel->manager != nullptr; });
    assert(!gtk_widget_get_sensitive(panel->power) && gtk_widget_get_visible(panel->empty));
    mock_bluez();
    wait_for([]{ return panel->devices.size()==2; });
    auto& p = *panel;
    assert(p.selected()->path==headphones && p.selected()->battery==72);
    assert(p.powered && !p.busy && p.scanning.empty() && starts==0);
    click(p.primary);
    assert(!p.selected()->connected);
    deny = true;
    click(p.primary);
    assert(!p.selected()->connected && p.message=="Unavailable");
    deny = false;
    click(p.primary);
    assert(p.selected()->connected);
    click(p.trust);
    assert(!p.selected()->trusted);
    gtk_entry_set_text(GTK_ENTRY(p.search),"PHONES");
    assert(p.devices.size()==1 && p.selected()->path==headphones);
    gtk_entry_set_text(GTK_ENTRY(p.search),":00:02");
    assert(p.devices.size()==1 && p.selected()->path==keyboard);
    gtk_entry_set_text(GTK_ENTRY(p.search),"keyboard");
    assert(p.devices.size()==1 && !p.selected()->paired && !gtk_widget_get_sensitive(p.forget));
    click(p.primary);
    assert(p.selected()->paired);
    click(p.forget);
    assert(removals==0 && p.confirm==keyboard);
    click(p.forget);
    wait_for([]{ return panel->devices.empty(); });
    assert(removals==1 && !gtk_widget_get_sensitive(p.primary));
    gtk_entry_set_text(GTK_ENTRY(p.search),"");
    gtk_combo_box_set_active(GTK_COMBO_BOX(p.chooser),1);
    assert(!p.powered && !gtk_widget_get_sensitive(p.scan) && p.devices.size()==1 && p.selected()->name=="Mouse");
    gtk_combo_box_set_active(GTK_COMBO_BOX(p.chooser),0);
    click(p.power);
    assert(!p.powered);
    click(p.power);
    assert(p.powered);
    deny = true;
    click(p.scan);
    assert(p.scanning.empty() && !p.scan_timeout && gtk_widget_is_sensitive(p.power));
    deny = false;
    click(p.scan);
    assert(starts==1 && p.scanning==adapter);
    click(p.scan);
    assert(stops==1 && p.scanning.empty());
    click(p.scan);
    g_source_set_ready_time(g_main_context_find_source_by_id(nullptr,p.scan_timeout),0);
    wait_for([]{ return stops==2; });
    assert(p.scanning.empty());
    gtk_button_clicked(GTK_BUTTON(p.scan));
    gtk_widget_destroy(p.window);
    wait_for([]{ return stops==3; });
    assert(!panel && starts==3);
    show(app);
    gtk_widget_destroy(panel->window);
    std::cout << "Bluetooth GTK and private BlueZ service checks passed.\n";
}
