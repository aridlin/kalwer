// Use an isolated Windows desktop. This test replaces its clipboard.
#define wWinMain kalwer_application_entry
#include "../windows/kalwer_windows.cpp"
#undef wWinMain
#include "windows_image_fixtures.hpp"
#include <cassert>
#include <iostream>

using namespace kalwer::winfiles;

struct BinFixture {
  bool cancelled = false, committed = false;
  Json items;
  std::vector<std::string> received;
  void check() {}
  std::string request(const std::string &url, const std::string &method = "GET",
                      const std::string &body = {}, const std::string & = {}) {
    if (method == "GET" && url.ends_with("/"))
      return "name=\"csrf\" value=\"" + std::string(64, 'f') +
             "\" name=\"revision\" value=\"rev\"";
    if (url.ends_with("/uploads")) {
      auto manifest = Json::parse(body);
      assert(manifest["action"] == "append" && manifest["revision"] == "rev");
      items = manifest["items"];
      received.resize(items.size());
      return Json{{"id", std::string(48, 'a')}}.dump();
    }
    if (method == "PUT") {
      auto &file = received.at(std::stoul(url.substr(url.rfind('/') + 1)));
      assert(std::stoull(url.substr(url.rfind('=') + 1)) == file.size());
      file += body;
      return Json{{"offset", file.size()}}.dump();
    }
    if (url.ends_with("/commit")) {
      for (size_t i = 0; i < items.size(); ++i)
        assert(items[i]["size"] == received[i].size());
      committed = true;
      return "{}";
    }
    assert(committed && url.ends_with("/items"));
    return R"([{"url":"/file/fixture"}])";
  }
};

static void put(HWND owner, UINT format = 0, const std::string &bytes = {}) {
  assert(OpenClipboard(owner));
  assert(EmptyClipboard());
  if (format) {
    auto h = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    assert(h);
    std::memcpy(GlobalLock(h), bytes.data(), bytes.size());
    GlobalUnlock(h);
    assert(SetClipboardData(format, h));
  }
  assert(CloseClipboard());
}

static void drop(HWND owner, const std::vector<fs::path> &files) {
  DROPFILES header{};
  header.pFiles = sizeof(header);
  header.fWide = TRUE;
  std::wstring paths;
  for (const auto &file : files)
    paths += file.wstring() + L'\0';
  put(owner, CF_HDROP,
      std::string(reinterpret_cast<char *>(&header), sizeof(header)) +
          std::string(reinterpret_cast<const char *>(paths.c_str()),
                      (paths.size() + 1) * sizeof(wchar_t)));
}

