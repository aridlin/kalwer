package pl.aridlin.kalwer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ResolveInfo;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.AlarmClock;
import android.provider.MediaStore;
import android.provider.Settings;
import android.text.Editable;
import android.text.InputFilter;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import pl.aridlin.kalwer.AppCatalog.App;

public final class MainActivity extends Activity {
    private static int TEXT = 0xffd0e8d6, MUTED = 0xff92b89f, GREEN = 0xff79d394;
    private AppCatalog catalog;
    private final AppCatalog.Callback catalogCallback = this::catalogLoaded;
    private final List<App> apps = new ArrayList<>();
    private final List<Result> results = new ArrayList<>();
    private Set<String> favourites;
    private SharedPreferences prefs;
    private FieldBackground root;
    private EditText query;
    private LinearLayout searchPanel;
    private TextView launcherNotice;
    private TextView status;
    private ListView list;
    private ResultAdapter adapter;
    private boolean catalogReady, loading;
    private String pendingSubmit;
    private int selected;
    private boolean capturing;
    private GamePopup gamePopup;
    private FilePopup filePopup;
    private ServicePopup servicePopup;
    private AppUpdates updates;
    private final Notes notes = new Notes(this);
    boolean updatesVisible(){return !isFinishing() && !isDestroyed() && gamePopup==null && filePopup==null && servicePopup==null && hasWindowFocus();}
    private String rewardedCalculation="";
    private static final int IMPORT_WAD=904, IMPORT_KAR=905;
    private static final String[] GAME_COMMANDS={"/snake","/minesweeper","/peggle","/pvz","/chess","/shop","/tetris","/breakout","/kar","/koom","/games"};
    private static final int[] GAME_DISPLAY_ORDER = {10, 5, 7, 4, 8, 9, 1, 2, 3, 0, 6};
    private static final String[] GAME_NAMES={"Snake","Minesweeper","Peggle","Garden Defense","Chess","Koin Shop","Tetris","Breakout","Kar","Koom","Games"};
    private void addPassive(int amount){long total=prefs.getLong("passive_koins",0);if(total<999999999999L-amount)prefs.edit().putLong("passive_koins",total+amount).apply();}
    private void openGame(int kind,boolean unlock){
        if(gamePopup!=null)return;
        query.clearFocus();query.removeCallbacks(showIme);((InputMethodManager)getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(query.getWindowToken(),0);
        root.setVisibility(View.INVISIBLE);
        try{gamePopup=new GamePopup(this,kind,popupSnapshot,()->pickGamePack(false),this::finish,unlock);gamePopup.show();}
        catch(RuntimeException | LinkageError e){gamePopup=null;root.setVisibility(View.VISIBLE);Toast.makeText(this,"Could not open native games: "+e.getMessage(),Toast.LENGTH_LONG).show();}
    }

    private android.graphics.Bitmap popupSnapshot;
    private static final int CAPTURE=901,EXPORT_CONFIG=902,IMPORT_CONFIG=903;
    private final BackdropCaptureService.Receiver backdropReceiver=image->{
        capturing=false;
        if(isDestroyed() || isFinishing()){if(image!=null)image.recycle();return;}
        getWindow().getDecorView().setAlpha(1);
        if(image!=null){root.setSnapshot(image.launcher);if(popupSnapshot!=null)popupSnapshot.recycle();popupSnapshot=image.popup;}else Toast.makeText(this,"Backdrop unavailable; transparent surface retained",Toast.LENGTH_LONG).show();
        showKeyboard();
    };
    private final Runnable showIme = () -> {
        if (gamePopup==null && filePopup==null && servicePopup==null && !capturing && !isFinishing() && query.hasWindowFocus()) {
            ((InputMethodManager) getSystemService(INPUT_METHOD_SERVICE)).showSoftInput(query, InputMethodManager.SHOW_IMPLICIT);
        }
    };

    private static final class RankedApp {
        final App app;
        final int score;
        final boolean pinned;
        RankedApp(App app, int score, boolean pinned) { this.app = app; this.score = score; this.pinned = pinned; }
    }

    private static final class Result {
        final String title, detail, symbol;
        final Runnable action;
        final App app;
        Result(String t, String d, String s, Runnable a, App app) {
            title = t; detail = d; symbol = s; action = a; this.app = app;
        }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences("kalwer", MODE_PRIVATE);
        Appearance.load(prefs);applyPalette();
        catalog = AppCatalog.get(this);
        favourites = new HashSet<>(prefs.getStringSet("favourites", new HashSet<>()));
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        if (Build.VERSION.SDK_INT >= 28) {
            getWindow().getAttributes().layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        buildUi();
        updates=new AppUpdates(this);
        if (Build.VERSION.SDK_INT >= 33) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(0, ()->{if(gamePopup!=null)gamePopup.closeAnimated();else finish();});
        }
        String restored = state != null ? state.getString("query", "") : retainedQuery();
        query.setText(SearchWidget.SEARCH.equals(getIntent().getAction())?"":restored);
        query.setSelection(query.length());
        if (state != null) selected = state.getInt("selected", 0);
        refreshResults();
        root.post(()->handleShare(getIntent()));
        if(Appearance.mode>0 || Appearance.popupMode>0)root.post(this::requestBackdrop);
    }

    private void openService(boolean memes){
        if(servicePopup!=null)servicePopup.dismiss();
        query.clearFocus();query.removeCallbacks(showIme);((InputMethodManager)getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(query.getWindowToken(),0);
        root.setVisibility(View.INVISIBLE);
        servicePopup=new ServicePopup(this,prefs,memes,popupSnapshot,()->{servicePopup=null;root.setVisibility(View.VISIBLE);showKeyboard();});
        servicePopup.start();
    }
    private static final String DOWNLOAD = "/ytdownload";
    private static final String DOWNLOAD_SERVER = "/ytdownload-server";
    private static final String DEFAULT_DOWNLOAD_SERVER = "https://prol.aridlin.pl/ytdownload/";
    private static final String DOWNLOAD_UNAVAILABLE = "Download server is on 08:00–22:30 Warsaw time.";
    private boolean checkingDownload;

    private void configureDownload(String supplied, String link) {
        if (supplied != null && !supplied.trim().isEmpty()) {
            String address = downloadEndpoint(supplied);
            if (address == null) {
                Toast.makeText(this, "Enter the HTTPS address of the download server", Toast.LENGTH_LONG).show();
                return;
            }
            prefs.edit().putString("download_server", address).apply();
            Toast.makeText(this, "Download server saved", Toast.LENGTH_SHORT).show();
            if (link != null) downloadVideo(link);
            return;
        }

        EditText address = new EditText(this);
        address.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        address.setSingleLine(true);
        address.setHint("https://");
        address.setText(prefs.getString("download_server", DEFAULT_DOWNLOAD_SERVER));
        FrameLayout field = new FrameLayout(this);
        field.setPadding(dp(24), dp(6), dp(24), 0);
        field.addView(address);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Download server")
                .setView(field).setPositiveButton("Save", null).setNegativeButton("Cancel", null).create();
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String endpoint = downloadEndpoint(address.getText().toString());
            if (endpoint == null) {
                address.setError("Enter the HTTPS address of the download server");
                return;
            }
            prefs.edit().putString("download_server", endpoint).apply();
            dialog.dismiss();
            if (link != null) downloadVideo(link);
        }));
        dialog.show();
    }

    private static String downloadEndpoint(String raw) {
        String value = raw.trim();
        if (value.length() > 512 || !value.matches("[A-Za-z0-9._~:/-]+")) return null;
        try {
            java.net.URI address = new java.net.URI(value);
            String host = address.getHost();
            if (host == null || address.getPort() == 0 || address.getPort() > 65535) return null;
            boolean https = "https".equals(address.getScheme());
            boolean loopback = "http".equals(address.getScheme())
                    && ("localhost".equals(host) || "127.0.0.1".equals(host));
            return https || loopback ? value.replaceFirst("/+$", "") + "/" : null;
        } catch (java.net.URISyntaxException invalid) {
            return null;
        }
    }

    private void downloadVideo(String link) {
        if (checkingDownload) return;
        String saved = downloadEndpoint(prefs.getString("download_server", DEFAULT_DOWNLOAD_SERVER));
        String server = saved == null ? DEFAULT_DOWNLOAD_SERVER : saved;
        checkingDownload = true;
        new Thread(() -> {
            boolean available = downloadServerReady(server);
            runOnUiThread(() -> {
                checkingDownload = false;
                if (isDestroyed() || isFinishing() || !hasWindowFocus()) return;
                if (available) {
                    if (servicePopup != null) servicePopup.dismiss();
                    query.clearFocus();
                    query.removeCallbacks(showIme);
                    ((InputMethodManager)getSystemService(INPUT_METHOD_SERVICE))
                            .hideSoftInputFromWindow(query.getWindowToken(), 0);
                    root.setVisibility(View.INVISIBLE);
                    servicePopup = new ServicePopup(this, prefs, false, popupSnapshot, () -> {
                        servicePopup = null;
                        root.setVisibility(View.VISIBLE);
                        showKeyboard();
                    });
                    servicePopup.downloader = new VideoDownloadPane(servicePopup, server, link);
                }
                else showLauncherNotice(DOWNLOAD_UNAVAILABLE);
            });
        }, "Kalwer download check").start();
    }

    private void closeLauncherNotice() {
        if (launcherNotice == null) return;
        if (launcherNotice.getParent() instanceof ViewGroup container) container.removeView(launcherNotice);
        launcherNotice = null;
    }

    void showLauncherNotice(String message) {
        closeLauncherNotice();
        if (searchPanel == null || !searchPanel.isShown() || searchPanel.getWidth() == 0) return;
        TextView body = text(message, 12, TEXT);
        body.setPadding(dp(13), 0, dp(13), 0);
        body.setMaxLines(2);
        body.setBackground(panel(0xf4112c1e, 0xcc79d394).anchor(body));
        body.setElevation(dp(6));
        int height = dp(45);
        int[] searchLocation = new int[2];
        int[] rootLocation = new int[2];
        searchPanel.getLocationInWindow(searchLocation);
        root.getLocationInWindow(rootLocation);
        FrameLayout.LayoutParams placement = new FrameLayout.LayoutParams(
                searchPanel.getWidth(), height, Gravity.TOP | Gravity.LEFT);
        placement.leftMargin = searchLocation[0] - rootLocation[0] - root.getPaddingLeft();
        placement.topMargin = Math.max(0,
                searchLocation[1] - rootLocation[1] - root.getPaddingTop() - height - dp(3));
        root.addView(body, placement);
        launcherNotice = body;
        LauncherMotion.enter(body, 0, 7, .99f, 0, 180);
        body.announceForAccessibility(message);
        body.postDelayed(() -> {
            if (launcherNotice == body) closeLauncherNotice();
        }, 5500);
    }

    private static boolean downloadServerReady(String server) {
        java.net.HttpURLConnection connection = null;
        try {
            connection = (java.net.HttpURLConnection) new java.net.URL(server + "health").openConnection();
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(4000);
            connection.setReadTimeout(4000);
            if (connection.getResponseCode() != 200) return false;
            try (java.io.InputStream body = new java.io.BufferedInputStream(connection.getInputStream())) {
                for (char expected : "kalwer-ytdownload-v1\n".toCharArray())
                    if (body.read() != expected) return false;
                return body.read() == -1;
            }
        } catch (java.io.IOException error) {
            return false;
        } finally {
            if (connection != null) connection.disconnect();
        }
    }

    private boolean handleShare(Intent intent){
        if(intent==null || !(Intent.ACTION_SEND.equals(intent.getAction())||Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction())))return false;
        Intent shared=new Intent(intent);intent.setAction(Intent.ACTION_MAIN);
        if(servicePopup!=null)servicePopup.dismiss();
        new AlertDialog.Builder(this).setTitle("Share to Kalwer").setItems(new String[]{"Binup","Memes"},(dialog,which)->{
            openService(which==1);servicePopup.incoming(shared);
        }).setNegativeButton("Cancel",null).show();
        return true;
    }

    private String retainedQuery() {
        long age = System.currentTimeMillis() - prefs.getLong("last_closed", 0);
        return age >= 0 && age < prefs.getInt("retention_ms", 3000) ? prefs.getString("query", "") : "";
    }

    @Override protected void onResume() {
        super.onResume();
        loadApps();
        if(updates!=null)updates.resume();
        if(gamePopup!=null)gamePopup.setResumed(true);
        showKeyboard();
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if(handleShare(intent))return;
        if(gamePopup!=null){
            if(!SearchWidget.SEARCH.equals(intent.getAction()))return;
            gamePopup.dismiss();gamePopup=null;root.setVisibility(View.VISIBLE);
        }
        query.setText(SearchWidget.SEARCH.equals(intent.getAction())?"":retainedQuery());
        query.setSelection(query.length());
        showKeyboard();
    }

    @Override protected void onPause() {
        closeLauncherNotice();
        if(gamePopup!=null)gamePopup.setResumed(false);
        pendingSubmit = null;
        prefs.edit().putString("query", query.getText().toString())
                .putLong("last_closed", System.currentTimeMillis()).apply();
        super.onPause();
    }

    @Override protected void onSaveInstanceState(Bundle out) {
        out.putString("query", query.getText().toString());
        out.putInt("selected", selected);
        super.onSaveInstanceState(out);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && !capturing) { immersive(); showKeyboard(); }
    }

    private void immersive() {
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.systemBars());
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }

    private void showKeyboard() {
        if(capturing || gamePopup!=null || filePopup!=null || servicePopup!=null)return;
        query.requestFocus();
        query.removeCallbacks(showIme);
        query.post(showIme);
    }

    private void buildUi() {
        boolean reveal = root == null;
        root = new FieldBackground(this);
        root.setOpacity(prefs.getInt("opacity", 72));
        setContentView(root);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(12), dp(18), dp(8));
        FrameLayout.LayoutParams body = new FrameLayout.LayoutParams(
                Math.min(getResources().getDisplayMetrics().widthPixels, dp(640)), -1, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        root.addView(content, body);
        root.addOnLayoutChangeListener((v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
            int width = Math.min(right - left - root.getPaddingLeft() - root.getPaddingRight(), dp(640));
            if (width > 0 && content.getLayoutParams().width != width) {
                content.getLayoutParams().width = width;
                content.requestLayout();
            }
        });
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                Insets safe = insets.getInsets(WindowInsets.Type.displayCutout() | WindowInsets.Type.systemBars());
                Insets ime = insets.getInsets(WindowInsets.Type.ime());
                root.setPadding(safe.left, safe.top, safe.right, Math.max(safe.bottom, ime.bottom));
            } else {
                root.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                        insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            }
            return insets;
        });
        LinearLayout header = new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        boolean signal = Appearance.theme == Appearance.SIGNAL_GEOMETRY;
        float density = getResources().getDisplayMetrics().density;
        TextView brand = text("KALWER", signal ? 17 : 14, signal ? SignalDrawable.INK : GREEN);
        if (!signal) brand.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        brand.setLetterSpacing(signal ? -.03f : .16f);
        if (Appearance.theme == Appearance.DITHER_PRESS) {
            brand.setBackground(new PressDrawable(SignalDrawable.Surface.MASTHEAD, density));
            brand.setPadding(dp(44), 0, 0, 0);
            brand.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        } else if (!signal) {
            GradientDrawable headerShade = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                    new int[]{Appearance.tint(0x9b0a1c12), Color.TRANSPARENT});
            headerShade.setCornerRadius(dp(18));
            header.setBackground(headerShade);
            brand.setPadding(dp(9), 0, 0, 0);
        }
        if (signal) {
            brand.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD));
            brand.setBackground(new SignalDrawable(SignalDrawable.Surface.MASTHEAD, density));
            brand.setPadding(dp(9), 0, 0, 0);
        }
        header.addView(brand, new LinearLayout.LayoutParams(0, dp(48), 1));
        header.addView(button("⚙", "Kalwer settings", this::settings), new LinearLayout.LayoutParams(dp(48), dp(48)));
        header.addView(button("×", "Close Kalwer", this::finish), new LinearLayout.LayoutParams(dp(48), dp(48)));
        content.addView(header);

        LinearLayout search = new LinearLayout(this);
        searchPanel = search;
        search.setGravity(Gravity.CENTER_VERTICAL);
        search.setBackground(Appearance.theme == Appearance.DITHER_PRESS
                ? new PressDrawable(SignalDrawable.Surface.SEARCH, getResources().getDisplayMetrics().density)
                : signal ? new SignalDrawable(SignalDrawable.Surface.SEARCH, density)
                : panel(0xd9001b0f, GREEN).anchor(search));
        if (!signal) {
            View magnifier = new View(this) {
                private final android.graphics.Paint paint =
                        new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);

                @Override protected void onDraw(android.graphics.Canvas canvas) {
                    super.onDraw(canvas);
                    paint.setColor(GREEN);
                    paint.setStyle(android.graphics.Paint.Style.STROKE);
                    paint.setStrokeWidth(dp(1.6f));
                    paint.setStrokeCap(android.graphics.Paint.Cap.ROUND);
                    float x = getWidth() * .56f;
                    float y = getHeight() * .5f - dp(2);
                    canvas.drawCircle(x, y, dp(6), paint);
                    canvas.drawLine(x + dp(4), y + dp(4), x + dp(9), y + dp(9), paint);
                }
            };
            magnifier.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            search.addView(magnifier, new LinearLayout.LayoutParams(dp(42), -1));
        }
        query = new EditText(this);
        query.setId(R.id.search_query);
        query.setSingleLine(true);
        query.setTextColor(TEXT);
        query.setHintTextColor(MUTED);
        if (signal) query.setHighlightColor(SignalDrawable.RED_FILL);
        query.setTextSize(18);
        query.setTypeface(Typeface.MONOSPACE);
        query.setHint("Search apps or commands");
        query.setContentDescription("Search apps, calculate, or search Google");
        query.setBackgroundColor(Color.TRANSPARENT);
        query.setPadding(dp(signal ? 50 : 2), dp(12), dp(4), dp(12));
        query.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        if (signal && Build.VERSION.SDK_INT >= 29 && query.getTextCursorDrawable() != null) {
            Drawable cursor = query.getTextCursorDrawable().mutate();
            cursor.setTint(Appearance.SIGNAL_CREAM);
            query.setTextCursorDrawable(cursor);
        }
        query.setFilters(new InputFilter[]{new InputFilter.LengthFilter(2048)});
        query.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        search.addView(query, new LinearLayout.LayoutParams(0, -2, 1));
        search.addView(button("×", "Clear search", () -> query.setText("")), new LinearLayout.LayoutParams(dp(48), dp(56)));
        LinearLayout.LayoutParams searchLayout = new LinearLayout.LayoutParams(-1, dp(58));
        searchLayout.topMargin = dp(4);
        content.addView(search, searchLayout);

        LinearLayout modes = new LinearLayout(this);
        modes.addView(button("> ACTIONS", "Phone quick actions", () -> setQuery("> ")), new LinearLayout.LayoutParams(0, dp(48), 1));
        modes.addView(button("? GOOGLE", "Google search mode", () -> setQuery("? " + SearchLogic.googleQuery(query.getText().toString()))), new LinearLayout.LayoutParams(0, dp(48), 1));
        modes.addView(button("↵ GO", "Open selected result", this::submit), new LinearLayout.LayoutParams(dp(72), dp(48)));
        LinearLayout.LayoutParams modeLayout = new LinearLayout.LayoutParams(-1, -2);
        modeLayout.topMargin = dp(3);
        content.addView(modes, modeLayout);
        status = text("Loading installed apps…", 12, MUTED);
        status.setPadding(dp(4), dp(3), 0, dp(9));
        content.addView(status);
        list = new ListView(this);
        list.setId(R.id.search_results);
        list.setDivider(new android.graphics.drawable.ColorDrawable(Color.TRANSPARENT));
        list.setDividerHeight(dp(signal ? 2 : 6));
        list.setCacheColorHint(Color.TRANSPARENT);
        list.setSelector(new RippleDrawable(ColorStateList.valueOf(0x2679d394), null,
                panel(Color.WHITE, Color.TRANSPARENT)));
        list.setDrawSelectorOnTop(true);
        list.setClipToPadding(false);
        list.setPadding(0, dp(2), 0, dp(12));
        adapter = new ResultAdapter();
        list.setAdapter(adapter);
        list.setOnItemClickListener((parent, view, position, id) -> activate(position));
        list.setOnItemLongClickListener((parent, view, position, id) -> { toggleFavourite(position); return true; });
        content.addView(list, new LinearLayout.LayoutParams(-1, 0, 1));
        query.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                selected = 0;
                pendingSubmit = null;
                refreshResults();
                list.setSelection(0);
            }
            public void afterTextChanged(Editable s) {}
        });
        query.setOnEditorActionListener((v, action, event) -> {
            if (action == EditorInfo.IME_ACTION_GO || action == EditorInfo.IME_ACTION_SEARCH
                    || (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                if (event == null || event.getAction() == KeyEvent.ACTION_DOWN) {
                    if (event != null && event.isAltPressed()) toggleFavourite(selected); else submit();
                }
                return true;
            }
            return false;
        });
        query.setOnKeyListener((v, key, event) -> {
            if (event.getAction() != KeyEvent.ACTION_DOWN) return false;
            if (key == KeyEvent.KEYCODE_ESCAPE) { finish(); return true; }
            if (key == KeyEvent.KEYCODE_DPAD_DOWN || key == KeyEvent.KEYCODE_DPAD_UP) {
                if (!results.isEmpty()) {
                    selected = Math.floorMod(selected + (key == KeyEvent.KEYCODE_DPAD_DOWN ? 1 : -1), results.size());
                    adapter.notifyDataSetChanged();
                    list.smoothScrollToPosition(selected);
                }
                return true;
            }
            return false;
        });
        if (reveal) {
            LauncherMotion.enter(header, 0, -6, 1, 0, 170);
            LauncherMotion.enter(search, 0, 7, .987f, 10, 220);
            LauncherMotion.enter(modes, 0, 7, 1, 30, 200);
            LauncherMotion.enter(status, 0, 6, 1, 45, 205);
            LauncherMotion.enter(list, 0, 12, 1, 58, 240);
        }
        immersive();
    }

    private void setQuery(String value) { query.setText(value); query.setSelection(query.length()); showKeyboard(); }

    private void loadApps() {
        if (loading) return;
        loading = true;
        catalog.load(catalogCallback);
    }

    private void catalogLoaded(List<App> found) {
        if (isDestroyed() || isFinishing()) return;
        loading = false;
        if (found == null) { pendingSubmit = null; status.setText(R.string.apps_unavailable); return; }
        apps.clear(); apps.addAll(found); catalogReady = true;
        refreshResults();
        if (pendingSubmit != null && pendingSubmit.equals(query.getText().toString())) {
            pendingSubmit = null; submit();
        }
    }

    private void refreshResults() {
        if (query == null || adapter == null || isDestroyed() || isFinishing()) return;
        results.clear();
        String q = query.getText().toString().trim();
        if(q.startsWith("+") || q.equals("/wemote") || q.startsWith("/wemote ")){
            if(!TextTools.ready()){TextTools.load(this,this::refreshResults);results.add(new Result("Loading text tools…","","",()->{},null));}
            else for(TextTools.Item item:TextTools.search(q))results.add(new Result(item.value,item.name,"",()->copy(item.value),null));
        } else if(q.startsWith("&")){categoryResults(q);
        } else if(q.equals("/categories")){results.add(new Result("Manage app groups","Create and edit &group shortcuts","",()->AppGroups.manage(this,prefs,apps,this::refreshResults),null));
        } else if(q.equals("/updates")){
            results.add(new Result("Kalwer updates","Check and install updates","↓",()->updates.check(true),null));
        } else if (q.startsWith("*")) {
            Notes.Command note = Notes.parse(q);
            results.add(new Result(note.title(), note.text(), "*", () -> notes.open(note), null));
        } else if (q.startsWith(":")) {
            String filter = q.substring(1).trim();
            results.add(new Result("Find files", filter.isEmpty() ? "Browse folders and files" : filter,
                    "▤", () -> openFiles(true, filter), null));
        } else if (q.equals("/settings") || q.equals("/config")) {
            results.add(new Result("Kalwer settings", "Transparency, query memory & controls", "⚙", this::settings, null));
        } else if(q.startsWith("/")) {
            String command = q.toLowerCase(java.util.Locale.ROOT);
            addCommand(command, "/settings", "⚙", "Kalwer settings", "Appearance and controls", this::settings);
            addCommand(command, "/help", "Help", "Commands and shortcuts", () -> showHelp(false));
            addCommand(command, "/apps", "Apps", "Search installed apps", () -> setQuery(""));
            addCommand(command, "/files", "Find files", "Search a selected folder", () -> setQuery(":"));
            if (command.startsWith("/files ")) {
                String filter = q.substring("/files ".length()).trim();
                results.add(new Result("Find files", filter, "▤", () -> openFiles(true, filter), null));
            }
            addCommand(command, "/web", "Web search", "Search Google", () -> setQuery("? "));
            if (command.startsWith("/web ")) addGoogle(q.substring("/web ".length()));
            addCommand(command, "/file", "▤", "Files", "Browse, preview, copy and share", () -> openFiles(true, null));
            if (command.startsWith("/file "))
                results.add(new Result("Files", "Browse, preview, copy and share", "▤", () -> openFiles(true, null), null));
            addCommand(command, "/categories", "App groups", "Manage &group shortcuts",
                    () -> AppGroups.manage(this, prefs, apps, this::refreshResults));
            addCommand(command, "/updates", "↓", "Kalwer updates", "Check and install updates", () -> updates.check(true));
            addCommand(command, "/wemote", "☺", "Emoticons", "Search and copy emoticons", () -> setQuery("/wemote "));
            addCommand(command, "/unicode", "+", "Unicode", "Search characters or enter a hex code", () -> setQuery("+"));
            addCommand(command, "/binup", "↑", "Binup", "Files and text", () -> openService(false));
            addCommand(command, "/memes", "▧", "Memes", "Browse and upload", () -> openService(true));
            if (DOWNLOAD.startsWith(command) || command.startsWith(DOWNLOAD + " ")) {
                String link = q.substring(Math.min(q.length(), DOWNLOAD.length())).trim();
                results.add(new Result("Video download", "Download MP4 or MP3", "↓",
                        () -> downloadVideo(link), null));
            }
            // Game indices belong to the native runtime. Only change their display order.
            if (command.equals("/unlockall")) results.add(new Result("Unlock games", "", "", () -> openGame(10, true), null));
            else if (command.equals("/doom")) results.add(new Result("Koom", "Play", "", () -> openGame(9, false), null));
            else {
                for (int kind : GAME_DISPLAY_ORDER) {
                    addCommand(command, GAME_COMMANDS[kind], GAME_NAMES[kind], GAME_COMMANDS[kind], () -> openGame(kind, false));
                }
                addCommand(command, "/koins", "Koin Shop", "Balance, purchases and upgrades", () -> openGame(5, false));
            }
            if (DOWNLOAD_SERVER.startsWith(command) || command.startsWith(DOWNLOAD_SERVER + " ")) {
                String address = q.substring(Math.min(q.length(), DOWNLOAD_SERVER.length())).trim();
                results.add(new Result("Download server", "Set the video download server", "⚙",
                        () -> configureDownload(address, null), null));
            }
            addCommand(command, "/config-save", "Export appearance", "Save an appearance preset", () -> pickConfig(true));
            addCommand(command, "/config-load", "Import appearance", "Restore an appearance preset", () -> pickConfig(false));
            addCommand(command, "/wad-import", "Import WAD", "Open a Doom-compatible WAD", () -> pickGamePack(false));
            addCommand(command, "/kar-import", "Import Kar artwork", "Open a .karp and optional .kars file", () -> pickGamePack(true));
            addCommand(command, "/about", "About Kalwer", "Version and credits", () -> showHelp(true));
            addCommand(command, "/exit", "Close Kalwer", "", this::finish);
        } else if (q.startsWith("?")) {
            if (!SearchLogic.googleQuery(q).isEmpty()) addGoogle(q);
        } else if (q.startsWith(">")) {
            actions(q.substring(1).trim());
        } else {
            String answer = SearchLogic.calculate(q);
            if (answer != null) results.add(new Result(answer, "Calculator · tap to copy", "=", () -> {copy(answer);if(!q.equals(rewardedCalculation)){addPassive(1);rewardedCalculation=q;}}, null));
            if (catalogReady) {
                SearchLogic.Query prepared = new SearchLogic.Query(q);
                List<RankedApp> matches = new ArrayList<>();
                for (App app : apps) {
                    int score = SearchLogic.scoreNormalized(app.nameKey, app.packageKey, prepared);
                    if (score >= 0) matches.add(new RankedApp(app, score, favourites.contains(app.id)));
                }
                matches.sort(Comparator.<RankedApp, Boolean>comparing(a -> !a.pinned)
                        .thenComparingInt(a -> a.score).thenComparing(a -> a.app.nameKey));
                for (RankedApp match : matches) {
                    App app = match.app;
                    results.add(new Result(app.title, app.component.getPackageName(), "", () -> launch(
                        new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(app.component)
                                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED)), app));
                }
                if (results.isEmpty() && !q.isEmpty()) addGoogle(q);
            }
        }
        selected = Math.max(0, Math.min(selected, results.size() - 1));
        String hint;
        if (q.startsWith(">")) hint = "PHONE ACTIONS · Enter to open";
        else if (q.startsWith("?")) hint = "GOOGLE · type a query, then Enter";
        else if (q.startsWith("/")) hint = "";
        else if (!catalogReady) hint = "Loading installed apps…";
        else if (results.size() == 1 && results.get(0).symbol.equals("?")) hint = "No local matches · Enter searches Google";
        else if (results.stream().anyMatch(result -> result.app != null))
            hint = results.size() + " results · Hold an app to pin";
        else hint = "";
        status.setText(hint);
        status.setVisibility(hint.isEmpty() ? View.GONE : View.VISIBLE);
        adapter.notifyDataSetChanged();
    }

    private void addCommand(String query, String command, String title, String detail, Runnable action) {
        addCommand(query, command, "", title, detail, action);
    }

    private void addCommand(String query, String command, String symbol, String title, String detail, Runnable action) {
        if (command.startsWith(query)) {
            Result row = new Result(title, detail, symbol, action, null);
            if (command.equals(query)) results.add(0, row);
            else results.add(row);
        }
    }

    private void showHelp(boolean about) {
        String body;
        String title;
        if (about) {
            title = "About Kalwer";
            try {
                body = "Kalwer " + getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
            } catch (android.content.pm.PackageManager.NameNotFoundException ignored) {
                body = "Kalwer";
            }
        } else {
            title = "Kalwer help";
            body = "Type a name to find an app. Hold an app to pin it.\n\n"
                    + "? searches the web. : searches a selected file folder.\n"
                    + "& opens app groups. + finds Unicode. > opens phone actions.\n\n"
                    + "/file · Browse, preview and share files\n"
                    + "/ytdownload · Download an MP4 or MP3\n"
                    + "/binup and /memes · Browse and share\n"
                    + "* · Save, read and search synced notes\n"
                    + "/games · Native games\n"
                    + "/config · Appearance and controls\n"
                    + "/updates · Check for a newer version";
        }
        new AlertDialog.Builder(this).setTitle(title).setMessage(body)
                .setPositiveButton("Close", null).show();
    }

    private void pickConfig(boolean export) {
        Intent picker = new Intent(export ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT)
                .setType("application/json").addCategory(Intent.CATEGORY_OPENABLE);
        if (export) picker.putExtra(Intent.EXTRA_TITLE, "kalwer-config.json");
        startActivityForResult(picker, export ? EXPORT_CONFIG : IMPORT_CONFIG);
    }

    private void pickGamePack(boolean kar) {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
        if (kar) picker.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        startActivityForResult(picker, kar ? IMPORT_KAR : IMPORT_WAD);
    }

    private void openFiles(boolean pick) { openFiles(pick, ""); }

    private void openFiles(boolean pick, String filter){
        if(filePopup!=null){filePopup.show();return;}
        query.clearFocus();query.removeCallbacks(showIme);((InputMethodManager)getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(query.getWindowToken(),0);root.setVisibility(View.INVISIBLE);
        filePopup=new FilePopup(this,prefs,popupSnapshot,()->{filePopup=null;root.setVisibility(View.VISIBLE);showKeyboard();});
        if(pick)filePopup.open(filter);else filePopup.show();
    }
    private void categoryResults(String q){
        String[] parts=q.substring(1).split("\\s+",2);String name=parts[0].toLowerCase(java.util.Locale.ROOT);String filter=parts.length>1?parts[1]:"";
        java.util.List<String> names=AppGroups.names(prefs);java.util.Set<String> ids=name.equals("favourites")?favourites:AppGroups.members(prefs,name);
        if(name.equals("favourites") || names.contains(name))for(App app:apps){if(ids.contains(app.id) && SearchLogic.scoreNormalized(app.nameKey,app.packageKey,new SearchLogic.Query(filter))>=0)results.add(new Result(app.title,"&"+name,"",()->launch(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(app.component)),app));}
        else {if("favourites".startsWith(name))results.add(new Result("&favourites","Pinned apps","★",()->setQuery("&favourites "),null));for(String item:names)if(item.startsWith(name))results.add(new Result("&"+item,"App group","",()->setQuery("&"+item+" "),null));}
        results.add(new Result("Manage app groups","Choose apps for each group","",()->AppGroups.manage(this,prefs,apps,this::refreshResults),null));
    }
    private void addGoogle(String q) {
        String term = SearchLogic.googleQuery(q);
        results.add(new Result("Search Google", term, "?", () -> launch(new Intent(Intent.ACTION_VIEW,
                Uri.parse("https://www.google.com/search").buildUpon().appendQueryParameter("q", term).build())), null));
    }

    private void submit() {
        if(gamePopup!=null || filePopup!=null)return;
        String q = query.getText().toString().trim();
        if (!catalogReady && !q.startsWith("?") && !q.startsWith(">") && !q.startsWith("/") && !q.startsWith("+") && !q.startsWith("&") && !q.startsWith(":") && !q.startsWith("*")
                && SearchLogic.calculate(q) == null) {
            pendingSubmit = query.getText().toString();
            status.setText(R.string.apps_waiting);
            loadApps();
            return;
        }
        if (!results.isEmpty()) activate(selected);
    }

    private void activate(int position) {
        if (position < 0 || position >= results.size()) return;
        selected = position;
        results.get(position).action.run();
    }

    void launch(Intent intent) {
        try { startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));if(Intent.ACTION_MAIN.equals(intent.getAction()))addPassive(2); finish(); }
        catch (ActivityNotFoundException | SecurityException e) {
            Toast.makeText(this, "No available app can open this action", Toast.LENGTH_LONG).show();
        }
    }

    private void copy(String text) {
        ((ClipboardManager) getSystemService(CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("Kalwer", text));
        if (Build.VERSION.SDK_INT < 33) Toast.makeText(this, "Copied", Toast.LENGTH_SHORT).show();
    }

    private void toggleFavourite(int position) {
        if (position < 0 || position >= results.size()) return;
        App app = results.get(position).app;
        if (app == null) return;
        if (!favourites.remove(app.id())) favourites.add(app.id());
        prefs.edit().putStringSet("favourites", new HashSet<>(favourites)).apply();
        refreshResults();
        for (int i = 0; i < results.size(); i++) if (results.get(i).app == app) { selected = i; break; }
        adapter.notifyDataSetChanged();
        list.smoothScrollToPosition(selected);
    }

    private void actions(String q) {
        String[] parts = q.split("\\s+", 2);
        String command = SearchLogic.normalize(parts[0]);
        String argument = parts.length > 1 ? parts[1].trim() : "";
        if (!argument.isEmpty()) {
            switch (command) {
                case "share":
                    results.add(new Result("Share text", argument, "↗", () -> launch(Intent.createChooser(
                            new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, argument), "Share with")), null)); return;
                case "copy":
                    results.add(new Result("Copy text", argument, "=", () -> copy(argument), null)); return;
                case "maps":
                    results.add(new Result("Find on map", argument, "↗", () -> launch(new Intent(Intent.ACTION_VIEW,
                            Uri.parse("geo:0,0?q=" + Uri.encode(argument)))), null)); return;
                case "dial":
                    if (argument.matches("[+0-9 ()#*.-]+")) {
                        results.add(new Result("Open dialer", argument + " · review before calling", "↗", () -> launch(
                                new Intent(Intent.ACTION_DIAL, Uri.fromParts("tel", argument, null))), null));
                    } else actionHelp("Enter a phone number", "> dial +48 123 456 789", "> dial ");
                    return;
                case "timer":
                    int seconds = SearchLogic.timerSeconds(argument);
                    if (seconds > 0) results.add(new Result("Set timer", argument + " · open Clock to confirm", "◷", () -> launch(
                            new Intent(AlarmClock.ACTION_SET_TIMER).putExtra(AlarmClock.EXTRA_LENGTH, seconds)
                                    .putExtra(AlarmClock.EXTRA_SKIP_UI, false).putExtra(AlarmClock.EXTRA_MESSAGE, "Kalwer")), null));
                    else actionHelp("Use minutes or h/m/s", "> timer 5m · > timer 1h30m (up to 24h)", "> timer ");
                    return;
            }
        }
        staticAction(q, "Settings", "Phone settings", "settings", Settings.ACTION_SETTINGS);
        staticAction(q, "Wi-Fi", "Open Wi-Fi settings", "wifi wireless internet", Settings.ACTION_WIFI_SETTINGS);
        staticAction(q, "Bluetooth", "Open Bluetooth settings", "bluetooth devices", Settings.ACTION_BLUETOOTH_SETTINGS);
        staticAction(q, "Sound", "Volume and sound settings", "sound volume", Settings.ACTION_SOUND_SETTINGS);
        staticAction(q, "Display", "Brightness and screen settings", "display brightness", Settings.ACTION_DISPLAY_SETTINGS);
        staticAction(q, "Battery", "Battery saver settings", "battery power", Settings.ACTION_BATTERY_SAVER_SETTINGS);
        staticAction(q, "Camera", "Open camera", "camera photo", MediaStore.INTENT_ACTION_STILL_IMAGE_CAMERA);
        staticAction(q, "Alarm", "Create an alarm in Clock", "alarm clock", AlarmClock.ACTION_SET_ALARM);
        if (SearchLogic.score("Timer", "timer clock", q) >= 0) actionHelp("Timer", "Try > timer 5m", "> timer ");
        if (SearchLogic.score("Dial", "dial call phone", q) >= 0) results.add(new Result("Dial", "Open dialer · or > dial NUMBER", "↗", () -> launch(new Intent(Intent.ACTION_DIAL)), null));
        if (SearchLogic.score("Maps", "maps navigation", q) >= 0) actionHelp("Maps", "Try > maps coffee near me", "> maps ");
        if (SearchLogic.score("Share", "share send text", q) >= 0) actionHelp("Share text", "Try > share hello", "> share ");
        if (SearchLogic.score("Copy", "copy clipboard", q) >= 0) actionHelp("Copy text", "Try > copy hello", "> copy ");
        if (results.isEmpty()) addGoogle("> " + q);
    }

    private void staticAction(String q, String name, String detail, String keywords, String action) {
        if (SearchLogic.score(name, keywords, q) >= 0) results.add(new Result(name, detail, "↗", () -> launch(new Intent(action)), null));
    }

    private void actionHelp(String title, String detail, String prefix) {
        results.add(new Result(title, detail, ">", () -> setQuery(prefix), null));
    }

    private void settings() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(12), dp(24), dp(12));
        final AlertDialog[] dialog={null};
        addChoice(box,"Kalwer backdrop dither",Appearance.MODES,Appearance.mode,index->{Appearance.mode=index;prefs.edit().putInt("dither",index).apply();root.refresh();adapter.notifyDataSetChanged();});
        addChoice(box,"Popup backdrop dither",Appearance.MODES,Appearance.popupMode,index->{Appearance.popupMode=index;prefs.edit().putInt("popup_dither",index).apply();});
        addCheck(box,"Keep popup halftone with the selected dither",Appearance.popupHalftone,value->{Appearance.popupHalftone=value;prefs.edit().putBoolean("popup_keep_halftone",value).apply();});
        addCheck(box,"Black-and-white backdrop (Threshold is always B/W)",Appearance.bw,value->{Appearance.bw=value;prefs.edit().putBoolean("backdrop_bw",value).apply();});
        addCheck(box,"Keep Kalwer halftone with the selected dither",Appearance.keepHalftone,value->{Appearance.keepHalftone=value;prefs.edit().putBoolean("keep_halftone",value).apply();root.refresh();});
        addCheck(box, "Automatic updates", prefs.getBoolean("automatic_updates", true),
                value -> prefs.edit().putBoolean("automatic_updates", value).apply());
        addChoice(box,"Color theme",Appearance.THEMES,Appearance.theme,index->{Appearance.theme=index;prefs.edit().putInt("theme",index).apply();applyPalette();root.refresh();adapter.notifyDataSetChanged();});
        addChoice(box,"Dither pixel size",new String[]{"1","2","3","4","5","6","7","8"},Appearance.scale-1,index->{Appearance.scale=index+1;prefs.edit().putInt("dither_scale",index+1).apply();});
        box.addView(button("REFRESH BACKDROP","Take a new backdrop snapshot",()->{if(dialog[0]!=null)dialog[0].dismiss();requestBackdrop();}));
        box.addView(text("Dither modes use one screen snapshot with Android consent. Halftone needs no capture.",12,MUTED));
        box.addView(button("EXPORT CONFIG","Export appearance config",()->pickConfig(true)));
        box.addView(button("IMPORT CONFIG","Import appearance config",()->pickConfig(false)));
        TextView opacity = text("", 14, TEXT);
        box.addView(opacity);
        SeekBar alpha = new SeekBar(this);
        alpha.setMax(65);
        alpha.setProgress(prefs.getInt("opacity", 72) - 30);
        opacity.setText(getString(R.string.opacity_label, alpha.getProgress() + 30));
        alpha.setContentDescription("Background opacity");
        alpha.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                int value = progress + 30;
                opacity.setText(getString(R.string.opacity_label, value));
                root.setOpacity(value);
                prefs.edit().putInt("opacity", value).apply();
            }
            public void onStartTrackingTouch(SeekBar bar) {}
            public void onStopTrackingTouch(SeekBar bar) {}
        });
        box.addView(alpha, new LinearLayout.LayoutParams(-1, dp(48)));
        TextView retention = text("", 14, TEXT);
        box.addView(retention);
        SeekBar memory = new SeekBar(this);
        memory.setMax(30);
        memory.setProgress(prefs.getInt("retention_ms", 3000) / 1000);
        retention.setText(getString(R.string.retention_label, memory.getProgress()));
        memory.setContentDescription("Query retention in seconds");
        memory.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar bar, int value, boolean fromUser) {
                retention.setText(getString(R.string.retention_label, value));
                prefs.edit().putInt("retention_ms", value * 1000).apply();
            }
            public void onStartTrackingTouch(SeekBar bar) {}
            public void onStopTrackingTouch(SeekBar bar) {}
        });
        box.addView(memory, new LinearLayout.LayoutParams(-1, dp(48)));
        TextView help = text("Side button: choose Kalwer in your phone’s Open app binding.\n\n"
                + "Type to find apps. Hold an app or tap its star to pin it.\n"
                + "? forces Google; no matches also search Google on Enter.\n"
                + "> opens phone actions. Arithmetic works locally.\n"
                + "Back or × closes Kalwer.", 13, MUTED);
        help.setPadding(0, dp(16), 0, dp(12));
        box.addView(help);
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.addView(box);
        dialog[0]=new AlertDialog.Builder(this).setTitle("Kalwer settings").setView(scroll).setPositiveButton("Done",(d,which)->{
            String value=query.getText().toString();buildUi();query.setText(value);refreshResults();if(Appearance.mode>0 || Appearance.popupMode>0)requestBackdrop();
        }).create();dialog[0].show();
        android.graphics.drawable.Drawable popupFill=new HalftoneDrawable(0xe600130b,GREEN,getResources().getDisplayMetrics().density,12,true);
        if(Appearance.popupMode>0 && popupSnapshot!=null)popupFill=new android.graphics.drawable.LayerDrawable(new android.graphics.drawable.Drawable[]{new android.graphics.drawable.BitmapDrawable(getResources(),popupSnapshot),popupFill});
        if(dialog[0].getWindow()!=null)dialog[0].getWindow().setBackgroundDrawable(popupFill);
    }

    private void addCheck(LinearLayout box,String title,boolean checked,java.util.function.Consumer<Boolean> changed){
        android.widget.CheckBox check=new android.widget.CheckBox(this);check.setText(title);check.setTextColor(TEXT);check.setChecked(checked);check.setOnCheckedChangeListener((button,value)->changed.accept(value));box.addView(check);
    }
    private void addChoice(LinearLayout box,String title,String[] choices,int selected,java.util.function.IntConsumer choose){
        box.addView(text(title,14,TEXT));android.widget.Spinner control=new android.widget.Spinner(this);
        control.setAdapter(new android.widget.ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,choices));control.setSelection(selected);box.addView(control);
        control.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener(){public void onNothingSelected(android.widget.AdapterView<?> p){}public void onItemSelected(android.widget.AdapterView<?> p,View v,int i,long id){choose.accept(i);}});
    }
    private void applyPalette(){TEXT=0xff000000|Appearance.TEXT[Appearance.theme];GREEN=0xff000000|Appearance.ACCENT[Appearance.theme];MUTED=Appearance.theme == Appearance.SIGNAL_GEOMETRY ? SignalDrawable.MUTED : Appearance.tint(0xff92b89f);}
    private void requestBackdrop(){
        if((Appearance.mode==0 && Appearance.popupMode==0) || capturing || gamePopup!=null)return;
        capturing=true;query.removeCallbacks(showIme);
        ((InputMethodManager)getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(query.getWindowToken(),0);
        android.media.projection.MediaProjectionManager manager=getSystemService(android.media.projection.MediaProjectionManager.class);
        Intent intent=Build.VERSION.SDK_INT>=34?manager.createScreenCaptureIntent(android.media.projection.MediaProjectionConfig.createConfigForDefaultDisplay()):manager.createScreenCaptureIntent();
        startActivityForResult(intent,CAPTURE);
    }
    @Override protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request==ServicePopup.PICK||request==ServicePopup.KEY||request==VideoDownloadPane.SAVE){if(servicePopup!=null)servicePopup.result(request,result,data);return;}
        if(request==FilePopup.PICK_FILE || request==FilePopup.PICK_FOLDER){if(filePopup==null)openFiles(false);filePopup.result(request,result,data);return;}
        if (request == IMPORT_WAD || request == IMPORT_KAR) {
            if (result == RESULT_OK && data != null) {
                boolean kar = request == IMPORT_KAR;
                new Thread(() -> {
                    String message = GamePackImport.run(this, data, kar);
                    runOnUiThread(() -> {
                        if (!isDestroyed() && !isFinishing()) {
                            if (gamePopup == null) showLauncherNotice(message);
                            else Toast.makeText(this, message, Toast.LENGTH_LONG).show();
                        }
                    });
                }, "kalwer-game-import").start();
            }
            return;
        }
        if(request==CAPTURE){
            if(result!=RESULT_OK || data==null){capturing=false;showKeyboard();return;}
            getWindow().getDecorView().setAlpha(0);BackdropCaptureService.receiver=new java.lang.ref.WeakReference<>(backdropReceiver);
            root.postDelayed(()->{
                if(isFinishing() || isDestroyed()){capturing=false;return;}
                android.util.DisplayMetrics metrics=getResources().getDisplayMetrics();
                Intent service=new Intent(this,BackdropCaptureService.class).putExtra("consent",data).putExtra("width",Math.max(1,metrics.widthPixels)).putExtra("height",Math.max(1,metrics.heightPixels));
                try{startForegroundService(service);}catch(RuntimeException e){backdropReceiver.captured(null);}
            },600);return;
        }
        if (request != EXPORT_CONFIG && request != IMPORT_CONFIG) return;
        if(result!=RESULT_OK || data==null || data.getData()==null)return;
        try {
            if(request==EXPORT_CONFIG){try(java.io.OutputStream out=getContentResolver().openOutputStream(data.getData())){if(out==null)throw new java.io.IOException();out.write(Appearance.export(prefs).getBytes(java.nio.charset.StandardCharsets.UTF_8));}}
            if(request==IMPORT_CONFIG){try(java.io.InputStream in=getContentResolver().openInputStream(data.getData())){
                if(in==null)throw new java.io.IOException();java.io.ByteArrayOutputStream out=new java.io.ByteArrayOutputStream();byte[] bytes=new byte[1024];int count;
                while((count=in.read(bytes))!=-1){out.write(bytes,0,count);if(out.size()>8192)throw new java.io.IOException("Config is too large");}
                Appearance.importConfig(prefs,out.toString("UTF-8"));applyPalette();String value=query.getText().toString();buildUi();query.setText(value);refreshResults();
            }}
            Toast.makeText(this,request==EXPORT_CONFIG?"Config exported":"Config imported",Toast.LENGTH_SHORT).show();
        }catch(Exception e){Toast.makeText(this,"Could not read or write that config",Toast.LENGTH_LONG).show();}
    }
    @Override protected void onDestroy(){
        closeLauncherNotice();
        if(servicePopup!=null){servicePopup.setOnDismissListener(null);servicePopup.dismiss();servicePopup=null;}
        if(filePopup!=null){filePopup.setOnDismissListener(null);filePopup.dismiss();filePopup=null;}
        if(gamePopup!=null){gamePopup.dismiss();gamePopup=null;}
        query.removeCallbacks(showIme);if(capturing){BackdropCaptureService.receiver.clear();stopService(new Intent(this,BackdropCaptureService.class));}super.onDestroy();
    }

    private final class ResultAdapter extends BaseAdapter {
        public int getCount() { return results.size(); }
        public Object getItem(int position) { return results.get(position); }
        public long getItemId(int position) { return position; }
        public View getView(int position, View convertView, ViewGroup parent) {
            Result result = results.get(position);
            Row holder;
            if (convertView == null) holder = new Row();
            else holder = (Row) convertView.getTag();
            boolean sameResult = holder.bound == result;
            holder.bound = result;
            holder.position = position;
            holder.title.setText(result.title);
            holder.detail.setText(result.detail);
            boolean app = result.app != null;
            holder.icon.setVisibility(app ? View.VISIBLE : View.GONE);
            holder.symbol.setVisibility(app ? View.GONE : View.VISIBLE);
            holder.star.setVisibility(app ? View.VISIBLE : View.GONE);
            if (app) {
                catalog.icon(result.app, holder.icon);
                boolean pinned = favourites.contains(result.app.id);
                holder.star.setText(pinned ? "★" : "☆");
                holder.star.setContentDescription((pinned ? "Unpin " : "Pin ") + result.title);
            } else {
                holder.icon.setTag(null); holder.icon.setImageDrawable(null);
                holder.symbol.setText(result.symbol);
            }
            boolean active = position == selected;
            if (!sameResult || holder.active == null || holder.active != active) {
                if (sameResult && android.animation.ValueAnimator.areAnimatorsEnabled()) {
                    Drawable from = active ? holder.normalBackground : holder.selectedBackground;
                    Drawable to = active ? holder.selectedBackground : holder.normalBackground;
                    android.graphics.drawable.TransitionDrawable transition =
                            new android.graphics.drawable.TransitionDrawable(new Drawable[]{from, to});
                    transition.setCrossFadeEnabled(true);
                    holder.row.setBackground(transition);
                    transition.startTransition(140);
                } else {
                    holder.row.setBackground(active ? holder.selectedBackground : holder.normalBackground);
                }
                holder.active = active;
            }
            return holder.row;
        }
    }

    private final class Row {
        final LinearLayout row = new LinearLayout(MainActivity.this);
        final ImageView icon = new ImageView(MainActivity.this);
        final TextView symbol = text("", 26, GREEN), title = text("", 17, TEXT), detail = text("", 11, MUTED);
        final TextView star;
        final Drawable selectedBackground, normalBackground;
        Boolean active;
        Result bound;
        int position;
        Row() {
            boolean signal = Appearance.theme == Appearance.SIGNAL_GEOMETRY;
            float density = getResources().getDisplayMetrics().density;
            selectedBackground = Appearance.theme == Appearance.DITHER_PRESS
                ? new PressDrawable(SignalDrawable.Surface.SELECTED_ROW, getResources().getDisplayMetrics().density)
                : signal ? new SignalDrawable(SignalDrawable.Surface.SELECTED_ROW, density)
                    : panel(0xee123e28, 0xbb79d394).anchor(row);
            normalBackground = Appearance.theme == Appearance.DITHER_PRESS
                ? new PressDrawable(SignalDrawable.Surface.ROW, getResources().getDisplayMetrics().density)
                : signal ? new SignalDrawable(SignalDrawable.Surface.ROW, density)
                    : panel(0xac0d2016, 0x284ead78).anchor(row);
            row.setTag(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(12), dp(8), dp(4), dp(8));
            row.setMinimumHeight(dp(70));
            FrameLayout leading = new FrameLayout(MainActivity.this);
            icon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            icon.setScaleType(ImageView.ScaleType.FIT_CENTER);
            leading.addView(icon, new FrameLayout.LayoutParams(-1, -1));
            symbol.setGravity(Gravity.CENTER);
            leading.addView(symbol, new FrameLayout.LayoutParams(-1, -1));
            row.addView(leading, new LinearLayout.LayoutParams(dp(40), dp(40)));
            LinearLayout labels = new LinearLayout(MainActivity.this);
            labels.setOrientation(LinearLayout.VERTICAL);
            labels.setPadding(dp(12), 0, dp(4), 0);
            title.setTypeface(Typeface.create(signal ? "sans-serif" : "sans-serif-medium",
                    signal ? Typeface.BOLD : Typeface.NORMAL));
            title.setMaxLines(2);
            title.setEllipsize(android.text.TextUtils.TruncateAt.END);
            labels.addView(title);
            detail.setMaxLines(1);
            detail.setEllipsize(android.text.TextUtils.TruncateAt.END);
            detail.setPadding(0, dp(3), 0, 0);
            labels.addView(detail);
            row.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
            star = button("☆", "Pin app", () -> toggleFavourite(position));
            star.setFocusable(false);
            row.addView(star, new LinearLayout.LayoutParams(dp(48), dp(48)));
        }
    }

    private int dp(float value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private TextView text(String value, float size, int color) {
        TextView view = new TextView(this);
        view.setText(value); view.setTextSize(size); view.setTextColor(color);
        view.setTypeface(Typeface.MONOSPACE); view.setGravity(Gravity.CENTER_VERTICAL);
        return view;
    }
    private TextView button(String label, String description, Runnable action) {
        boolean signal = Appearance.theme == Appearance.SIGNAL_GEOMETRY;
        TextView view = text(label, label.length() > 2 ? 12 : 23, signal ? Appearance.SIGNAL_CREAM : GREEN);
        view.setGravity(Gravity.CENTER); view.setContentDescription(description);
        Drawable face = Appearance.theme == Appearance.DITHER_PRESS
                ? new PressDrawable(SignalDrawable.Surface.BUTTON, getResources().getDisplayMetrics().density)
                : signal ? new SignalDrawable(SignalDrawable.Surface.BUTTON,
                getResources().getDisplayMetrics().density) : null;
        view.setBackground(new RippleDrawable(ColorStateList.valueOf(signal ? 0x44ef5148 : 0x4479d394),
                face, panel(Color.WHITE, Color.TRANSPARENT)));
        view.setOnClickListener(v -> action.run()); view.setFocusable(true);
        return view;
    }
    private HalftoneDrawable panel(int fill, int stroke) {
        return new HalftoneDrawable(fill, stroke, getResources().getDisplayMetrics().density, 14);
    }
}
