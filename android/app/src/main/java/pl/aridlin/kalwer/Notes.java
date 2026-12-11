package pl.aridlin.kalwer;

import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.text.InputType;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Locale;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import org.json.JSONArray;
import org.json.JSONObject;

final class Notes {
    private static final String SITE = "https://notes.aridlin.pl";
    private static final ServiceApi session = new ServiceApi();
    private static final AtomicBoolean busy = new AtomicBoolean();
    private static final List<String> TYPES =
            Arrays.asList("note", "someday", "soon", "reference", "disposable", "task", "idea");

    private final MainActivity owner;

    Notes(MainActivity owner) { this.owner = owner; }

    record Command(String name, String text) {
        boolean saves() { return TYPES.contains(name) && !text.isEmpty(); }
        String title() {
            if (saves()) return "Save " + name;
            return switch (name) {
                case "login" -> "Sign in to Notes";
                case "logout" -> "Sign out of Notes";
                case "web" -> "Open Notes in the browser";
                case "help" -> "Notes commands";
                case "sync", "read" -> "Read notes";
                default -> "Read " + name + " notes";
            };
        }
    }

    static Command parse(String query) {
        String raw = query.substring(1).trim();
        if (raw.isEmpty()) return new Command("help", "");
        String[] parts = raw.split("\\s+", 2);
        String word = parts[0].toLowerCase(Locale.ROOT);
        String body = parts.length == 2 ? parts[1] : "";
        if (word.equals("search")) word = "read";
        if (TYPES.contains(word) || Arrays.asList("help", "read", "sync", "login", "logout", "web").contains(word))
            return new Command(word, body);
        return new Command("note", raw);
    }

    void open(Command command) {
        switch (command.name) {
            case "web" -> owner.launch(new Intent(Intent.ACTION_VIEW, Uri.parse(SITE)));
            case "help" -> new AlertDialog.Builder(owner).setTitle("Notes commands")
                    .setMessage("*text saves a note. *read words searches your notes.\n\n"
                            + "*task, *idea, *soon, *someday, *reference and *disposable filter your notes. "
                            + "Add text after the command to save one.\n\n"
                            + "*login signs in. *logout signs out. *web opens the website.")
                    .setPositiveButton("Close", null).show();
            case "login" -> signIn();
            default -> request(command, "", "");
        }
    }

