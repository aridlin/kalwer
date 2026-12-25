// Included by the GTK host after its theme and launcher drawing helpers.
namespace notice {
enum class Layout { compact, wide };
// Button cards host a GTK action row and use on-demand focus at the screen edge.
enum class Content { passive, input, buttons };
inline double ease(double v) { return (1-std::cos(G_PI*std::clamp(v,0.,1.)))/2; }

struct Card {
    GtkWidget* window = nullptr;
    GtkWidget* input_overlay = nullptr;
    std::string title, detail, icon, upcoming_key;
    Content content = Content::passive;
    void (*draw_symbol)(cairo_t*, double, double, double) = nullptr;
    bool side=false, interactive=false;
    Layout layout=Layout::compact;
    double progress=0, ring=0;
    int number=0;
    guint slide_tick=0;
    gint64 slide_start=0;
    double slide_from=0,slide_to=0;
    void close() {
        if (slide_tick) gtk_widget_remove_tick_callback(window,slide_tick);
        slide_tick=0;
        if (window) gtk_widget_destroy(window);
        window=nullptr;
        input_overlay=nullptr;
    }
    int content_left() const { return layout==Layout::wide?42:46; }
    double offset(int height) const { return height*(1-progress); }
    void slide(bool reveal) {
        if (slide_tick) gtk_widget_remove_tick_callback(window,slide_tick);
        slide_from=progress;
        slide_to=reveal?1:0;
        slide_start=g_get_monotonic_time();
        slide_tick=gtk_widget_add_tick_callback(window,
            +[](GtkWidget*,GdkFrameClock* clock,gpointer data)->gboolean {
                auto* card=static_cast<Card*>(data);
                const double duration=card->slide_to?200000.:170000.;
                const double elapsed=(gdk_frame_clock_get_frame_time(clock)-card->slide_start)/duration;
                card->progress=std::lerp(card->slide_from,card->slide_to,ease(elapsed));
                if (card->input_overlay) gtk_widget_queue_allocate(card->input_overlay);
                gtk_widget_queue_draw(card->window);
                if (elapsed<1) return G_SOURCE_CONTINUE;
                card->slide_tick=0;
                if (!card->slide_to) card->close();
                return G_SOURCE_REMOVE;
            },this,nullptr);
    }
    void draw(cairo_t* cr) const {
        int w=gtk_widget_get_allocated_width(window),h=gtk_widget_get_allocated_height(window);
        cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE);
        cairo_set_source_rgba(cr,0,0,0,0); cairo_paint(cr);
        cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
        cairo_translate(cr,side?offset(w):0,side?0:offset(h));
        double edge=state.notice_outline;
        const bool press=kalwer::appearance.press();
        if (press) {
            const double a=edge/2;
            cairo_move_to(cr,a,a); cairo_line_to(cr,w-a-10,a);
            cairo_line_to(cr,w-a,10+a); cairo_line_to(cr,w-a,h-a);
            cairo_line_to(cr,a,h-a); cairo_close_path(cr);
        } else rounded_rectangle(cr,edge/2,edge/2,w-edge,h-edge+(side?0:8),8);
        theme_source_rgba(cr,0,.075,.043,.975); cairo_fill_preserve(cr);
        theme_source_rgba(cr,.31,.68,.47,.86); cairo_set_line_width(cr,edge); cairo_stroke(cr);
        if (press) {
            const SignalPaint paint{cr};
            paint(0,0,4,h,0x86ee76);
            for(int i=14;i<82;i+=4) paint(w-i,2,2,3,0x216c41);
        }
        if (side) {
            cairo_set_line_width(cr,2.5);
            cairo_arc(cr,33,37,20,0,2*G_PI);
            theme_source_rgba(cr,.16,.29,.21,1); cairo_stroke(cr);
            if (ring>0) {
                cairo_arc(cr,33,37,20,-G_PI/2,-G_PI/2+2*G_PI*ring);
                theme_source_rgba(cr,.53,.90,.66,1); cairo_stroke(cr);
            }
            auto* marker=pango_cairo_create_layout(cr);
            auto* marker_font=pango_font_description_from_string(press?"IBM Plex Mono Bold 13":"JetBrains Mono Bold 13");
            pango_layout_set_font_description(marker,marker_font);
            pango_font_description_free(marker_font);
            pango_layout_set_text(marker,(number?std::to_string(number):icon).c_str(),-1);
            PangoRectangle ink{};
            pango_layout_get_pixel_extents(marker,&ink,nullptr);
            cairo_move_to(cr,33-ink.x-ink.width/2.,37-ink.y-ink.height/2.);
            theme_source_rgba(cr,.80,.94,.84,1);
            if (draw_symbol) draw_symbol(cr,22,26,22);
            else pango_cairo_show_layout(cr,marker);
            const bool has_detail=number || !detail.empty() || content==Content::buttons;
            const double title_center=has_detail ? 27 : h/2.;
            auto* title_font=pango_font_description_from_string(press?"IBM Plex Mono Bold 11":"JetBrains Mono SemiBold 11");
            pango_layout_set_font_description(marker,title_font);
            pango_font_description_free(title_font);
            pango_layout_set_text(marker,title.c_str(),-1);
            pango_layout_set_width(marker,(w-75)*PANGO_SCALE);
            pango_layout_set_ellipsize(marker,PANGO_ELLIPSIZE_END);
            pango_layout_get_pixel_extents(marker,&ink,nullptr);
            cairo_move_to(cr,65,title_center-ink.y-ink.height/2.);
            pango_cairo_show_layout(cr,marker);
            if (number && !upcoming_key.empty()) {
                int title_width;
                pango_layout_get_pixel_size(marker,&title_width,nullptr);
                const double x=65+title_width+7;
                const int padding=6;
                pango_layout_set_width(marker,-1);
                pango_layout_set_text(marker,upcoming_key.c_str(),-1);
                int key_width;
                pango_layout_get_pixel_size(marker,&key_width,nullptr);
                key_width=std::min(key_width,std::max(1,int(w-x-10-2*padding)));
                pango_layout_set_width(marker,key_width*PANGO_SCALE);
                pango_layout_get_pixel_extents(marker,&ink,nullptr);
                rounded_rectangle(cr,x,title_center-11,key_width+2*padding,22,3);
                theme_source_rgba(cr,.40,.54,.45,.56); cairo_set_line_width(cr,1); cairo_stroke(cr);
                theme_source_rgba(cr,.80,.94,.84,1);
                cairo_move_to(cr,x+padding,title_center-ink.y-ink.height/2.);
                pango_cairo_show_layout(cr,marker);
            }
            g_object_unref(marker);
            if (number) {
                rounded_rectangle(cr,65,41,31,17,3);
                theme_source_rgba(cr,.40,.54,.45,1); cairo_set_line_width(cr,1); cairo_stroke(cr);
                draw_layout(cr,"Esc",69,41,"JetBrains Mono 8",.80,.94,.84);
                draw_layout(cr,"to cancel",102,40,"JetBrains Mono 9",.66,.79,.70);
            } else if (!detail.empty()) draw_layout(cr,detail,65,40,"JetBrains Mono 9",.66,.79,.70);
        } else {
            if (draw_symbol) draw_symbol(cr,13,12,22);
            else if (icon=="timer") {
                cairo_set_line_width(cr,1.8); theme_source_rgba(cr,.65,.92,.74,1);
                cairo_arc(cr,24,24,8,0,2*G_PI); cairo_stroke(cr);
                cairo_move_to(cr,21,12); cairo_line_to(cr,27,12);
                cairo_move_to(cr,24,12); cairo_line_to(cr,24,16);
                cairo_move_to(cr,24,19); cairo_line_to(cr,24,24); cairo_line_to(cr,28,26); cairo_stroke(cr);
            } else if (icon=="clipboard") {
                draw_clipboard_icon(cr,13,12,22);
            } else if (custom_icon) {
                int iw=gdk_pixbuf_get_width(custom_icon),ih=gdk_pixbuf_get_height(custom_icon);
                double ratio=22.0/std::max(iw,ih);
                cairo_save(cr); cairo_translate(cr,24-iw*ratio/2,23-ih*ratio/2);
                cairo_scale(cr,ratio,ratio); gdk_cairo_set_source_pixbuf(cr,custom_icon,0,0);
                cairo_paint(cr); cairo_restore(cr);
            } else draw_icon(cr,"kalwer",13,12,22);
            if (title.empty()) return;
            PangoLayout* text=pango_cairo_create_layout(cr);
            auto* font=pango_font_description_from_string(press?(interactive?"IBM Plex Mono Bold 10":"IBM Plex Mono Bold 12"):interactive?"JetBrains Mono SemiBold 10":"JetBrains Mono SemiBold 12");
            pango_layout_set_font_description(text,font); pango_font_description_free(font);
            pango_layout_set_text(text,title.c_str(),-1);
            int left=content_left();
            pango_layout_set_width(text,(w-left-(layout==Layout::wide?left:10))*PANGO_SCALE);
            pango_layout_set_alignment(text,layout==Layout::wide&&!interactive?PANGO_ALIGN_CENTER:PANGO_ALIGN_LEFT);
            pango_layout_set_ellipsize(text,PANGO_ELLIPSIZE_END);
            int height; pango_layout_get_pixel_size(text,nullptr,&height);
            cairo_move_to(cr,left,interactive?5:(h-height)/2);
            theme_source_rgba(cr,.80,.94,.84,1); pango_cairo_show_layout(cr,text); g_object_unref(text);
        }
    }
    GdkPixbuf* custom_icon=nullptr;
    void open(GdkMonitor* monitor,int x,int y,int width,int height,GtkWidget* widget=nullptr, Content kind=Content::input) {
        close();
        content=widget?kind:Content::passive;
        interactive=widget!=nullptr;
        const bool keyboard=interactive && !side;
        window=gtk_window_new(widget?GTK_WINDOW_TOPLEVEL:GTK_WINDOW_POPUP);
        auto* win=GTK_WINDOW(window);
        const char* window_title = "Kalwer notification";
        if (content==Content::buttons) window_title = "Kalwer actions";
        else if (content==Content::input) window_title = "Kalwer sudo";
        else if (side) window_title = "Kalwer countdown";
        gtk_window_set_title(win,window_title);
        gtk_window_set_accept_focus(win,interactive);
        gtk_window_set_focus_on_map(win,keyboard);
        if (widget) {
            gtk_window_set_icon_name(win,"kalwer");
            gtk_window_set_decorated(win,FALSE);
            gtk_window_set_resizable(win,FALSE);
            gtk_window_set_modal(win,keyboard);
            gtk_window_set_skip_taskbar_hint(win,TRUE);
            gtk_window_set_skip_pager_hint(win,TRUE);
        }
        gtk_window_set_keep_above(win,TRUE);
        gtk_widget_set_app_paintable(window,TRUE);
        if (auto* visual=gdk_screen_get_rgba_visual(gtk_widget_get_screen(window))) gtk_widget_set_visual(window,visual);
        gtk_widget_set_size_request(window,width,height);
#ifdef KALWER_HAVE_LAYER_SHELL
        if (gtk_layer_is_supported()) {
            gtk_layer_init_for_window(win); gtk_layer_set_monitor(win,monitor);
            gtk_layer_set_layer(win,GTK_LAYER_SHELL_LAYER_OVERLAY);
            const auto keyboard_mode=keyboard?GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE:
                interactive?GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND:GTK_LAYER_SHELL_KEYBOARD_MODE_NONE;
            gtk_layer_set_keyboard_mode(win,keyboard_mode);
            gtk_layer_set_anchor(win,GTK_LAYER_SHELL_EDGE_LEFT,TRUE);
            gtk_layer_set_anchor(win,GTK_LAYER_SHELL_EDGE_TOP,TRUE);
            GdkRectangle bounds{}; gdk_monitor_get_geometry(monitor,&bounds);
            gtk_layer_set_margin(win,GTK_LAYER_SHELL_EDGE_LEFT,x-bounds.x);
            gtk_layer_set_margin(win,GTK_LAYER_SHELL_EDGE_TOP,y-bounds.y);
            gtk_layer_set_exclusive_zone(win,-1);
        } else
#endif
        {
            if (keyboard) gtk_window_set_transient_for(win,GTK_WINDOW(state.window));
            gtk_window_move(win,x,y);
        }
        (void)monitor;
        GtkWidget* drawing=window;
        if (widget) {
            input_overlay=gtk_overlay_new();
            drawing=gtk_drawing_area_new();
            gtk_container_add(GTK_CONTAINER(input_overlay),drawing);
            gtk_overlay_add_overlay(GTK_OVERLAY(input_overlay),widget);
            g_signal_connect(input_overlay,"get-child-position",
                G_CALLBACK((+[](GtkOverlay* overlay,GtkWidget* child,GdkRectangle* allocation,gpointer data)->gboolean {
                    auto* card=static_cast<Card*>(data);
                    const int height=gtk_widget_get_allocated_height(GTK_WIDGET(overlay));
                    const int width=gtk_widget_get_allocated_width(GTK_WIDGET(overlay));
                    const int left=card->content==Content::buttons?(card->side?65:12):card->content_left();
                    int natural;
                    gtk_widget_get_preferred_height(child,nullptr,&natural);
                    const int x=left+(card->side?int(std::lround(card->offset(width))):0);
                    const int y=height-(card->content==Content::buttons?10:3)-natural+
                                (card->side?0:int(std::lround(card->offset(height))));
                    *allocation={x,y,std::max(1,width-left-10),natural};
                    return TRUE;
                })),this);
            gtk_container_add(GTK_CONTAINER(window),input_overlay);
        }
        g_signal_connect(drawing,"draw",G_CALLBACK(+[](GtkWidget*,cairo_t* cr,gpointer self)->gboolean {
            static_cast<Card*>(self)->draw(cr); return TRUE;
        }),this);
        gtk_widget_realize(window);
        if (widget) {
            gtk_widget_show_all(window);
            if (keyboard) {
                gtk_window_present(win);
                gtk_widget_grab_focus(widget);
            }
        } else {
            gdk_window_set_pass_through(gtk_widget_get_window(window),TRUE);
            gtk_widget_show(window);
        }
    }
};
// A layer with exclusive zone -1 uses the full monitor origin. GTK on
// Wayland often reports that same rectangle as the work area, although
// Hyprland centers the launcher in the remainder below an exclusive bar.
inline GdkPoint launcher_origin(GdkRectangle area) {
    GdkPoint fallback{area.x+(area.width-kWindowWidth)/2,area.y+(area.height-kWindowHeight)/2};
    if (!g_getenv("HYPRLAND_INSTANCE_SIGNATURE")) return fallback;
    gchar* args[]={const_cast<gchar*>("hyprctl"),const_cast<gchar*>("-j"),const_cast<gchar*>("clients"),nullptr};
    std::string json;
    if (!run_capture(args,json)) return fallback;
    auto* parser=json_parser_new();
    if (json_parser_load_from_data(parser,json.c_str(),-1,nullptr) &&
        JSON_NODE_HOLDS_ARRAY(json_parser_get_root(parser))) {
        auto* clients=json_node_get_array(json_parser_get_root(parser));
        for (guint i=0;i<json_array_get_length(clients);++i) {
            auto* client=json_array_get_object_element(clients,i);
            if (!client || json_object_get_int_member_with_default(client,"pid",-1)!=getpid() ||
                !json_object_get_boolean_member_with_default(client,"mapped",FALSE) ||
                g_strcmp0(json_object_get_string_member_with_default(client,"title",""),"Kalwer")!=0 ||
                !json_object_has_member(client,"at")) continue;
            auto* pos=json_object_get_array_member(client,"at");
            if (pos && json_array_get_length(pos)==2)
                fallback={int(json_array_get_int_element(pos,0)),int(json_array_get_int_element(pos,1))};
            break;
        }
    }
    g_object_unref(parser);
    return fallback;
}