int main() {
  assert(SUCCEEDED(OleInitialize(nullptr)));
  auto owner = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                             nullptr, GetModuleHandleW(nullptr), nullptr);
  assert(owner);
  state.window = owner;
  state.edit =
      CreateWindowW(L"EDIT", L"", WS_CHILD | ES_MULTILINE, 0, 0, 512, 32, owner,
                    nullptr, GetModuleHandleW(nullptr), nullptr);
  assert(state.edit);
  state.edit_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
      state.edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(edit_window_proc)));
  assert(copy_text_to_clipboard(owner, L"binup"));
  SendMessageW(state.edit, WM_CHAR, L'/', 0);
  SendMessageW(state.edit, WM_PASTE, 0, 0);
  assert(window_text(state.edit) == L"/binup");
  auto root = fs::temp_directory_path() /
              (L"kalwer-bin-clip-" + std::to_wstring(GetCurrentProcessId()));
  assert(fs::create_directory(root));
  auto panel = std::make_shared<Panel>();
  panel->owner = owner;
  state.popup_browser = panel;
  state.popup_open = true;
  panel->entries.push_back({L"existing.txt", L"existing.txt"});
  panel->query = "existing";
  panel->filter();
  auto paste = [&](bool ok = true) {
    BYTE keys[256]{};
    assert(GetKeyboardState(keys));
    keys[VK_CONTROL] = 0x80;
    assert(SetKeyboardState(keys));
    SendMessageW(state.edit, WM_KEYDOWN, 'V', 0);
    keys[VK_CONTROL] = 0;
    assert(SetKeyboardState(keys));
    for (int i = 0; i < 1000 && panel->busy; ++i) {
      panel->poll();
      Sleep(5);
    }
    if (ok && !panel->review)
      std::cerr << "Failed to prepare clipboard: " << panel->message
                << std::endl;
    assert(!panel->busy && panel->review == ok && bool(panel->clipboard) == ok);
    assert(ok || !panel->message.empty());
  };
  auto send = [&] {
    BinFixture bin;
    auto &clip = *panel->clipboard;
    assert(upload_bin(bin, clip.files, clip.bytes) ==
           "https://bin.aridlin.pl/file/fixture");
    assert(bin.committed);
    SendMessageW(state.edit, WM_KEYDOWN, VK_ESCAPE, 0);
    assert(!panel->clipboard && !panel->review);
    assert(window_text(state.edit) == L"/binup");
    assert(panel->query == "existing" && panel->visible.size() == 1);
    return bin;
  };
  const std::wstring text = L"https://example.test/żółć\r\n  second line  ";
  assert(copy_text_to_clipboard(owner, text));
  panel->service = "memes";
  panel->keydown('V', true);
  assert(!panel->busy && !panel->review);
  panel->service = "binup";
  paste();
  assert(panel->clipboard->excerpt == text);
  assert(copy_text_to_clipboard(owner, L"changed"));
  auto bin = send();
  assert(bin.items[0]["name"] == "clipboard.txt" &&
         bin.items[0]["mime"] == "text/plain");
  assert(bin.received.front() == kalwer::winservices::utf8(text));
  assert(fs::is_empty(root));

  const auto long_text = std::wstring(511, L'x') + L"\U0001F615 end";
  assert(copy_text_to_clipboard(owner, long_text));
  paste();
  assert(panel->clipboard->excerpt == std::wstring(511, L'x') + L"…");
  assert(send().received.front() == kalwer::winservices::utf8(long_text));
  panel->choosing = true;
  auto file = root / L"zażółć.txt";
  auto second = root / L"two.bin";
  atomic_save(file, "one");
  atomic_save(second, std::string(4194311, '\0'));
  drop(owner, {file, second});
  paste();
  assert(panel->clipboard->files.size() == 2);
  bin = send();
  assert(panel->choosing && !panel->incoming && panel->service == "binup");
  assert(bin.items[0]["name"] ==
         kalwer::winservices::utf8(file.filename().wstring()));
  assert(bin.received.front() == "one" && bin.received.at(1) == read(second));
  drop(owner, {file, root});
  paste(false);
  drop(owner, std::vector<fs::path>(17, file));
  paste(false);
  put(owner);
  paste(false);
  panel->choosing = false;

  put(owner, RegisterClipboardFormatW(L"PNG"),
      std::string(reinterpret_cast<const char *>(kalwer::test::png),
                  sizeof(kalwer::test::png)));
  for (int pass = 0; pass < 2; ++pass) {
    paste();
    assert(panel->clipboard->preview);
    bin = send();
    assert(bin.items[0]["mime"] == "image/png" &&
           bin.items[0]["name"] == "clipboard.png");
    auto png = root / L"verify.png";
    atomic_save(png, bin.received.front());
    auto bitmap = image_thumbnail(png, 160);
    BITMAP info{};
    assert(bitmap && GetObjectW(bitmap->handle, sizeof(info), &info));
    assert(info.bmWidth == 16 && info.bmHeight == 8);
    assert((*static_cast<DWORD *>(info.bmBits) & 0x00ffffff) == 0x00ff0000);
    if (!pass) {
      assert(OpenClipboard(owner) && EmptyClipboard());
      assert(SetClipboardData(CF_BITMAP, bitmap->handle));
      bitmap->handle = nullptr;
      assert(CloseClipboard());
    }
  }
  put(owner);
  panel->shutdown();
  state.popup_browser.reset();
  state.popup_open = false;
  SendMessageW(state.edit, WM_CHAR, L'!', 0);
  assert(window_text(state.edit) == L"/binup!");
  panel.reset();
  fs::remove_all(root);
  DestroyWindow(owner);
  state.window = state.edit = nullptr;
  OleUninitialize();
  std::cout << "Binup Windows clipboard checks passed.\n";
}
