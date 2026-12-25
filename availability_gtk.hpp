namespace availability {

struct Mode {
    std::string_view id, label;
    unsigned color, glyph;
};
constexpr Mode modes[] = {
    {"auto", "Automatic", 0x81e6d9, 0},
    {"available", "Available", 0x7ce0a6, 1},
    {"dnd", "Do not disturb", 0xff9a94, 2},
    {"brb", "BRB", 0xf5ca7a, 3},
    {"gaming", "Gayming", 0xcbb1ff, 4},
};
constexpr Mode unknown{"unknown", "Status unavailable", 0xa2ada7, 5};
const Mode& lookup(std::string_view id) {
    for (const auto& mode : modes) if (mode.id == id) return mode;
    return unknown;
}

std::string status, selected, focused;
notice::Card picker, suggestion;
GtkWidget* choices = nullptr;
std::string proposal, proposed_from, queued_mode;
guint expiration = 0, poll_source = 0;
bool busy = false, resumed = false, was_locked = false;
std::string error;

void glyph(const Mode& mode, cairo_t* cr, double x, double y, double size) {
    cairo_save(cr);
    cairo_translate(cr,x,y);
    cairo_scale(cr,size/24,size/24);
    cairo_set_source_rgb(cr, ((mode.color>>16)&255)/255., ((mode.color>>8)&255)/255., (mode.color&255)/255.);
    cairo_set_line_width(cr,1.7);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    auto line = [cr](double x1,double y1,double x2,double y2) {
        cairo_move_to(cr,x1,y1); cairo_line_to(cr,x2,y2);
    };
    if (mode.glyph == 0) {
        cairo_arc(cr,12,12,8,-2.7,.45);
        cairo_new_sub_path(cr); cairo_arc(cr,12,12,8,.45+G_PI,2.7+G_PI);
        line(20,8,19.2,15); line(19.2,15,14,12);
        line(4,16,4.8,9); line(4.8,9,10,12);
    } else if (mode.glyph == 4) {
        rounded_rectangle(cr,3,7,18,11,4);
        line(6,12,12,12); line(9,9,9,15);
        line(16,11,16.3,11); line(18,14,18.3,14);
    } else {
        cairo_arc(cr,12,12,9,0,2*G_PI);
        if (mode.glyph == 1) {
            line(8,12,11,15); cairo_line_to(cr,16,9);
        } else if (mode.glyph == 2) line(8,12,16,12);
        else if (mode.glyph == 3) {
            line(12,7,12,12); cairo_line_to(cr,15,14);
        } else line(11.9,12,12.1,12);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

void draw_current(cairo_t* cr,double x,double y,double size) {
    glyph(lookup(status),cr,x,y,size);
}

bool enabled() { return !selected.empty(); }

std::string profile_file() {
    return std::string(g_get_user_config_dir()) + "/kalwer/availability.conf";
}

struct Profile {
    std::string endpoint, origin, credential_file, username, focus_service;
};

Profile load_profile() {
    auto* config = g_key_file_new();
    g_key_file_load_from_file(config,profile_file().c_str(),G_KEY_FILE_NONE,nullptr);
    auto get = [config](const char* name) {
        gchar* value = g_key_file_get_string(config,"availability",name,nullptr);
        std::string result = value?g_strstrip(value):"";
        g_free(value);
        return result;
    };
    Profile profile{get("endpoint"),{},get("credential_file"),get("username"),get("focus_service")};
    g_key_file_unref(config);
    auto* endpoint=g_uri_parse(profile.endpoint.c_str(),G_URI_FLAGS_NONE,nullptr);
    if (!endpoint || g_strcmp0(g_uri_get_scheme(endpoint),"https") ||
        !g_uri_get_host(endpoint) || g_uri_get_userinfo(endpoint) || g_uri_get_fragment(endpoint) ||
        !g_path_is_absolute(profile.credential_file.c_str())) {
        if (endpoint) g_uri_unref(endpoint);
        throw std::runtime_error("Invalid availability profile");
    }
    gchar* origin=g_uri_join(G_URI_FLAGS_NONE,"https",nullptr,g_uri_get_host(endpoint),
                             g_uri_get_port(endpoint),"",nullptr,nullptr);
    profile.origin=origin;
    g_free(origin);
    g_uri_unref(endpoint);
    return profile;
}

void close_picker(bool restore_focus = true) {
    if (!choices) return;
    gtk_widget_set_sensitive(choices,FALSE);
    choices = nullptr;
    picker.slide(false);
    if (state.window && restore_focus) {
        gtk_window_set_accept_focus(GTK_WINDOW(state.window),TRUE);
        gtk_window_present(GTK_WINDOW(state.window));
        if (state.entry) gtk_widget_grab_focus(state.entry);
    }
}

void close_suggestion() {
    if (expiration) g_source_remove(expiration);
    expiration = 0;
    proposal.clear();
    if (suggestion.window) {
        gtk_widget_set_sensitive(suggestion.input_overlay,FALSE);
        suggestion.slide(false);
    }
}

void refresh_view() {
    if (state.canvas && gtk_widget_get_visible(state.window)) {
        invalidate_finished();
        gtk_gl_area_queue_render(GTK_GL_AREA(state.canvas));
    }
    if (!choices || !picker.window) return;
    picker.title = error.empty() ? "Availability  ·  " + std::string(lookup(status).label) : error;
    GList* children = gtk_container_get_children(GTK_CONTAINER(choices));
    GtkWidget* active_button = nullptr;
    for (GList* row=children; row; row=row->next) {
        auto* button = GTK_WIDGET(row->data);
        auto* id = static_cast<const char*>(g_object_get_data(G_OBJECT(button),"presence-mode"));
        GtkStyleContext* style = gtk_widget_get_style_context(button);
        if (id && selected == id) {
            gtk_style_context_add_class(style,"current");
            active_button=button;
        } else gtk_style_context_remove_class(style,"current");
        gtk_widget_set_sensitive(button,!busy && !selected.empty());
    }
    auto* focus=gtk_window_get_focus(GTK_WINDOW(picker.window));
    if (active_button && !busy && (focus==choices || !focus))
        gtk_widget_grab_focus(active_button);
    g_list_free(children);
    gtk_widget_queue_draw(picker.window);
}

GtkWidget* make_button(const char* label, const Mode* mode = nullptr) {
    auto* button = gtk_button_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(button),"availability-choice");
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    if (mode) {
        auto* icon = gtk_drawing_area_new();
        gtk_widget_set_size_request(icon,16,16);
        g_signal_connect(icon,"draw",G_CALLBACK(+[](GtkWidget*,cairo_t* cr,gpointer data)->gboolean {
            glyph(*static_cast<const Mode*>(data),cr,0,0,16);
            return TRUE;
        }),const_cast<Mode*>(mode));
        gtk_box_pack_start(GTK_BOX(box),icon,FALSE,FALSE,0);
        g_object_set_data(G_OBJECT(button),"presence-mode",const_cast<char*>(mode->id.data()));
    }
    gtk_box_pack_start(GTK_BOX(box),gtk_label_new(label),FALSE,FALSE,0);
    gtk_widget_set_halign(box,GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(button),box);
    atk_object_set_name(gtk_widget_get_accessible(button),label);
    auto* style = [] {
        auto* css=gtk_css_provider_new();
        gtk_css_provider_load_from_data(css,
            kalwer::appearance.press() ?
            ".availability-choice {background:#092c1a;color:#f4f1d9;border:1px solid #216c41;"
            "border-radius:0;box-shadow:none;padding:5px 8px;font:bold 11px 'IBM Plex Mono';min-height:22px;}"
            ".availability-choice:focus {border-color:#86ee76;}"
            ".availability-choice.current {background:#86ee76;color:#031c10;}"
            ".availability-choice:hover {background:#f4f1d9;color:#031c10;}"
            ".availability-choice:disabled {color:#abcbab;}" :
            ".availability-choice { background: #122a20; background-image: none; color: #e2f6e8;"
            "border: 1px solid #365a49; border-radius: 5px; box-shadow: none; padding: 5px 8px;"
            "font: 11px 'JetBrains Mono'; min-height: 22px; }"
            ".availability-choice:hover { background: #204534; }"
            ".availability-choice:focus { border-color: #b7f4ce; }"
            ".availability-choice.current { background: #244b38; border-color: #80d5a5; }"
            ".availability-choice:disabled { color: #91a99a; }", -1,nullptr);
        return css;
    }();
    gtk_style_context_add_provider(gtk_widget_get_style_context(button),GTK_STYLE_PROVIDER(style),
                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(style);
    return button;
}

void request(std::string mode = {});

void offer(const std::string& mode) {
    if (!state.window || notice::timer.side.window || (picker.window && choices)) return;
    auto* monitor = kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!monitor) return;
    close_suggestion();
    proposal = mode;
    proposed_from = selected;
    suggestion.title = "Switch to " + std::string(lookup(mode).label) + "?";
    suggestion.side = true;
    suggestion.progress = 0;
    suggestion.draw_symbol = +[](cairo_t* cr,double x,double y,double size) {
        glyph(lookup(proposal),cr,x,y,size);
    };
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    auto* change = make_button("Switch ↵");
    auto* keep = make_button("Keep");
    gtk_box_pack_start(GTK_BOX(buttons),change,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(buttons),keep,FALSE,FALSE,0);
    g_signal_connect(change,"clicked",G_CALLBACK(+[](GtkButton*,gpointer) {
        const auto mode = proposal;
        const bool current = selected == proposed_from;
        close_suggestion();
        if (current && !mode.empty()) request(mode);
    }),nullptr);
    g_signal_connect(keep,"clicked",G_CALLBACK(+[](GtkButton*,gpointer) { close_suggestion(); }),nullptr);
    GdkRectangle area{};
    gdk_monitor_get_workarea(monitor,&area);
    constexpr int width=286, height=82;
    suggestion.open(monitor,area.x+area.width-width-12,area.y+(area.height-height)/2,width,height,
                    buttons,notice::Content::buttons);
    gtk_window_set_focus(GTK_WINDOW(suggestion.window),change);
    g_signal_connect(suggestion.window,"key-press-event",
        G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,gpointer data)->gboolean {
            if (event->keyval==GDK_KEY_Escape) { close_suggestion(); return TRUE; }
            if (event->keyval!=GDK_KEY_Return && event->keyval!=GDK_KEY_KP_Enter) return FALSE;
            gtk_button_clicked(GTK_BUTTON(data));
            return TRUE;
        }),change);
    suggestion.slide(true);
    expiration = g_timeout_add_seconds(12,+[](gpointer)->gboolean {
        expiration=0; close_suggestion(); return G_SOURCE_REMOVE;
    },nullptr);
}