inline void open_top_card(Card& card,GdkMonitor* monitor,const GdkRectangle& area,GtkWidget* widget=nullptr,
                          Content kind=Content::input) {
    int x,y; gtk_window_get_position(GTK_WINDOW(state.window),&x,&y);
#ifdef KALWER_HAVE_LAYER_SHELL
    if (gtk_layer_is_supported()) {
        const auto origin=launcher_origin(area);
        x=origin.x; y=origin.y;
    }
#endif
    int width=kind==Content::buttons?std::min(area.width,int(kSearchWidth)-28):
              card.layout==Layout::wide?kSearchWidth-28:300;
    const int height=kind==Content::buttons?76:46;
    x=std::clamp(x+int(kSearchX)+14,area.x,std::max(area.x,area.x+area.width-width));
    y=std::max(area.y,y+int(kSearchY)+update_banner.offset()-height);
    card.open(monitor,x,y,width,height,widget,kind);
}
struct Timer {
    Card top,side;
    kalwer::delaypress::Input input;
    GdkRectangle area{};
    GdkMonitor* monitor=nullptr;
    gint64 start=0,deadline=0,ended=0;
    guint source=0;
    double dwell=0;
    bool hide_after=false;
    std::string key;
    std::vector<kalwer::delaypress::Stroke> strokes;
    std::size_t typed=0;
    bool manual=false, send_escape=false, mouse=false;
    std::optional<kalwer::delaypress::Stroke> delayed_stroke;
    bool typing() const { return manual && deadline && typed>0; }
    void clear() {
        if(source) g_source_remove(source);
        source=0; deadline=0; ended=0; hide_after=false;
        top.close(); side.close(); g_clear_object(&top.custom_icon);
        input.reset(); g_clear_object(&monitor);
        manual=false; send_escape=false; mouse=false; delayed_stroke.reset(); typed=0; strokes.clear();
    }
    void hide_parent() {
        top.close();
        if (!hide_after) return;
        hide_after=false;
        stop_query(); state.opening=state.closing=false;
        state.hidden_us=g_get_monotonic_time();
        gtk_widget_hide(state.window);
    }
    void outcome(bool cancel) {
        if (!deadline) return;
        deadline=0;
        if (send_escape) input.release_shortcut();
        bool sent=!cancel && (manual?typed==strokes.size():delayed_stroke?input.send(*delayed_stroke):input.send());
        input.release_shortcut();
        ended=g_get_monotonic_time();
        if (manual) {
            side.title=cancel?"Canceled":sent?"Text typed":"Typing failed";
            side.detail=cancel && typed?"Stopped typing":"";
        } else {
            side.title=cancel?"Canceled":sent?key+" sent":mouse?"Click failed":"Keypress failed";
            side.detail=cancel?key+" skipped":"";
        }
        side.icon=cancel?"×":sent?"✓":"!";
        hide_parent();
    }
    void update() {
        gint64 now=g_get_monotonic_time();
        double age=(now-start)/1e6;
        if (top.window) {
            top.progress=std::min(ease(age/.20),ease((dwell-age)/.17));
            if (deadline) top.title=key+" in "+std::to_string(std::max(1,int(std::ceil((deadline-now)/1e6))))+" s";
            if (age>=dwell || !gtk_widget_get_visible(state.window)) hide_parent();
            else gtk_widget_queue_draw(top.window);
        }
        if (deadline && now>=deadline) {
            // A user may have reopened the launcher during a long countdown.
            if (gtk_window_is_active(GTK_WINDOW(state.window)) && gtk_widget_get_visible(state.window)) outcome(true);
            else if (!manual) outcome(false);
            else if (!input.send(strokes[typed])) outcome(false);
            else if (++typed==strokes.size()) outcome(false);
        }
        if (deadline || ended) {
            double left=(deadline-now)/1e6;
            if (ended || left<=3) {
                if (!side.window) {
                    side.side=true;
                    side.open(monitor,area.x+area.width-248,area.y+(area.height-74)/2,236,74);
                }
                if (ended) {
                    side.number=0; side.ring=1;
                    side.progress=ease((1.15-(now-ended)/1e6)/.18);
                } else if (manual && left<=0) {
                    side.title="Typing clipboard"; side.detail="Esc to stop";
                    side.number=0; side.icon="…"; side.ring=double(typed)/strokes.size();
                    side.progress=1;
                } else {
                    side.title=manual?"Typing clipboard":mouse?"Clicking":"Pressing";
                    side.upcoming_key=manual?"":key;
                    side.number=std::max(1,int(std::ceil(left))); side.ring=std::clamp(left/3.,0.,1.);
                    side.progress=ease(std::min(age,3-left)/.18);
                }
                gtk_widget_queue_draw(side.window);
            }
        }
    }
    void open_top(Layout layout,const std::string& message,const std::string& image) {
        top.layout=layout; top.title=message; top.icon=image; top.progress=0;
        if (!image.empty() && image!="timer" && image!="kalwer" && image!="clipboard") {
            if (g_path_is_absolute(image.c_str()))
                top.custom_icon=gdk_pixbuf_new_from_file_at_scale(image.c_str(),64,64,TRUE,nullptr);
            else top.custom_icon=gtk_icon_theme_load_icon(state.icon_theme,image.c_str(),48,GTK_ICON_LOOKUP_FORCE_SIZE,nullptr);
        }
        open_top_card(top,monitor,area);
    }
};
inline Timer timer;
inline gboolean tick(gpointer) {
    timer.source=0;
    timer.update();
    gint64 now=g_get_monotonic_time();
    if (!timer.deadline && !timer.top.window && (!timer.ended || now-timer.ended>1150000)) {
        timer.clear();
        if (!state.resident && !gtk_widget_get_visible(state.window) && !state.settings_window && !state.output_window)
            g_application_quit(G_APPLICATION(state.app));
        return G_SOURCE_REMOVE;
    }
    guint next=16;
    if (!timer.top.window && timer.deadline-now>3000000)
        next=std::max<gint64>(1,(timer.deadline-now-3000000)/1000);
    timer.source=g_timeout_add(next,tick,nullptr);
    return G_SOURCE_REMOVE;
}
inline void cancel() {
    timer.outcome(true);
    if (timer.source) g_source_remove(timer.source);
    timer.source=g_timeout_add(1,tick,nullptr);
}
inline void start(const std::string& command, const char* clipboard=nullptr,
                  gint64 submitted=0, int group=0) {
    const bool manual=command=="/manualpaste";
    if (timer.deadline && (timer.hide_after || timer.typing())) return;
    auto request=manual?std::optional{kalwer::delaypress::Request{kalwer::delaypress::keys[0],3}}
                       :kalwer::delaypress::parse(command);
    if (timer.deadline && !request) return;
    timer.clear();
    timer.start=submitted?submitted:g_get_monotonic_time();
    timer.monitor=kalwer::popup_monitor(GTK_WINDOW(state.window));
    if (!timer.monitor) return;
    g_object_ref(timer.monitor); gdk_monitor_get_workarea(timer.monitor,&timer.area);
    std::string error;
    if (manual) {
        if (!clipboard || !*clipboard) error="Clipboard has no text";
        else if (auto strokes=kalwer::delaypress::text_strokes(clipboard,group); strokes && !strokes->empty())
            timer.strokes=std::move(*strokes);
        else error="Text needs a different keyboard layout";
    }
    if (!request) error="Use /delaypress enter 20s or /delaypress mouse1 20s";
    if (request && request->stroke) {
        timer.delayed_stroke=request->stroke;
        timer.strokes.push_back(*request->stroke);
    }
    if (error.empty()) error=timer.input.arm(*request,cancel,timer.strokes);
    if (!error.empty()) {
        timer.dwell=2.4; timer.open_top(Layout::wide,error,"kalwer");
    } else {
        timer.manual=manual;
        timer.mouse=request->mouse!=nullptr;
        timer.send_escape=request->key.keysym==GDK_KEY_Escape;
        timer.key=manual?"Clipboard":request->label.empty()?request->key.name:request->label; timer.deadline=timer.start+gint64(request->seconds)*G_USEC_PER_SEC;
        timer.hide_after=true; timer.dwell=std::min(1.65,request->seconds-.40);
        timer.open_top(state.notice_wide?Layout::wide:Layout::compact,"",manual?"clipboard":state.notice_icon);
    }
    timer.update();
    timer.source=g_timeout_add(16,tick,nullptr);
}
inline void manualpaste() {
    static guint request=0;
    struct Pending { guint id; int group; gint64 submitted; };
    int group=0;
    if (auto* event=gtk_get_current_event()) {
        if (event->type==GDK_KEY_PRESS) group=event->key.group;
        gdk_event_free(event);
    }
    gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
        +[](GtkClipboard*,const gchar* text,gpointer data) {
            auto* pending=static_cast<Pending*>(data);
            if (request==pending->id && state.window && gtk_widget_get_visible(state.window) &&
                !state.closing && std::string(gtk_entry_get_text(GTK_ENTRY(state.entry)))=="/manualpaste")
                start("/manualpaste",text,pending->submitted,pending->group);
            delete pending;
        },new Pending{++request,group,g_get_monotonic_time()});
}
}
