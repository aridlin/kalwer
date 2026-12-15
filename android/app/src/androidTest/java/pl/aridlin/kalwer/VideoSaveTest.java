package pl.aridlin.kalwer;

import android.app.*;
import android.content.*;
import android.net.Uri;
import android.test.ActivityInstrumentationTestCase2;
import java.io.*;
import java.net.*;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.concurrent.FutureTask;

@SuppressWarnings("deprecation")
public class VideoSaveTest extends ActivityInstrumentationTestCase2<MainActivity> {
    public VideoSaveTest() { super(MainActivity.class); }

    public void testRetryThenSaveExactPayload() throws Exception {
        MainActivity activity = getActivity();
        Instrumentation inst = getInstrumentation();
        File file = File.createTempFile("save", ".mp4", activity.getCacheDir());
        byte[] body = new byte[3145729];
        Arrays.fill(body, (byte) 53);
        ServicePopup[] popup = new ServicePopup[1];
        var result = new Instrumentation.ActivityResult(Activity.RESULT_OK,
                new Intent().setData(Uri.fromFile(file)));
        IntentFilter picker = new IntentFilter(Intent.ACTION_CREATE_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.addDataType("video/mp4");
        var monitor = inst.addMonitor(picker, result, true);
        try (ServerSocket listener = new ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))) {
            listener.setSoTimeout(10000);
            FutureTask<Void> server = new FutureTask<>(() -> {
                int downloads = 0;
                while (downloads < 2) {
                    try (Socket client = listener.accept()) {
                        var reader = new BufferedReader(new InputStreamReader(client.getInputStream()));
                        String request = reader.readLine();
                        int length = 0;
                        for (String line; !(line = reader.readLine()).isEmpty();)
                            if (line.toLowerCase().startsWith("content-length:"))
                                length = Integer.parseInt(line.substring(15).trim());
                        while (length-- > 0) reader.read();
                        var out = new DataOutputStream(client.getOutputStream());
                        out.writeBytes("HTTP/1.1 200 OK\r\nConnection: close\r\n");
                        if (request.contains("/download ")) {
                            out.writeBytes("Content-Type: video/mp4\r\nX-Kalwer-Completion: size-v1\r\n\r\n");
                            if (++downloads == 1) out.write(body, 0, 1000000);
                            else { out.write(body); out.writeLong(body.length); }
                        } else {
                            out.writeBytes("Content-Type: application/json\r\n\r\n");
                            out.writeBytes(request.contains("/formats ") ?
                                "{\"title\":\"sample\",\"heights\":[720]}" :
                                "{\"token\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}");
                        }
                    }
                }
                return null;
            });
            new Thread(server).start();
            inst.runOnMainSync(() -> {
                ServicePopup p = new ServicePopup(activity, activity.getSharedPreferences("test", 0),
                        false, null, () -> {});
                popup[0] = p;
                p.downloader = new VideoDownloadPane(p, "http://127.0.0.1:" + listener.getLocalPort() + "/",
                        "https://youtu.be/aqz-KE-bpKQ");
            });
            ServicePopup p = popup[0];
            var field = MainActivity.class.getDeclaredField("servicePopup");
            field.setAccessible(true);
            field.set(activity, p);
            for (int i = 0; i < 100 && !p.root.getChildAt(4).isEnabled(); i++) Thread.sleep(50);
            inst.runOnMainSync(() -> p.root.getChildAt(4).performClick());
            for (int i = 0; i < 200 && file.length() != body.length; i++) Thread.sleep(50);
            assertEquals(p.status.getText().toString(), body.length, file.length());
            assertTrue(Arrays.equals(body, Files.readAllBytes(file.toPath())));
            server.get();
        } finally {
            inst.removeMonitor(monitor);
            inst.runOnMainSync(() -> { if (popup[0] != null) popup[0].dismiss(); });
            file.delete();
        }
    }
}
