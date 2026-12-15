package pl.aridlin.kalwer;

import android.test.AndroidTestCase;
import java.io.*;
import java.net.*;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.concurrent.FutureTask;

@SuppressWarnings("deprecation")
public final class DownloadTest extends AndroidTestCase {
    public void testBinupInterruptedResponseAndCache() throws Exception {
        byte[] body = new byte[4194307];
        Arrays.fill(body, (byte) 42);
        try (ServerSocket listener = new ServerSocket(0, 3, InetAddress.getByName("127.0.0.1"))) {
            listener.setSoTimeout(10000);
            FutureTask<Void> server = new FutureTask<>(() -> {
                for (int n : new int[]{0, 123456, body.length, body.length}) {
                    try (Socket client = listener.accept()) {
                        var reader = new BufferedReader(new InputStreamReader(client.getInputStream()));
                        while (!reader.readLine().isEmpty()) {}
                        OutputStream out = client.getOutputStream();
                        if (n == 0) {
                            out.write("HTTP/1.1 502 Bad Gateway\r\nConnection: close\r\nContent-Length: 0\r\n\r\n".getBytes());
                            continue;
                        }
                        out.write(("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                                body.length + "\r\n\r\n").getBytes());
                        out.write(body, 0, n);
                    }
                }
                return null;
            });
            new Thread(server).start();
            var api = new ServiceApi();
            String url = "http://127.0.0.1:" + listener.getLocalPort() + "/" + System.nanoTime();
            File f = api.download(getContext(), url, "test.mp4", body.length, body.length);
            try {
                assertTrue(Arrays.equals(body, Files.readAllBytes(f.toPath())));
                Files.write(f.toPath(), new byte[]{1,2});
                api.download(getContext(), url, "test.mp4", body.length, body.length);
                assertTrue(Arrays.equals(body, Files.readAllBytes(f.toPath())));
                server.get();
            } finally { f.delete(); }
        }
    }

    public void testVideoCompletion() throws Exception {
        File f = File.createTempFile("verified", ".part", getContext().getCacheDir());
        try {
            for (int n : new int[]{0, 2, 1024, 2097152}) {
                try (var data = new RandomAccessFile(f, "rw")) { data.setLength(n); }
                try { VideoDownloadPane.verify(f, true, true); fail(); }
                catch (EOFException expected) {}
            }
            try (var data = new DataOutputStream(new FileOutputStream(f, true))) {
                data.writeLong(2097152);
            }
            VideoDownloadPane.verify(f, true, true);
            assertEquals(2097152L, f.length());
        } finally { f.delete(); }
    }
}
