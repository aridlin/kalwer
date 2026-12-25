package pl.aridlin.kalwer;

import android.content.*;
import android.net.Uri;
import android.test.ActivityInstrumentationTestCase2;
import android.view.View;
import android.widget.Button;
import java.io.IOException;
import java.util.*;
import java.util.concurrent.*;
import org.json.*;
import static java.nio.charset.StandardCharsets.UTF_8;

@SuppressWarnings("deprecation")
public final class BinClipboardTest extends ActivityInstrumentationTestCase2<MainActivity> {
  public BinClipboardTest() { super(MainActivity.class); }

  // Exercise the real staging, chunk and commit code without contacting Binup.
  static final class Fixture extends ServiceApi {
    final ArrayList<byte[]> chunks = new ArrayList<>();
    final String id = "0123456789abcdef0123456789abcdef0123456789abcdef";
    JSONObject manifest;
    boolean committed;
    final CountDownLatch loading = new CountDownLatch(1);
    @Override String request(String url, String method, byte[] body, String csrf)
        throws Exception {
      String path = url.substring(BIN.length());
      if (path.equals("/"))
        return "name=\"csrf\" value=\"" + id + "0123456789abcdef\" name=\"revision\" value=\"prev\"";
      if (path.equals("/uploads")) {
        manifest = new JSONObject(new String(body, UTF_8));
        return new JSONObject().put("id", id).toString();
      }
      if (path.equals("/uploads/" + id + "/" + chunks.size() + "?offset=0")) {
        chunks.add(body);
        return new JSONObject().put("offset", body.length).toString();
      }
      if (path.equals("/uploads/" + id + "/commit")) {
        committed = true;
        return "{\"revision\":\"next\"}";
      }
      if (path.equals("/items")) {
        if (loading.getCount() > 0) {
          loading.countDown();
          Thread.sleep(15000);
        }
        JSONArray rows = new JSONArray();
        for (int i = 0; i < chunks.size(); i++)
          rows.put(new JSONObject().put("url", "/file/" + i + "?revision=next"));
        return rows.toString();
      }
      throw new IOException("Unexpected fixture request");
    }
  }

  void tap(View parent, String button) throws Throwable {
    runTestOnUiThread(() -> {
      var matches = new ArrayList<View>();
      parent.findViewsWithText(matches, button, View.FIND_VIEWS_WITH_TEXT);
      assertEquals(1, matches.size());
      Button target = (Button)matches.get(0);
      assertTrue(target.isShown() && target.getRight() <= parent.getWidth());
      assertTrue(target.performClick());
    });
  }

  void waitFor(ServicePopup popup) throws Exception {
    for (int i = 0; i < 200; i++) {
      getInstrumentation().waitForIdleSync();
      if (!popup.busy && popup.root.hasWindowFocus()) return;
      Thread.sleep(50);
    }
    fail(popup.status.getText().toString());
  }

  public void testReviewCancelAndUpload() throws Throwable {
    var activity = getActivity();
    var clipboard = activity.getSystemService(ClipboardManager.class);
    String text = "  Zażółć 😀\nhttps://example.test/a?b=c\n";
    String base = "content://pl.aridlin.kalwer.test.documents/document/";
    Uri image = Uri.parse(base + "Picture.png");
    ClipData clip = ClipData.newPlainText("fixture", text);
    clip.addItem(new ClipData.Item(image));
    clip.addItem(new ClipData.Item(Uri.parse(base + "new.txt")));
    Fixture api = new Fixture();
    ServicePopup[] dialog = new ServicePopup[1];
    runTestOnUiThread(() -> {
      dialog[0] = new ServicePopup(activity, activity.getSharedPreferences("test", 0),
                                   false, null, () -> {}, api);
      dialog[0].start();
    });
    ServicePopup popup = dialog[0];
    try {
      assertTrue(api.loading.await(5, TimeUnit.SECONDS));
      getInstrumentation().waitForIdleSync();
      runTestOnUiThread(() -> clipboard.setPrimaryClip(clip));
      tap(popup.actions, "Clipboard");
      waitFor(popup);
      assertTrue(popup.status.getText().toString(), popup.preview);
      assertEquals(3, popup.pending.size());
      assertNull(api.manifest);
      tap(popup.form, "Cancel");
      waitFor(popup);
      assertFalse(popup.preview);
      assertTrue(popup.pending.isEmpty());
      assertNull(api.manifest);
      assertEquals(text, clipboard.getPrimaryClip().getItemAt(0).getText().toString());

      tap(popup.actions, "Clipboard");
      waitFor(popup);
      tap(popup.form, "Upload");
      waitFor(popup);
      assertTrue(popup.status.getText().toString(), api.committed);
      assertEquals("append", api.manifest.getString("action"));
      assertEquals("prev", api.manifest.getString("revision"));
      JSONArray items = api.manifest.getJSONArray("items");
      assertEquals("clipboard.txt", items.getJSONObject(0).getString("name"));
      assertEquals("Picture.png", items.getJSONObject(1).getString("name"));
      assertEquals("image/png", items.getJSONObject(1).getString("mime"));
      assertEquals("new.txt", items.getJSONObject(2).getString("name"));
      assertEquals(3, api.chunks.size());
      assertEquals(text, new String(api.chunks.get(0), UTF_8));
      byte[] png = api.read(activity.getContentResolver().openInputStream(image), 65536);
      assertTrue(Arrays.equals(png, api.chunks.get(1)));
      assertEquals("mobile fixture\n", new String(api.chunks.get(2), UTF_8));
      String[] links = clipboard.getPrimaryClip().getItemAt(0).getText().toString().split("\n");
      assertEquals(3, links.length);
      assertEquals(ServiceApi.BIN + "/file/2?revision=next", links[2]);
    } finally {
      runTestOnUiThread(popup::dismiss);
    }
  }

  public void testUriAndRejectedClips() throws Exception {
    Context context = getInstrumentation().getTargetContext();
    Uri url = Uri.parse("https://example.test/a");
    assertEquals(url.toString(), ServiceApi.clipboardItems(
        context, ClipData.newRawUri("url", url))[0].text);
    ClipData many = ClipData.newPlainText("many", "a");
    for (int i = 1; i < 17; i++) many.addItem(new ClipData.Item("b"));
    for (ClipData clip : new ClipData[] {null, many, ClipData.newPlainText("", ""),
         ClipData.newRawUri("invalid", Uri.parse("file:///private.txt")),
         ClipData.newIntent("invalid", new Intent(Intent.ACTION_VIEW))}) {
      try {
        ServiceApi.clipboardItems(context, clip);
        fail("Rejected clipboard expected");
      } catch (IOException expected) {}
    }
  }
}