struct Sample {
    std::string mode, status, focus, error;
    bool locked=false, write=false;
};

std::string field(JsonObject* object,const char* key) {
    auto* member=object?json_object_get_member(object,key):nullptr;
    return member && JSON_NODE_HOLDS_VALUE(member) && json_node_get_value_type(member)==G_TYPE_STRING
        ? json_node_get_string(member) : "";
}

void request(std::string mode) {
    if (busy) {
        if (!mode.empty()) queued_mode=std::move(mode);
        return;
    }
    busy=true;
    if (!mode.empty()) refresh_view();
    std::thread([mode=std::move(mode)] {
        auto* sample=new Sample;
        sample->write=!mode.empty();
        Profile profile;
        try {
            profile=load_profile();
            gchar* value=nullptr;
            if (!g_file_get_contents(profile.credential_file.c_str(),&value,nullptr,nullptr))
                throw std::runtime_error("Availability login unavailable");
            const std::string token=g_strstrip(value);
            g_free(value);
            if (token.empty() || token.find_first_of("\r\n")!=std::string::npos)
                throw std::runtime_error("Invalid availability credential");
            std::vector<std::string> headers{"X-Availability-Panel: 1"};
            if (profile.username.empty()) headers.push_back("Authorization: Bearer "+token);
            else {
                const std::string key=profile.username+":"+token;
                gchar* encoded=g_base64_encode(reinterpret_cast<const guchar*>(key.data()),key.size());
                headers.emplace_back(std::string("Authorization: Basic ")+encoded);
                g_free(encoded);
            }
            if (sample->write) {
                headers.push_back("Content-Type: application/json");
                headers.push_back("Origin: "+profile.origin);
            }
            kalwer::services::Http http;
            auto body=http.request(profile.endpoint,
                                   sample->write?"PUT":"GET",
                                   sample->write?"{\"mode\":\""+mode+"\"}":"",headers,nullptr,5);
            auto* parser=json_parser_new();
            if (json_parser_load_from_data(parser,body.data(),body.size(),nullptr)) {
                auto* root=json_parser_get_root(parser);
                if (root && JSON_NODE_HOLDS_OBJECT(root)) {
                    auto* data=json_node_get_object(root);
                    sample->mode=field(data,"mode");
                    sample->status=field(data,"status");
                }
            }
            g_object_unref(parser);
            if (lookup(sample->mode).id == "unknown") throw std::runtime_error("Invalid availability response");
        } catch (const std::exception&) {
            sample->error=sample->write?"Could not change availability":"Could not read availability";
        }
        if (auto* bus=g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr)) {
            auto* activity=g_dbus_is_name(profile.focus_service.c_str()) ?
                g_dbus_connection_call_sync(bus,profile.focus_service.c_str(),"/Focus",profile.focus_service.c_str(),
                "GetActivity",nullptr,G_VARIANT_TYPE("(s)"),G_DBUS_CALL_FLAGS_NO_AUTO_START,500,nullptr,nullptr) : nullptr;
            if (activity) {
                const gchar* current=nullptr;
                g_variant_get(activity,"(&s)",&current);
                sample->focus=current;
                g_variant_unref(activity);
            }
            auto* lock=g_dbus_connection_call_sync(bus,"org.freedesktop.ScreenSaver","/ScreenSaver",
                "org.freedesktop.ScreenSaver","GetActive",nullptr,G_VARIANT_TYPE("(b)"),
                G_DBUS_CALL_FLAGS_NO_AUTO_START,500,nullptr,nullptr);
            if (lock) {
                gboolean locked;
                g_variant_get(lock,"(b)",&locked);
                sample->locked=locked;
                g_variant_unref(lock);
            }
            g_object_unref(bus);
        }
        g_idle_add_full(G_PRIORITY_DEFAULT,+[](gpointer data)->gboolean {
            auto& sample=*static_cast<Sample*>(data);
            busy=false;
            const bool was_enabled=enabled();
            error=sample.error;
            if (error.empty()) {
                const bool changed=selected!=sample.mode;
                const bool entered_game=!focused.empty() && focused!="gaming" && sample.focus=="gaming";
                const bool came_back=resumed || (was_locked && !sample.locked);
                const auto before=selected;
                selected=sample.mode;
                status=sample.status;
                const bool using_prompt=suggestion.window && gtk_window_is_active(GTK_WINDOW(suggestion.window));
                if (!sample.locked) {
                    if (changed || (!using_prompt && proposal=="gaming" && sample.focus!="gaming"))
                        close_suggestion();
                    if (!sample.write && !changed && entered_game && selected!="auto" && selected!="gaming")
                        offer("gaming");
                    else if (!sample.write && before=="brb" && selected=="brb" && came_back)
                        offer(sample.focus=="gaming"?"gaming":"available");
                    resumed=false;
                } else close_suggestion();
                if (!using_prompt || sample.locked) focused=sample.locked?"brb":sample.focus;
                was_locked=sample.locked;
                if (sample.write) close_picker();
            } else if (!sample.write) {
                status.clear();
                selected.clear();
                close_suggestion();
            }
            if (was_enabled!=enabled() && state.entry && gtk_widget_get_visible(state.window) &&
                gtk_entry_get_text(GTK_ENTRY(state.entry))[0]=='/')
                g_signal_emit_by_name(state.entry,"changed");
            refresh_view();
            if (!queued_mode.empty()) request(std::exchange(queued_mode,{}));
            return G_SOURCE_REMOVE;
        },sample,+[](gpointer data){ delete static_cast<Sample*>(data); });
    }).detach();
}

