package pl.aridlin.kalwer;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.text.InputType;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Spinner;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpCookie;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

final class VideoDownloadPane {
    static final int SAVE = 914;
    private static final String COOKIE = "kalwer_visitor";
    private final ServicePopup popup;
    private final String server;
    private final EditText link;
    private final Spinner quality;
    private final Button check, save;
    private String checked = "", title = "";
    private Choice pending;
    private final List<Choice> choices = new ArrayList<>();
    private boolean busy;

    private record Choice(String kind, int height) {
        @Override public String toString() { return height == 0 ? "MP3 audio" : "MP4 · " + height + "p"; }
        String mime() { return height == 0 ? "audio/mpeg" : "video/mp4"; }
    }

    VideoDownloadPane(ServicePopup popup, String server, String initial) {
        this.popup = popup;
        this.server = server;
        popup.root.removeAllViews();
        LinearLayout bar = new LinearLayout(popup.activity);
        bar.addView(popup.text("Video download", 16), new LinearLayout.LayoutParams(0, popup.dp(48), 1));
        bar.addView(popup.button("×", popup::dismiss));
        popup.root.addView(bar);
        link = new EditText(popup.activity);
        link.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        link.setSingleLine(true);
        link.setTextColor(popup.color());
        link.setHintTextColor(0xff92b89f);
        link.setHint("Paste a video link");
        link.setText(initial);
        popup.root.addView(link, new LinearLayout.LayoutParams(-1, popup.dp(52)));
        check = popup.button("Check link", this::check);
        popup.root.addView(check);
        quality = new Spinner(popup.activity);
        popup.root.addView(quality, new LinearLayout.LayoutParams(-1, popup.dp(52)));
        save = popup.button("Save download…", this::choose);
        popup.root.addView(save);
        popup.root.addView(popup.status);
        link.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) { controls(); }
            public void afterTextChanged(android.text.Editable s) {}
        });
        link.setOnEditorActionListener((label, action, event) -> { check(); return true; });
        controls();
        popup.show();
        if (!initial.isEmpty()) check();
    }

    private void controls() {
        boolean ready = !checked.isEmpty() && checked.equals(link.getText().toString().trim());
        check.setEnabled(!busy);
        link.setEnabled(!busy);
        quality.setEnabled(!busy && ready);
        save.setEnabled(!busy && ready && !choices.isEmpty());
        quality.setVisibility(ready ? Spinner.VISIBLE : Spinner.GONE);
    }

    private String form(String url) throws Exception {
        URI endpoint = URI.create(server);
        String preference = "video_cookie:" + server;
        var store = popup.api.cookies.getCookieStore();
        if (store.get(endpoint).isEmpty()) {
            String saved = popup.prefs.getString(preference, "");
            if (saved.matches("[a-f0-9]{32}\\.[a-f0-9]{64}")) {
                HttpCookie cookie = new HttpCookie(COOKIE, saved);
                cookie.setVersion(0);
                cookie.setPath(endpoint.getPath());
                store.add(endpoint, cookie);
            }
        }
        var session = new JSONObject(popup.api.request(server + "session", "GET", null, null));
        for (HttpCookie cookie : store.get(endpoint)) {
            if (COOKIE.equals(cookie.getName()))
                popup.prefs.edit().putString(preference, cookie.getValue()).apply();
        }
        String token = session.getString("token");
        if (token.length() != 64) throw new IOException("Download server returned an invalid session.");
        return "token=" + Uri.encode(token) + "&url=" + Uri.encode(url);
    }

    private void check() {
        String url = link.getText().toString().trim();
        if (url.isEmpty()) { link.setError("Paste a video link."); return; }
        if (busy) return;
        busy = true;
        checked = "";
        controls();
        popup.status.setText("Checking link…");
        popup.io.execute(() -> {
            try {
                var response = new JSONObject(post("formats", form(url)));
                var formats = new ArrayList<Choice>();
                var heights = response.getJSONArray("heights");
                for (int i = 0; i < heights.length(); i++) {
                    int h = heights.optInt(i);
                    if (h > 0 && h <= 1080) formats.add(new Choice("mp4", h));
                }
                if (response.optBoolean("audio")) formats.add(new Choice("mp3", 0));
                complete(() -> {
                    checked = url;
                    title = response.optString("title", "Video");
                    choices.clear();
                    choices.addAll(formats);
                    quality.setAdapter(new ArrayAdapter<>(popup.activity,
                            android.R.layout.simple_spinner_dropdown_item, choices));
                    popup.status.setText(title);
                });
            } catch (Exception failure) { fail(failure); }
        });
    }

    private String post(String route, String body) throws Exception {
        var connection = popup.api.connect(server + route, "POST");
        try {
            payload(connection, body);
            return new String(popup.api.response(connection, 16384), StandardCharsets.UTF_8);
        } finally { connection.disconnect(); }
    }

    private static void payload(java.net.HttpURLConnection connection, String body) throws IOException {
        byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
        connection.setRequestProperty("Accept", "application/json");
        connection.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
        connection.setDoOutput(true);
        connection.setFixedLengthStreamingMode(bytes.length);
        try (OutputStream out = connection.getOutputStream()) { out.write(bytes); }
    }

    private void choose() {
        if (busy || !(quality.getSelectedItem() instanceof Choice choice)) return;
        pending = choice;
        String name = title.replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_").trim();
        if (name.isEmpty() || name.length() > 160) name = "Video";
        try {
            popup.activity.startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT)
                        .setType(choice.mime()).addCategory(Intent.CATEGORY_OPENABLE)
                        .putExtra(Intent.EXTRA_TITLE, name + "." + choice.kind), SAVE);
        } catch (RuntimeException error) { popup.status.setText("No document picker is available."); }
    }

    void result(int result, Intent data) {
        Choice choice = pending;
        pending = null;
        if (result != Activity.RESULT_OK || data == null || data.getData() == null || choice == null) return;
        Uri destination = data.getData();
        String url = checked;
        busy = true;
        controls();
        popup.status.setText("Starting download…");
        popup.io.execute(() -> {
            File temporary = null;
            boolean saved = false;
            try {
                temporary = File.createTempFile("kalwer-video-", ".part", popup.activity.getCacheDir());
                transfer(url, choice, temporary);
                popup.api.check();
                try (OutputStream out = popup.activity.getContentResolver().openOutputStream(destination, "w");
                     InputStream in = Files.newInputStream(temporary.toPath())) {
                    if (out == null) throw new IOException("Could not save this file.");
                    byte[] chunk = new byte[65536];
                    for (int count; (count = in.read(chunk)) != -1;) {
                        popup.api.check();
                        out.write(chunk, 0, count);
                    }
                }
                saved = true;
                complete(() -> popup.status.setText("Saved download."));
            } catch (Exception failure) {
                fail(failure);
            } finally {
                if (temporary != null) temporary.delete();
                if (!saved) try { DocumentsContract.deleteDocument(popup.activity.getContentResolver(), destination); }
                            catch (Exception ignored) {}
            }
        });
    }

    private void transfer(String url, Choice choice, File target) throws Exception {
        String data = form(url) + "&kind=" + choice.kind + "&height=" + (choice.height == 0 ? "" : choice.height);
        var connection = popup.api.connect(server + "download", "POST");
        try {
            payload(connection, data);
            if (connection.getResponseCode() != 200) {
                popup.api.response(connection, 16384);
                throw new IOException("Download failed.");
            }
            if (!choice.mime().equals(connection.getContentType())) throw new IOException("Unexpected download data.");
            long bytes = 0, reported = 0;
            try (InputStream in = connection.getInputStream(); OutputStream out = Files.newOutputStream(target.toPath())) {
                byte[] chunk = new byte[65536];
                for (int count; (count = in.read(chunk)) != -1;) {
                    popup.api.check();
                    out.write(chunk, 0, count);
                    bytes += count;
                    if (SystemClock.uptimeMillis() - reported >= 250) {
                        reported = SystemClock.uptimeMillis();
                        String status = bytes < 1048576 ? bytes/1024 + " KiB received" : bytes/1048576 + " MiB received";
                        popup.main.post(() -> { if (!popup.disposed && busy) popup.status.setText(status); });
                    }
                }
            }
            if (bytes == 0) throw new IOException("The download was empty.");
        } finally { connection.disconnect(); }
    }

    private void fail(Exception failure) {
        complete(() -> popup.status.setText(failure.getMessage() == null ? "Download failed." : failure.getMessage()));
    }

    private void complete(Runnable action) {
        popup.main.post(() -> {
            if (popup.disposed) return;
            busy = false;
            action.run();
            controls();
        });
    }
}