    private void signIn() {
        LinearLayout form = new LinearLayout(owner);
        form.setOrientation(LinearLayout.VERTICAL);
        int padding = (int) (24 * owner.getResources().getDisplayMetrics().density);
        form.setPadding(padding, 0, padding, 0);
        EditText username = new EditText(owner);
        username.setHint("Username");
        username.setSingleLine(true);
        EditText password = new EditText(owner);
        password.setHint("Password");
        password.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        username.setSaveEnabled(false);
        password.setSaveEnabled(false);
        form.addView(username);
        form.addView(password);
        new AlertDialog.Builder(owner).setTitle("Sign in to Notes").setView(form)
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Sign in", (dialog, button) -> {
                    request(new Command("login", ""), username.getText().toString(),
                            password.getText().toString());
                    password.getText().clear();
                }).show();
    }

    private static JSONObject api(String action, JSONObject payload) throws Exception {
        byte[] body = payload == null ? null : payload.toString().getBytes(StandardCharsets.UTF_8);
        var connection = session.connect(SITE + "/api.php?action=" + action, body == null ? "GET" : "POST");
        try {
            if (body != null) {
                connection.setDoOutput(true);
                connection.setRequestProperty("Content-Type", "application/json");
                connection.setFixedLengthStreamingMode(body.length);
                try (var output = connection.getOutputStream()) { output.write(body); }
            }
            JSONObject reply = new JSONObject(new String(session.response(connection, 8 * 1024 * 1024),
                    StandardCharsets.UTF_8));
            if (!reply.optBoolean("ok")) throw new IOException("Notes request failed");
            return reply;
        } finally {
            connection.disconnect();
        }
    }

    private static JSONObject capture(Command command, JSONObject payload) throws Exception {
        JSONObject content = new JSONObject();
        String type = "markdown";
        String lifecycle = Arrays.asList("someday", "soon", "disposable").contains(command.name) ? command.name : "reference";
        switch (command.name) {
            case "task" -> {
                type = "checklist";
                var item = new JSONObject().put("text", command.text).put("done", false);
                content.put("items", new JSONArray().put(item));
            }
            case "idea" -> {
                type = "project";
                content.put("idea", command.text).put("stage", "captured");
            }
            default -> content.put("markdown", command.text);
        }
        return api("save-note", payload.put("content", content).put("type", type).put("lifecycle", lifecycle));
    }

    private void request(Command command, String username, String password) {
        if (!busy.compareAndSet(false, true)) {
            owner.showLauncherNotice("Notes is already working.");
            return;
        }
        new Thread(() -> {
            Runnable complete;
            try {
                JSONObject current = api("session", null);
                JSONObject payload = new JSONObject().put("csrf", current.getString("csrf"));
                if (command.name.equals("login")) {
                    api("login", payload.put("username", username).put("password", password));
                    complete = () -> owner.showLauncherNotice("Signed in to Notes. Run your Notes command again.");
                } else if (!current.optBoolean("authenticated")) {
                    complete = this::signIn;
                } else if (command.name.equals("logout")) {
                    api("logout", payload);
                    session.cookies.getCookieStore().removeAll();
                    complete = () -> owner.showLauncherNotice("Signed out of Notes.");
                } else if (command.saves()) {
                    if (capture(command, payload).getJSONObject("note").optString("id").isEmpty())
                        throw new IOException("Save unconfirmed");
                    complete = () -> owner.showLauncherNotice("Note saved.");
                } else {
                    JSONArray notes = api("bootstrap", null).getJSONArray("notes");
                    complete = () -> showNotes(notes, command);
                }
            } catch (Exception error) {
                String message = command.saves() ? "Save not confirmed. Check *read before retrying."
                        : command.name.equals("login") ? "Could not sign in. Check your account and connection."
                        : "Could not load Notes. Check your connection.";
                complete = () -> owner.showLauncherNotice(message);
            } finally {
                busy.set(false);
            }
            Runnable done = complete;
            owner.runOnUiThread(() -> {
                if (!owner.isFinishing() && !owner.isDestroyed() && owner.updatesVisible()) done.run();
            });
        }, "kalwer-notes").start();
    }

    private void showNotes(JSONArray notes, Command command) {
        ArrayList<String> titles = new ArrayList<>();
        ArrayList<String> bodies = new ArrayList<>();
        for (int i = 0; i < notes.length(); i++) {
            JSONObject note = notes.optJSONObject(i);
            if (note == null) continue;
            String type = note.optString("type");
            String lifecycle = note.optString("lifecycle");
            boolean matches = switch (command.name) {
                case "task" -> type.equals("checklist");
                case "idea" -> type.equals("project");
                case "note" -> type.equals("markdown");
                case "read", "sync" -> true;
                default -> lifecycle.equals(command.name);
            };
            if (!matches) continue;
            JSONObject content = note.optJSONObject("content");
            StringBuilder body = new StringBuilder();
            if (content != null) {
                for (String field : new String[]{"markdown", "text", "idea", "next_action", "caption", "filename"}) {
                    String value = content.optString(field);
                    if (!value.isEmpty()) body.append(value).append("\n\n");
                }
                JSONArray items = content.optJSONArray("items");
                if (items != null) for (int at = 0; at < items.length(); at++) {
                    JSONObject item = items.optJSONObject(at);
                    if (item != null) body.append(item.optBoolean("done") ? "[x] " : "[ ] ")
                            .append(item.optString("text")).append('\n');
                }
            }
            String text = body.toString().trim();
            String title = note.optString("title");
            if (title.isEmpty()) title = text.isEmpty() ? "Untitled note" : text.split("\n", 2)[0];
            if (!(title + "\n" + text).toLowerCase(Locale.ROOT).contains(command.text.toLowerCase(Locale.ROOT)))
                continue;
            titles.add(title);
            bodies.add(text);
        }
        var dialog = new AlertDialog.Builder(owner).setTitle("Notes").setNegativeButton("Close", null);
        if (titles.isEmpty()) dialog.setMessage("No matching notes.");
        else dialog.setItems(titles.toArray(new String[0]), (list, i) -> {
            AlertDialog detail = new AlertDialog.Builder(owner).setTitle(titles.get(i))
                    .setMessage(bodies.get(i)).setPositiveButton("Close", null).create();
            detail.show();
            TextView message = detail.findViewById(android.R.id.message);
            if (message != null) message.setTextIsSelectable(true);
        });
        dialog.show();
    }
}