void open_picker() {
    if (choices) return;
    close_suggestion();
    auto* monitor=kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!monitor) return;
    GdkRectangle area{};
    gdk_monitor_get_workarea(monitor,&area);
    choices=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,5);
    gtk_widget_set_can_focus(choices,TRUE);
    for (const auto& mode : modes) {
        auto* button=make_button(mode.label.data(),&mode);
        gtk_box_pack_start(GTK_BOX(choices),button,TRUE,TRUE,0);
        g_signal_connect(button,"clicked",G_CALLBACK(+[](GtkButton* clicked,gpointer) {
            request(static_cast<const char*>(g_object_get_data(G_OBJECT(clicked),"presence-mode")));
        }),nullptr);
    }
    picker.layout=notice::Layout::wide;
    picker.draw_symbol=draw_current;
    picker.progress=0;
    gtk_window_set_accept_focus(GTK_WINDOW(state.window),FALSE);
    notice::open_top_card(picker,monitor,area,choices,notice::Content::buttons);
    g_signal_connect(picker.window,"key-press-event",
        G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,gpointer)->gboolean {
            if (event->keyval==GDK_KEY_Escape) { close_picker(); return TRUE; }
            if (!choices) return FALSE;
            if (event->keyval!=GDK_KEY_Left && event->keyval!=GDK_KEY_Right) return FALSE;
            GList* buttons=gtk_container_get_children(GTK_CONTAINER(choices));
            auto* focus=gtk_window_get_focus(GTK_WINDOW(picker.window));
            GList* current=g_list_find(buttons,focus);
            GList* next=nullptr;
            if (event->keyval==GDK_KEY_Left)
                next=current && current->prev?current->prev:g_list_last(buttons);
            else next=current && current->next?current->next:buttons;
            if (next && gtk_widget_is_sensitive(GTK_WIDGET(next->data)))
                gtk_widget_grab_focus(GTK_WIDGET(next->data));
            g_list_free(buttons);
            return TRUE;
        }),nullptr);
    g_signal_connect(picker.window,"delete-event",G_CALLBACK(+[](GtkWidget*,GdkEvent*,gpointer)->gboolean {
        close_picker(); return TRUE;
    }),nullptr);
    picker.slide(true);
    refresh_view();
    if (!busy && selected.empty()) request();
}

