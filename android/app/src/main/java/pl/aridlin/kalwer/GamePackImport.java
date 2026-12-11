package pl.aridlin.kalwer;

import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Locale;

final class GamePackImport {
    private GamePackImport() {}

    static String run(Context context, Intent data, boolean kar) {
        var documents = new ArrayList<Uri>();
        ClipData selection = data.getClipData();
        if (selection != null) {
            for (int i = 0; i < Math.min(3, selection.getItemCount()); i++)
                documents.add(selection.getItemAt(i).getUri());
        } else if (data.getData() != null) {
            documents.add(data.getData());
        }
        if (documents.isEmpty() || documents.size() > (kar ? 2 : 1))
            return kar ? "Select one .karp and optionally one .kars." : "Select one WAD.";

        File temporary = null;
        try {
            temporary = Files.createTempDirectory(context.getCacheDir().toPath(), "game-pack-").toFile();
            File main = null;
            boolean foundScene = false;
            for (Uri uri : documents) {
                String name = fileName(context, uri);
                String extension = name.toLowerCase(Locale.ROOT);
                boolean scene = kar && extension.endsWith(".kars");
                boolean art = kar && extension.endsWith(".karp");
                if (kar && ((!scene && !art) || (art && main != null) || (scene && foundScene)))
                    return "Select one .karp and optionally one .kars.";
                if (!kar && !extension.endsWith(".wad")) name += ".wad";
                File target = new File(temporary, kar ? (scene ? "art.kars" : "art.karp") : name);
                copy(context, uri, target, kar ? 32L * 1024 * 1024 : 512L * 1024 * 1024);
                if (scene) foundScene = true;
                else main = target;
            }
            if (main == null) return "Select a .karp artwork file.";
            String games = new File(context.getFilesDir(), "games").getAbsolutePath();
            return kar ? GameNative.importKar(main.getAbsolutePath(), games)
                       : GameNative.importWad(main.getAbsolutePath(), games);
        } catch (Exception | LinkageError error) {
            return "Could not import the selected game pack.";
        } finally {
            if (temporary != null) {
                File[] files = temporary.listFiles();
                if (files != null) for (File file : files) file.delete();
                temporary.delete();
            }
        }
    }

    private static String fileName(Context context, Uri uri) {
        try (Cursor names = context.getContentResolver().query(uri,
                new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (names != null && names.moveToFirst()) {
                String name = names.getString(0);
                if (name != null && !name.trim().isEmpty()) return new File(name).getName();
            }
        }
        return "import-" + System.currentTimeMillis() + ".wad";
    }

    private static void copy(Context context, Uri uri, File file, long limit) throws IOException {
        try (InputStream input = context.getContentResolver().openInputStream(uri);
             OutputStream output = Files.newOutputStream(file.toPath())) {
            if (input == null) throw new IOException("Document unavailable");
            byte[] buffer = new byte[32768];
            long total = 0;
            int read;
            while ((read = input.read(buffer)) != -1) {
                total += read;
                if (total > limit) throw new IOException("Document too large");
                output.write(buffer, 0, read);
            }
        }
    }
}
