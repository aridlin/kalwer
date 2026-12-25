package pl.aridlin.kalwer;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.net.Uri;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.util.*;
import java.util.concurrent.*;
import org.json.*;

final class ServicePopup extends Dialog {
  static final int PICK = 912, KEY = 913;
  final Activity activity;
  final boolean memes;
  final android.content.SharedPreferences prefs;
  final LinearLayout root, body, actions;
  final TextView status;
  final EditText search;
  final GridView grid;
  final Spinner category;
  final ArrayList<JSONObject> items = new ArrayList<>();
  final ArrayList<ServiceApi.Local> pending = new ArrayList<>();
  final ExecutorService io = Executors.newSingleThreadExecutor();
  static final ExecutorService memeCopies = Executors.newSingleThreadExecutor();
  final ThreadPoolExecutor images = new ThreadPoolExecutor(
      2, 2, 0, TimeUnit.SECONDS, new ArrayBlockingQueue<>(24),
      new ThreadPoolExecutor.DiscardOldestPolicy());
  final android.util.LruCache<String, Bitmap> cache =
      new android.util.LruCache<>(8 * 1024 * 1024) {
        protected int sizeOf(String k, Bitmap b) {
          return b.getAllocationByteCount();
        }
      };
  final Handler main = new Handler(Looper.getMainLooper());
  final ServiceApi api;
  final BaseAdapter adapter = new BaseAdapter() {
    public int getCount() { return items.size(); }
    public Object getItem(int p) { return items.get(p); }
    public long getItemId(int p) { return p; }
    public View getView(int p, View old, ViewGroup parent) {
      LinearLayout row = old instanceof LinearLayout
                             ? (LinearLayout)old
                             : new LinearLayout(activity);
      if (row.getChildCount() == 0) {
        row.setOrientation(LinearLayout.VERTICAL);
        ImageView image = new ImageView(activity);
        image.setScaleType(ImageView.ScaleType.FIT_CENTER);
        row.addView(image, new LinearLayout.LayoutParams(-1, dp(88)));
        TextView label = text("", 11);
        label.setMaxLines(2);
        row.addView(label, new LinearLayout.LayoutParams(-1, dp(38)));
      }
      JSONObject item = items.get(p);
      ImageView image = (ImageView)row.getChildAt(0);
      ((TextView)row.getChildAt(1)).setText(item.optString("name"));
      boolean video = memes && "video".equals(item.optString("kind"));
      String thumb = item.optString(video ? "url" : "thumbnail");
      if (!memes && item.optString("mime").startsWith("image/") &&
          item.optLong("size") < 8 * 1024 * 1024)
        thumb = item.optString("url");
      image.setTag(thumb);
      image.setImageResource(video ? android.R.drawable.ic_media_play
                                   : android.R.drawable.ic_menu_gallery);
      if (!thumb.isEmpty()) {
        Bitmap bitmap = cache.get(thumb);
        if (bitmap != null)
          image.setImageBitmap(bitmap);
        else
          thumbnail(thumb, image, video);
      }
      return row;
    }
  };
  boolean disposed, busy, preview, settingCategories;
  Future<?> listing;
  boolean reloadGallery;
  int generation, next = 0;
  VideoView video;
  android.graphics.drawable.AnimatedImageDrawable animation;
  LinearLayout form;
  VideoDownloadPane downloader;
  final Runnable debounced = () -> load(false);
  ServicePopup(Activity a, android.content.SharedPreferences p, boolean meme,
               Bitmap snapshot, Runnable closed) {
    this(a, p, meme, snapshot, closed, new ServiceApi());
  }
  ServicePopup(Activity a, android.content.SharedPreferences p, boolean meme,
               Bitmap snapshot, Runnable closed, ServiceApi service) {
    super(a);
    api = service;
    activity = a;
    prefs = p;
    memes = meme;
    getWindow().setBackgroundDrawableResource(android.R.color.transparent);
    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
    getWindow().setSoftInputMode(
        WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN |
        WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
    root = new LinearLayout(a);
    root.setOrientation(LinearLayout.VERTICAL);
    root.setPadding(dp(10), dp(8), dp(10), dp(8));
    android.graphics.drawable.Drawable fill =
        new HalftoneDrawable(
            (prefs.getInt("opacity", 72) * 255 / 100 << 24) | 0x00130b,
            0xff000000 | Appearance.ACCENT[Appearance.theme],
            activity.getResources().getDisplayMetrics().density, 6, true)
            .anchor(root);
    root.setBackground(new android.graphics.drawable.Drawable() {
      final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
      final Bitmap press = memes ? ditherPress() : null;
      final Paint pressPaint = new Paint();
      final int[] at = new int[2];
      public void draw(Canvas c) {
        if (press != null) {
          c.drawBitmap(press, null, getBounds(), pressPaint);
          return;
        }
        if (Appearance.popupMode > 0 && snapshot != null &&
            !snapshot.isRecycled()) {
          root.getLocationOnScreen(at);
          c.save();
          c.translate(-at[0], -at[1]);
          paint.setAlpha(150);
          c.drawBitmap(
              snapshot, null,
              new Rect(
                  0, 0, activity.getResources().getDisplayMetrics().widthPixels,
                  activity.getResources().getDisplayMetrics().heightPixels),
              paint);
          c.restore();
        }
        fill.setBounds(getBounds());
        fill.draw(c);
      }
      public void setAlpha(int value) { fill.setAlpha(value); }
      public void setColorFilter(ColorFilter value) {
        fill.setColorFilter(value);
      }
      public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    });
    LinearLayout bar = new LinearLayout(a);
    TextView title = text(memes ? "Memes" : "Binup", 16);
    bar.addView(title, new LinearLayout.LayoutParams(0, dp(48), 1));
    bar.addView(button("↻", () -> load(false)));
    bar.addView(button("×", () -> {
      if (preview)
        gallery();
      else
        dismiss();
    }));
    root.addView(bar);
    actions = new LinearLayout(a);
    actions.addView(button("Upload", this::pick));
    if (!memes)
      actions.addView(button("Clipboard", this::pasteClipboard));
    actions.addView(button("Text", this::textForm));
    if (memes)
      actions.addView(button("Key", this::keyForm));
    root.addView(actions);
    search = new EditText(a);
    search.setSingleLine(true);
    search.setTextColor(color());
    search.setHintTextColor(0xff92b89f);
    search.setHint("Search…");
    root.addView(search, new LinearLayout.LayoutParams(-1, dp(48)));
    search.addTextChangedListener(new android.text.TextWatcher() {
      public void beforeTextChanged(CharSequence s, int x, int y, int z) {}
      public void onTextChanged(CharSequence s, int x, int y, int z) {
        main.removeCallbacks(debounced);
        main.postDelayed(debounced, 300);
      }
      public void afterTextChanged(android.text.Editable e) {}
    });
    category = new Spinner(a);
    category.setAdapter(new ArrayAdapter<String>(
        a, android.R.layout.simple_spinner_dropdown_item,
        new String[] {"all"}));
    if (memes)
      root.addView(category);
    category.setOnItemSelectedListener(
        new AdapterView.OnItemSelectedListener() {
          public void onNothingSelected(AdapterView<?> p) {}
          public void onItemSelected(AdapterView<?> p, View v, int i, long id) {
            if (!settingCategories)
              load(false);
          }
        });
    body = new LinearLayout(a);
    body.setOrientation(LinearLayout.VERTICAL);
    root.addView(body, new LinearLayout.LayoutParams(-1, 0, 1));
    grid = new GridView(a);
    grid.setNumColumns(GridView.AUTO_FIT);
    grid.setColumnWidth(dp(110));
    grid.setStretchMode(GridView.STRETCH_COLUMN_WIDTH);
    grid.setAdapter(adapter);
    grid.setOnItemClickListener((p0, v, i, id) -> open(items.get(i)));
    grid.setOnScrollListener(new AbsListView.OnScrollListener() {
      public void onScrollStateChanged(AbsListView v, int state) {}
      public void onScroll(AbsListView v, int first, int count, int total) {
        if (total > 0 && first + count >= total - 3 && next >= 0 && !busy &&
            memes)
          load(true);
      }
    });
    body.addView(grid, new LinearLayout.LayoutParams(-1, -1));
    status = text("", 12);
    root.addView(status);
    setContentView(root);
    setOnDismissListener(d -> closed.run());
    setOnKeyListener((d, key, event) -> {
      if (key == KeyEvent.KEYCODE_BACK && preview &&
          event.getAction() == KeyEvent.ACTION_UP) {
        gallery();
        return true;
      }
      return false;
    });
  }
  int dp(int n) {
    return Math.round(n * activity.getResources().getDisplayMetrics().density);
  }
  private Bitmap ditherPress() {
    // Rising row and backdrop bands adapted from Signal Geometry's Dither Press.
    int[] stripeOrder = {0, 4, 2, 6, 1, 5, 3, 7};
    int width = 240, height = 256;
    int[] pixels = new int[width * height];
    for (int y = 0; y < height; y++) {
      double v = (double) y / height;
      for (int x = 0; x < width; x++) {
        double u = (double) x / width;
        double cut = u - .48 * v;
        double tone = .05 + .26 * u + .14 * v;
        if (cut > .44 && cut < .72)
          tone = .48 + .32 * (cut - .44) / .28;
        if (u + .60 * v > 1.12)
          tone = .78 - .29 * v;
        int density = (int) Math.round(8 * tone);
        pixels[y * width + x] = stripeOrder[(x + y) % 8] < density
                                   ? 0xff195b36 : 0xff031a10;
      }
    }
    return Bitmap.createBitmap(pixels, width, height, Bitmap.Config.ARGB_8888);
  }
  int color() { return 0xff000000 | Appearance.ACCENT[Appearance.theme]; }
  TextView text(String s, int size) {
    TextView v = new TextView(activity);
    v.setText(s);
    v.setTextSize(size);
    v.setTextColor(color());
    v.setTypeface(Typeface.MONOSPACE);
    return v;
  }
  Button button(String s, Runnable run) {
    Button b = new Button(activity);
    b.setText(s);
    b.setTextColor(color());
    b.setAllCaps(false);
    android.graphics.drawable.GradientDrawable fill =
        new android.graphics.drawable.GradientDrawable();
    fill.setColor(0xcc081a18);
    fill.setCornerRadius(dp(6));
    fill.setStroke(dp(1), 0x668ce9b3);
    b.setBackground(new android.graphics.drawable.RippleDrawable(
        android.content.res.ColorStateList.valueOf(0x448ce9b3), fill, null));
    b.setPadding(dp(12), dp(8), dp(12), dp(8));
    b.setMinimumHeight(dp(44));

    b.setMinWidth(0);
    b.setMinimumWidth(0);
    b.setOnClickListener(v -> {
      b.animate().alpha(.65f).setDuration(70).withEndAction(
          () -> b.animate().alpha(1).setDuration(120));
      run.run();
    });
    return b;
  }
  @Override
  public void show() {
    boolean entering = !isShowing();
    super.show();
    getWindow().setGravity(Gravity.TOP | Gravity.END);
    getWindow().setLayout(
        Math.min(dp(440),
                 activity.getResources().getDisplayMetrics().widthPixels -
                     dp(20)),
        Math.min(dp(620),
                 activity.getResources().getDisplayMetrics().heightPixels -
                     dp(48)));
    root.setFocusableInTouchMode(true);
    root.requestFocus();
    if (entering) LauncherMotion.enter(getWindow().getDecorView(), 14, 8, .988f, 0, 220);
  }
  void start() {
    show();
    load(false);
  }
  interface Job {
    Object run() throws Exception;
  }
  interface Done {
    void run(Object value) throws Exception;
  }
  Future<?> task(Job job, Done done) {
    if (busy || disposed)
      return null;
    int token = generation;
    busy = true;
    status.setText("Loading…");
    return io.submit(() -> {
      Object result = null;
      Exception error = null;
      try {
        result = job.run();
      } catch (Exception e) {
        error = e;
      }
      Object value = result;
      Exception failure = error;
      main.post(() -> {
        if (disposed || generation != token)
          return;
        listing = null;
        busy = false;
        if (failure != null) {
          status.setText(failure.getMessage() == null
                             ? "Request failed. Try again."
                             : failure.getMessage());
          return;
        }
        try {
          status.setText("");
          done.run(value);
        } catch (Exception e) {
          status.setText("Could not display this item.");
        }
      });
    });
  }
  void load(boolean more) {
    if (busy || disposed || preview)
      return;
    String q = search.getText().toString(),
           cat = String.valueOf(category.getSelectedItem());
    int offset = more ? next : 0;
    if (!more) {
      generation++;
      items.clear();
      adapter.notifyDataSetChanged();
      next = -1;
    }
    reloadGallery = false;
    listing = task(() -> memes ? api.memes(q, cat, offset) : api.bin(), value -> {
      JSONArray rows;
      if (memes) {
        JSONObject page = (JSONObject)value;
        rows = page.getJSONArray("items");
        next = page.isNull("next") ? -1 : page.getInt("next");
        if (category.getAdapter().getCount() == 1) {
          settingCategories = true;
          ArrayList<String> cats = new ArrayList<>();
          cats.add("all");
          JSONArray cs = page.getJSONArray("categories");
          for (int i = 0; i < cs.length(); i++)
            cats.add(cs.getString(i));
          category.setAdapter(new ArrayAdapter<>(
              activity, android.R.layout.simple_spinner_dropdown_item, cats));
          category.post(() -> settingCategories = false);
        }
      } else {
        rows = (JSONArray)value;
        next = -1;
      }
      for (int i = 0; i < rows.length(); i++) {
        JSONObject row = rows.getJSONObject(i);
        if (memes || row.optString("name")
                         .toLowerCase(Locale.ROOT)
                         .contains(q.toLowerCase(Locale.ROOT)))
          items.add(row);
      }
      adapter.notifyDataSetChanged();
      status.setText(items.isEmpty() ? "No files." : "");
      if (!q.equals(search.getText().toString()) ||
          !cat.equals(String.valueOf(category.getSelectedItem())))
        main.post(() -> load(false));
    });
  }
  void thumbnail(String value, ImageView image, boolean video) {
    int token = generation;
    images.execute(() -> {
      try {
        String address = ServiceApi.media(value, memes);
        Bitmap bitmap;
        if (video) {
          var retriever = new android.media.MediaMetadataRetriever();
          try {
            retriever.setDataSource(address, Collections.emptyMap());
            if (Build.VERSION.SDK_INT >= 27)
              bitmap = retriever.getScaledFrameAtTime(
                  0, android.media.MediaMetadataRetriever.OPTION_CLOSEST_SYNC, 320, 180);
            else
              bitmap = retriever.getFrameAtTime(0);
          } finally {
            retriever.release();
          }
        } else {
          File file = new ServiceApi().download(activity, address,
                                                 "thumbnail.jpg", 8 * 1024 * 1024);
          BitmapFactory.Options size = new BitmapFactory.Options();
          size.inJustDecodeBounds = true;
          BitmapFactory.decodeFile(file.toString(), size);
          size.inSampleSize = 1;
          while (size.outWidth / size.inSampleSize > 320 ||
                 size.outHeight / size.inSampleSize > 320)
            size.inSampleSize *= 2;
          size.inJustDecodeBounds = false;
          bitmap = BitmapFactory.decodeFile(file.toString(), size);
        }
        if (bitmap == null)
          return;
        cache.put(value, bitmap);
        main.post(() -> {
          if (!disposed && token == generation && value.equals(image.getTag()))
            image.setImageBitmap(bitmap);
        });
      } catch (Exception ignored) {
      }
    });
  }
  void stopVideo() {
    if (android.os.Build.VERSION.SDK_INT >= 28 && animation != null) {
      animation.stop();
      animation = null;
    }
    if (video != null) {
      video.stopPlayback();
      video = null;
    }
  }
  void gallery() {
    stopVideo();
    pending.clear();
    preview = false;
    getWindow().setSoftInputMode(
        WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN |
        WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
    form = null;
    body.removeAllViews();
    body.addView(grid, new LinearLayout.LayoutParams(-1, -1));
    actions.setVisibility(View.VISIBLE);
    search.setVisibility(View.VISIBLE);
    category.setVisibility(memes ? View.VISIBLE : View.GONE);
    root.animate().alpha(1).setDuration(140);
    if (reloadGallery)
      load(false);
  }
  void open(JSONObject item) {
    if (busy)
      return;
    String url;
    try {
      url = ServiceApi.media(item.optString("url"), memes);
    } catch (IOException e) {
      status.setText(e.getMessage());
      return;
    }
    task(() -> api.download(activity, url, item.getString("name"),
                            memes ? 200L << 20 : 1L << 30,
                            memes ? -1 : item.optLong("size", -1)),
         value -> preview((File)value, item.optString("name"),
                          !memes && item.optBoolean(
                              "text", item.optString("mime").startsWith("text/")),
                          memes ? url : null, item.optString("id")));
  }
  void preview(File file, String name, boolean binText, String memeUrl, String memeId) {
    stopVideo();
    preview = true;
    body.removeAllViews();
    actions.setVisibility(View.GONE);
    search.setVisibility(View.GONE);
    category.setVisibility(View.GONE);
    Uri uri = SharedMediaProvider.uri(activity, file);
    String mime = activity.getContentResolver().getType(uri);
    TextView title = text(name, 13);
    body.addView(title);
    if (!binText && (mime.startsWith("video/") ||
                     name.toLowerCase(Locale.ROOT).endsWith(".gif"))) {
      if (mime.startsWith("video/")) {
        video = new VideoView(activity);
        video.setVideoURI(uri);
        MediaController controls = new MediaController(activity);
        controls.setAnchorView(video);
        video.setMediaController(controls);
        video.setOnPreparedListener(player -> {
          player.setLooping(true);
          video.seekTo(1);
        });
        body.addView(video, new LinearLayout.LayoutParams(-1, 0, 1));
      } else
        image(file);
    } else if (!binText && mime.startsWith("image/"))
      image(file);
    else {
      TextView content = text("", 13);
      ScrollView scroll = new ScrollView(activity);
      scroll.addView(content);
      body.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
      if (binText || mime.startsWith("text/") || name.endsWith(".txt")) {
        task(() -> {
          try (InputStream in = new FileInputStream(file)) {
            byte[] bytes = new byte[65536];
            int used = 0, n;
            while (used < bytes.length &&
                   (n = in.read(bytes, used, bytes.length - used)) != -1)
              used += n;
            return new String(bytes, 0, used,
                              java.nio.charset.StandardCharsets.UTF_8);
          }
        }, v -> content.setText((String)v));
      } else
        content.setText(mime);
    }
    LinearLayout buttons = new LinearLayout(activity);
    buttons.addView(button("Back", this::gallery));
    buttons.addView(button("Copy", () -> {
      if (memeUrl != null) {
        copy(ClipData.newPlainText(name, memeUrl));
        memeCopies.execute(() -> {
          try {
            new ServiceApi().countMemeCopy(memeId);
          } catch (Exception error) {
            main.post(() -> {
              if (!disposed && buttons.isAttachedToWindow())
                status.setText("Copied. Popularity could not be updated.");
            });
          }
        });
      } else if (binText) {
        task(() -> {
          // Keep the text comfortably below the Android Binder transaction limit.
          int limit = 256 * 1024;
          try (InputStream in = new FileInputStream(file)) {
            byte[] bytes = new byte[limit + 1];
            int used = 0, n;
            while (used < bytes.length &&
                   (n = in.read(bytes, used, bytes.length - used)) != -1)
              used += n;
            if (used > limit)
              throw new IOException("This text is too large to copy.");
            int offset = used >= 3 && bytes[0] == (byte)0xef &&
                                 bytes[1] == (byte)0xbb && bytes[2] == (byte)0xbf
                             ? 3
                             : 0;
            return new String(bytes, offset, used - offset,
                              java.nio.charset.StandardCharsets.UTF_8);
          }
        }, value -> {
          if (buttons.isAttachedToWindow())
            copy(ClipData.newPlainText(name, (String)value));
        });
      } else
        copy(ClipData.newUri(activity.getContentResolver(), name, uri));
    }));
    buttons.addView(button("Share", () -> {
      Intent send = new Intent(Intent.ACTION_SEND);
      if (memeUrl != null) {
        send.setType("text/plain").putExtra(Intent.EXTRA_TEXT, memeUrl);
      } else {
        send.setType(mime)
            .putExtra(Intent.EXTRA_STREAM, uri)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        send.setClipData(
            ClipData.newUri(activity.getContentResolver(), name, uri));
      }
      activity.startActivity(Intent.createChooser(send, "Share"));
    }));
    if (memeUrl != null && mime.startsWith("image/"))
      buttons.addView(button("Copy image", () ->
          copy(ClipData.newUri(activity.getContentResolver(), name, uri))));
    body.addView(buttons);
    hideKeyboard();
  }
  void copy(ClipData clip) {
    ((ClipboardManager)activity.getSystemService(Context.CLIPBOARD_SERVICE))
        .setPrimaryClip(clip);
    status.setText("Copied.");
  }
  void image(File file) {
    ImageView image = new ImageView(activity);
    image.setScaleType(ImageView.ScaleType.FIT_CENTER);
    body.addView(image, new LinearLayout.LayoutParams(-1, 0, 1));
    if (android.os.Build.VERSION.SDK_INT >= 28 &&
        file.getName().toLowerCase(Locale.ROOT).endsWith(".gif")) {
      task(()
               -> android.graphics.ImageDecoder.decodeDrawable(
                   android.graphics.ImageDecoder.createSource(file),
                   (decoder, info, source) -> {
                     int w = info.getSize().getWidth(),
                         h = info.getSize().getHeight();
                     double scale = Math.min(1., 1280. / Math.max(w, h));
                     decoder.setTargetSize(Math.max(1, (int)(w * scale)),
                                           Math.max(1, (int)(h * scale)));
                   }),
           value -> {
             android.graphics.drawable.Drawable drawable =
                 (android.graphics.drawable.Drawable)value;
             image.setImageDrawable(drawable);
             if (drawable instanceof
                 android.graphics.drawable.AnimatedImageDrawable) {
               animation =
                   (android.graphics.drawable.AnimatedImageDrawable)drawable;
               animation.start();
             }
           });
      return;
    }
    task(() -> {
      BitmapFactory.Options options = new BitmapFactory.Options();
      options.inJustDecodeBounds = true;
      BitmapFactory.decodeFile(file.toString(), options);
      options.inSampleSize = 1;
      while (options.outWidth / options.inSampleSize > 1280 ||
             options.outHeight / options.inSampleSize > 1280)
        options.inSampleSize *= 2;
      options.inJustDecodeBounds = false;
      return BitmapFactory.decodeFile(file.toString(), options);
    }, value -> image.setImageBitmap((Bitmap)value));
  }
  void hideKeyboard() {
    ((android.view.inputmethod.InputMethodManager)activity.getSystemService(
         Context.INPUT_METHOD_SERVICE))
        .hideSoftInputFromWindow(root.getWindowToken(), 0);
    root.requestFocus();
  }
  void pick() {
    if (busy)
      return;
    Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .setType("*/*")
                        .addCategory(Intent.CATEGORY_OPENABLE)
                        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
    activity.startActivityForResult(intent, PICK);
  }
  void pasteClipboard() {
    if (disposed || memes || (busy && listing == null))
      return;
    ClipData clip;
    try {
      clip = activity.getSystemService(ClipboardManager.class).getPrimaryClip();
    } catch (RuntimeException e) {
      status.setText("Cannot read the clipboard. Copy the item again.");
      return;
    }
    // Let an immediate tap interrupt the gallery request, never an upload.
    if (listing != null) {
      generation++;
      listing.cancel(true);
      listing = null;
      api.disconnect();
      busy = false;
      reloadGallery = true;
    }
    task(() -> ServiceApi.clipboardItems(activity, clip), value -> {
      pending.clear();
      Collections.addAll(pending, (ServiceApi.Local[])value);
      review();
    });
  }
  void result(int request, int result, Intent data) {
    if (request == VideoDownloadPane.SAVE) {
      if (downloader != null) downloader.result(result, data);
      return;
    }
    if (result != Activity.RESULT_OK || data == null)
      return;
    if (request == KEY) {
      Uri uri = data.getData();
      task(
          ()
              -> {
            try (InputStream in =
                     activity.getContentResolver().openInputStream(uri)) {
              return new String(api.read(in, 4096),
                                java.nio.charset.StandardCharsets.UTF_8)
                  .trim();
            }
          },
          v -> {
            ServiceApi.saveKey(activity, (String)v);
            status.setText("Key saved.");
          });
      return;
    }
    pending.clear();
    if (data.getClipData() != null) {
      for (int i = 0; i < Math.min(16, data.getClipData().getItemCount()); i++)
        pending.add(ServiceApi.local(activity,
                                     data.getClipData().getItemAt(i).getUri()));
    } else if (data.getData() != null)
      pending.add(ServiceApi.local(activity, data.getData()));
    review();
  }
  void incoming(Intent intent) {
    pending.clear();
    ArrayList<Uri> uris =
        Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction())
            ? intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM)
            : null;
    if (uris != null) {
      for (Uri uri : uris)
        if (uri != null && "content".equals(uri.getScheme()))
          pending.add(ServiceApi.local(activity, uri));
    } else {
      Uri uri = intent.getParcelableExtra(Intent.EXTRA_STREAM);
      if (uri != null && "content".equals(uri.getScheme()))
        pending.add(ServiceApi.local(activity, uri));
    }
    CharSequence text = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
    if (pending.isEmpty() && text != null) {
      try {
        File dir = new File(activity.getCacheDir(), "service-media");
        dir.mkdirs();
        File file = File.createTempFile("shared-", ".txt", dir);
        try (OutputStream out = new FileOutputStream(file)) {
          out.write(text.toString().getBytes(
              java.nio.charset.StandardCharsets.UTF_8));
        }
        pending.add(new ServiceApi.Local(
            SharedMediaProvider.uri(activity, file), "text.txt", "text/plain"));
      } catch (Exception e) {
        status.setText("Cannot read shared text.");
      }
    }
    review();
  }
  void review() {
    if (pending.isEmpty())
      return;
    if (pending.size() > 16) {
      status.setText("Choose up to 16 files.");
      return;
    }
    preview = true;
    stopVideo();
    body.removeAllViews();
    actions.setVisibility(View.GONE);
    search.setVisibility(View.GONE);
    category.setVisibility(View.GONE);
    form = new LinearLayout(activity);
    form.setOrientation(LinearLayout.VERTICAL);
    ScrollView scroll = new ScrollView(activity);
    scroll.addView(form);
    body.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
    EditText name = new EditText(activity);
    boolean rename = memes && pending.size() == 1;
    if (rename) {
      name.setSingleLine(true);
      name.setHint("Item name");
      name.setText(pending.get(0).name);
      name.setTextColor(color());
      form.addView(name);
    } else {
      for (ServiceApi.Local item : pending) {
        form.addView(text(item.name, 13));
        if (item.text != null) {
          TextView snippet = text(item.text.length() <= 256 ? item.text :
                                      item.text.substring(0, 256) + "…", 13);
          snippet.setMaxLines(4);
          snippet.setEllipsize(android.text.TextUtils.TruncateAt.END);
          form.addView(snippet);
        }
      }
    }
    Spinner destination = new Spinner(activity);
    ArrayList<String> cats = new ArrayList<>();
    for (int i = 1; i < category.getAdapter().getCount(); i++)
      cats.add(String.valueOf(category.getAdapter().getItem(i)));
    if (cats.isEmpty())
      cats.addAll(Arrays.asList("image", "gify", "video", "clipy"));
    destination.setAdapter(new ArrayAdapter<>(
        activity, android.R.layout.simple_spinner_dropdown_item, cats));
    if (memes) {
      form.addView(destination);
      form.addView(button("Key", this::keyForm));
    }
    form.addView(button("Upload", () -> {
      if (busy)
        return;
      ArrayList<ServiceApi.Local> selected = new ArrayList<>(pending);
      String cat = String.valueOf(destination.getSelectedItem()),
             title = name.getText().toString();
      task(
          ()
              -> {
            if (memes) {
              String link = "";
              for (ServiceApi.Local item : selected)
                link = api.uploadMeme(activity, item, cat,
                                      selected.size() == 1 ? title : item.name);
              return link;
            }
            return api.uploadBin(activity, selected);
          },
          value -> {
            ((ClipboardManager)activity.getSystemService(
                 Context.CLIPBOARD_SERVICE))
                .setPrimaryClip(ClipData.newPlainText("Link", (String)value));
            gallery();
            load(false);
            status.setText("Uploaded. Link copied.");
          });
    }));
    form.addView(button("Cancel", () -> {
      if (busy)
        return;
      gallery();
    }));
    if (rename) {
      getWindow().setSoftInputMode(
          WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE |
          WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
      name.requestFocus();
      name.setSelection(name.length());
      name.post(() -> {
        if (name.isAttachedToWindow() && name.hasFocus())
          activity.getSystemService(android.view.inputmethod.InputMethodManager.class)
              .showSoftInput(name, android.view.inputmethod.InputMethodManager.SHOW_IMPLICIT);
      });
    } else {
      hideKeyboard();
    }
  }
  void textForm() {
    if (busy)
      return;
    preview = true;
    body.removeAllViews();
    EditText text = new EditText(activity);
    text.setTextColor(color());
    text.setGravity(Gravity.TOP);
    body.addView(text, new LinearLayout.LayoutParams(-1, 0, 1));
    body.addView(button("Continue", () -> {
      if (text.length() == 0)
        return;
      Intent intent =
          new Intent(Intent.ACTION_SEND)
              .putExtra(Intent.EXTRA_TEXT, text.getText().toString());
      incoming(intent);
    }));
    body.addView(button("Back", this::gallery));
  }
  void keyForm() {
    EditText input = new EditText(activity);
    input.setSingleLine();
    input.setInputType(android.text.InputType.TYPE_CLASS_TEXT |
                       android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD);
    new AlertDialog.Builder(activity)
        .setTitle("Private upload key")
        .setView(input)
        .setPositiveButton("Save",
                           (d, w) -> {
                             try {
                               ServiceApi.saveKey(activity,
                                                  input.getText().toString());
                               status.setText("Key saved.");
                             } catch (Exception e) {
                               status.setText(e.getMessage());
                             }
                           })
        .setNeutralButton(
            "Import file",
            (d, w)
                -> activity.startActivityForResult(
                    new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .setType("text/*")
                        .addCategory(Intent.CATEGORY_OPENABLE)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION),
                    KEY))
        .setNegativeButton("Cancel", null)
        .show();
  }
  @Override
  public void dismiss() {
    if (disposed)
      return;
    disposed = true;
    pending.clear();
    main.removeCallbacksAndMessages(null);
    stopVideo();
    api.cancel();
    io.shutdownNow();
    images.shutdownNow();
    cache.evictAll();
    super.dismiss();
  }
}