#ifdef KALWER_HAVE_IDLE_NOTIFY
wl_display* idle_display=nullptr;
wl_seat* idle_seat=nullptr;
ext_idle_notifier_v1* idle_notifier=nullptr;
ext_idle_notification_v1* idle_notification=nullptr;
guint idle_source=0;
uint32_t notifier_version=0;

void stop_idle() {
    if (idle_source) g_source_remove(idle_source);
    idle_source=0;
    if (idle_notification) ext_idle_notification_v1_destroy(idle_notification);
    if (idle_notifier) ext_idle_notifier_v1_destroy(idle_notifier);
    if (idle_seat) wl_seat_destroy(idle_seat);
    if (idle_display) wl_display_disconnect(idle_display);
    idle_notification=nullptr; idle_notifier=nullptr; idle_seat=nullptr; idle_display=nullptr;
}

void watch_idle() {
    if (!GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())) return;
    idle_display=wl_display_connect(nullptr);
    if (!idle_display) return;
    auto* registry=wl_display_get_registry(idle_display);
    static const wl_registry_listener listener{
        +[](void*,wl_registry* reg,uint32_t name,const char* interface,uint32_t version) {
            if (!idle_seat && std::string_view(interface)=="wl_seat")
                idle_seat=static_cast<wl_seat*>(wl_registry_bind(reg,name,&wl_seat_interface,1));
            if (!idle_notifier && std::string_view(interface)=="ext_idle_notifier_v1") {
#ifdef EXT_IDLE_NOTIFIER_V1_GET_INPUT_IDLE_NOTIFICATION_SINCE_VERSION
                notifier_version=std::min(version,2u);
#else
                notifier_version=1;
                (void)version;
#endif
                idle_notifier=static_cast<ext_idle_notifier_v1*>(
                    wl_registry_bind(reg,name,&ext_idle_notifier_v1_interface,notifier_version));
            }
        },
        +[](void*,wl_registry*,uint32_t) {}
    };
    wl_registry_add_listener(registry,&listener,nullptr);
    const int ready=wl_display_roundtrip(idle_display);
    wl_registry_destroy(registry);
    if (ready<0 || !idle_seat || !idle_notifier) { stop_idle(); return; }
    constexpr uint32_t idle_ms=15000;
