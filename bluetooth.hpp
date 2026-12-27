#pragma once
#include <gio/gio.h>
#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

namespace kalwer::bluetooth {
inline constexpr char adapter_iface[] = "org.bluez.Adapter1";
inline constexpr char device_iface[] = "org.bluez.Device1";

struct Adapter {
    std::string path, name;
    bool powered;
    bool operator==(const Adapter&) const = default;
};

struct Device {
    std::string path, adapter, name, address, icon;
    bool paired, connected, trusted, blocked;
    int battery = -1;
    bool operator==(const Device&) const = default;

    std::string status() const {
        std::string text = connected ? "Connected" : paired ? "Paired" : "Unpaired";
        if (blocked) text = "Blocked";
        if (trusted) text += "  ·  Trusted";
        if (battery >= 0) text += "  ·  " + std::to_string(battery) + "%";
        return text;
    }
};

inline std::string property(GDBusInterface* iface, const char* key) {
    g_autoptr(GVariant) value = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(iface), key);
    if (!value) return {};
    std::string text = g_variant_get_string(value, nullptr);
    std::replace_if(text.begin(), text.end(), [](unsigned char ch){ return ch < 32; }, ' ');
    return text;
}

inline bool flag(GDBusInterface* iface, const char* key) {
    g_autoptr(GVariant) value = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(iface), key);
    return value && g_variant_get_boolean(value);
}

// Read the object manager's local cache. No round trips while painting or filtering.
struct Snapshot {
    std::vector<Adapter> adapters;
    std::vector<Device> devices;

    explicit Snapshot(GDBusObjectManager* manager) {
        GList* objects = g_dbus_object_manager_get_objects(manager);
        for (auto* it = objects; it; it = it->next) {
            auto* object = G_DBUS_OBJECT(it->data);
            auto* path = g_dbus_object_get_object_path(object);
            g_autoptr(GDBusInterface) a = g_dbus_object_get_interface(object, adapter_iface);
            if (a) {
                auto name = property(a,"Alias");
                adapters.push_back({path, name.empty() ? property(a,"Address") : name,
                                    flag(a,"Powered")});
            }
            g_autoptr(GDBusInterface) d = g_dbus_object_get_interface(object, device_iface);
            if (!d) continue;
            Device device{path, property(d,"Adapter"), property(d,"Alias"), property(d,"Address"),
                          property(d,"Icon"), flag(d,"Paired"), flag(d,"Connected"),
                          flag(d,"Trusted"), flag(d,"Blocked")};
            if (device.name.empty()) device.name = device.address;
            g_autoptr(GDBusInterface) battery = g_dbus_object_get_interface(object,"org.bluez.Battery1");
            if (battery) {
                g_autoptr(GVariant) percent = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(battery),"Percentage");
                if (percent && g_variant_get_byte(percent) <= 100) device.battery = g_variant_get_byte(percent);
            }
            devices.push_back(std::move(device));
        }
        g_list_free_full(objects,g_object_unref);
        std::sort(adapters.begin(),adapters.end(),[](auto& a,auto& b){ return a.path < b.path; });
        auto rank = [](const Device& d){ return std::tie(d.connected,d.paired,d.trusted); };
        std::sort(devices.begin(),devices.end(),[&](auto& a,auto& b){
            if (rank(a) != rank(b)) return rank(a) > rank(b);
            return std::tie(a.name,a.path) < std::tie(b.name,b.path);
        });
    }
};
}