#ifdef EXT_IDLE_NOTIFIER_V1_GET_INPUT_IDLE_NOTIFICATION_SINCE_VERSION
    if (notifier_version>=2)
        idle_notification=ext_idle_notifier_v1_get_input_idle_notification(idle_notifier,idle_ms,idle_seat);
    else
#endif
        idle_notification=ext_idle_notifier_v1_get_idle_notification(idle_notifier,idle_ms,idle_seat);
    static const ext_idle_notification_v1_listener idle_listener{
        +[](void*,ext_idle_notification_v1*) {},
        +[](void*,ext_idle_notification_v1*) { if (selected=="brb") { resumed=true; request(); } },
    };
    ext_idle_notification_v1_add_listener(idle_notification,&idle_listener,nullptr);
    wl_display_flush(idle_display);
    idle_source=g_unix_fd_add(wl_display_get_fd(idle_display),GIOCondition(G_IO_IN|G_IO_ERR|G_IO_HUP),
        +[](gint,GIOCondition condition,gpointer)->gboolean {
            if (!(condition&(G_IO_ERR|G_IO_HUP)) && wl_display_dispatch(idle_display)>=0) return G_SOURCE_CONTINUE;
            idle_source=0; stop_idle(); return G_SOURCE_REMOVE;
        },nullptr);
}
#endif

void start() {
    if (!g_file_test(profile_file().c_str(),G_FILE_TEST_IS_REGULAR)) return;
#ifdef KALWER_HAVE_IDLE_NOTIFY
    watch_idle();
#endif
    request();
    poll_source=g_timeout_add_seconds(4,+[](gpointer)->gboolean { request(); return G_SOURCE_CONTINUE; },nullptr);
}

void stop() {
    if (poll_source) g_source_remove(poll_source);
    poll_source=0;
#ifdef KALWER_HAVE_IDLE_NOTIFY
    stop_idle();
#endif
    if (expiration) g_source_remove(expiration);
    expiration=0;
    choices=nullptr;
    queued_mode.clear();
    picker.close();
    suggestion.close();
}
}
