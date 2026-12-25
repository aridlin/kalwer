#pragma once
#include "media_player.hpp"
#include "services.hpp"
#include "../download_service.hpp"
#include <deque>
#include <functional>
#include <gdiplus.h>
#include <limits>
#include <wincodec.h>
#include <wrl/client.h>
#ifdef _MSC_VER
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "uuid.lib")
#endif
#include <set>
#include <shellapi.h>
#include <shobjidl.h>
#include <thread>
#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#endif
namespace kalwer::winfiles {
using namespace winservices;
inline fs::path known(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  fs::path value;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) {
    value = p;
    CoTaskMemFree(p);
  }
  return value;
}
inline std::wstring lower(std::wstring value) {
  if (value.empty())
    return value;
  int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.data(),
                        int(value.size()), nullptr, 0, nullptr, nullptr, 0);
  if (!n)
    return value;
  std::wstring out(n, L' ');
  if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.data(),
                     int(value.size()), out.data(), n, nullptr, nullptr, 0))
    return value;
  return out;
}
inline bool downloads(const fs::path &p) {
  return lower(p.lexically_normal().wstring()) ==
         lower(known(FOLDERID_Downloads).lexically_normal().wstring());
}
struct Bitmap {
  HBITMAP handle = nullptr;
  ~Bitmap() {
    if (handle)
      DeleteObject(handle);
  }
};
struct Gif {
  struct Data {
    std::atomic<bool> closed = false, paused = true, limited = false;
    std::mutex mutex;
    std::shared_ptr<Bitmap> frame;
    unsigned revision = 0;
  };
  std::shared_ptr<Data> data = std::make_shared<Data>();
  unsigned shown = 0;
  explicit Gif(const fs::path &path) {
    auto d = data;
    std::thread([d, path] {
      Gdiplus::GdiplusStartupInput options;
      ULONG_PTR token = 0;
      if (Gdiplus::GdiplusStartup(&token, &options, nullptr) != Gdiplus::Ok)
        return;
      {
        Gdiplus::Bitmap image(path.c_str());
        auto width = image.GetWidth(), height = image.GetHeight();
        if (image.GetLastStatus() == Gdiplus::Ok && width && height &&
            std::uint64_t(width) * height <= 16000000) {
          auto count = image.GetFrameCount(&Gdiplus::FrameDimensionTime);
          if (!count)
            count = 1;
          if (count > 600 || std::uint64_t(width) * height * count > 16000000) {
            d->limited = true;
            count = 1;
          }
          double scale = std::min(1., 640. / std::max(width, height));
          UINT w = std::max(1U, UINT(width * scale)),
               h = std::max(1U, UINT(height * scale));
          std::vector<UINT> delays(count, 100);
          auto bytes = image.GetPropertyItemSize(PropertyTagFrameDelay);
          if (bytes && bytes < 65536) {
            std::vector<unsigned char> storage(bytes);
            auto item =
                reinterpret_cast<Gdiplus::PropertyItem *>(storage.data());
            if (image.GetPropertyItem(PropertyTagFrameDelay, bytes, item) ==
                    Gdiplus::Ok &&
                item->length >= count * sizeof(UINT))
              for (UINT i = 0; i < count; i++)
                delays[i] = std::clamp(
                    static_cast<UINT *>(item->value)[i] * 10U, 40U, 10000U);
          }
          for (UINT index = 0; !d->closed; index = (index + 1) % count) {
            if (index && d->paused) {
              while (d->paused && !d->closed)
                Sleep(40);
              if (d->closed)
                break;
            }
            image.SelectActiveFrame(&Gdiplus::FrameDimensionTime, index);
            Gdiplus::Bitmap frame_bitmap(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics paint(&frame_bitmap);
            paint.Clear(Gdiplus::Color(0, 0, 0, 0));
            paint.DrawImage(&image, 0, 0, w, h);
            auto bitmap = std::make_shared<Bitmap>();
            if (frame_bitmap.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0),
                                        &bitmap->handle) == Gdiplus::Ok) {
              std::lock_guard lock(d->mutex);
              d->frame = bitmap;
              d->revision++;
            }
            if (count == 1)
              break;
            for (UINT elapsed = 0; elapsed < delays[index] && !d->closed;
                 elapsed += 20)
              Sleep(20);
          }
        }
      }
      Gdiplus::GdiplusShutdown(token);
    }).detach();
  }
  ~Gif() { data->closed = true; }
};
inline std::shared_ptr<Bitmap> scaled_bitmap(IWICImagingFactory *factory,
                                             IWICBitmapSource *source,
                                             int maximum,
                                             std::uint64_t limit = 16000000);
inline std::shared_ptr<Bitmap> image_thumbnail(const fs::path &path,
                                               int maximum) {
  Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
  Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
  Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(factory.GetAddressOf()))) ||
      FAILED(factory->CreateDecoderFromFilename(
          path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
          decoder.GetAddressOf())) ||
      FAILED(decoder->GetFrame(0, frame.GetAddressOf())))
    return {};
  Microsoft::WRL::ComPtr<IWICBitmapSource> oriented;
  frame.As(&oriented);
  Microsoft::WRL::ComPtr<IWICMetadataQueryReader> metadata;
  PROPVARIANT orientation{};
  unsigned rotate = 1;
  if (SUCCEEDED(frame->GetMetadataQueryReader(metadata.GetAddressOf()))) {
    auto result =
        metadata->GetMetadataByName(L"/app1/ifd/{ushort=274}", &orientation);
    if (FAILED(result))
      result = metadata->GetMetadataByName(L"/ifd/{ushort=274}", &orientation);
    if (SUCCEEDED(result)) {
      if (orientation.vt == VT_UI2)
        rotate = orientation.uiVal;
      else if (orientation.vt == VT_UI4)
        rotate = orientation.ulVal;
    }
    PropVariantClear(&orientation);
  }
  auto transform =
      rotate == 2   ? WICBitmapTransformFlipHorizontal
      : rotate == 3 ? WICBitmapTransformRotate180
      : rotate == 4 ? WICBitmapTransformFlipVertical
      : rotate == 5
          ? WICBitmapTransformOptions(WICBitmapTransformRotate90 |
                                      WICBitmapTransformFlipHorizontal)
      : rotate == 6 ? WICBitmapTransformRotate90
      : rotate == 7
          ? WICBitmapTransformOptions(WICBitmapTransformRotate270 |
                                      WICBitmapTransformFlipHorizontal)
      : rotate == 8 ? WICBitmapTransformRotate270
                    : WICBitmapTransformRotate0;
  Microsoft::WRL::ComPtr<IWICBitmapFlipRotator> rotated;
  if (transform != WICBitmapTransformRotate0 &&
      SUCCEEDED(factory->CreateBitmapFlipRotator(rotated.GetAddressOf())) &&
      SUCCEEDED(rotated->Initialize(frame.Get(), transform)))
    rotated.As(&oriented);
  return scaled_bitmap(factory.Get(), oriented.Get(), maximum);
}
inline std::shared_ptr<Bitmap> scaled_bitmap(IWICImagingFactory *factory,
                                             IWICBitmapSource *source,
                                             int maximum, std::uint64_t limit) {
  Microsoft::WRL::ComPtr<IWICBitmapScaler> scaled;
  Microsoft::WRL::ComPtr<IWICFormatConverter> converted;
  UINT width = 0, height = 0;
  if (!source || FAILED(source->GetSize(&width, &height)) || !width || !height ||
      std::uint64_t(width) * height > limit)
    return {};
  double factor = std::min(1., double(maximum) / std::max(width, height));
  UINT w = std::max(1U, UINT(width * factor)),
       h = std::max(1U, UINT(height * factor));
  if (FAILED(factory->CreateBitmapScaler(scaled.GetAddressOf())) ||
      FAILED(scaled->Initialize(source, w, h,
                                WICBitmapInterpolationModeFant)) ||
      FAILED(factory->CreateFormatConverter(converted.GetAddressOf())) ||
      FAILED(converted->Initialize(scaled.Get(), GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom)))
    return {};
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = LONG(w);
  info.bmiHeader.biHeight = -LONG(h);
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void *bytes = nullptr;
  auto result = std::make_shared<Bitmap>();
  result->handle =
      CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bytes, nullptr, 0);
  if (!result->handle ||
      FAILED(converted->CopyPixels(nullptr, w * 4, w * h * 4,
                                   static_cast<BYTE *>(bytes))))
    return {};
  return result;
}
inline std::shared_ptr<Bitmap> thumbnail(const fs::path &path, int size = 160) {
  if (auto image = image_thumbnail(path, size))
    return image;
  IShellItemImageFactory *factory = nullptr;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                         IID_PPV_ARGS(&factory))))
    return image_thumbnail(path, size);
  auto out = std::make_shared<Bitmap>();
  auto ok =
      factory->GetImage(SIZE{size, size}, SIIGBF_RESIZETOFIT, &out->handle);
  factory->Release();
  BITMAP info{};
  if (SUCCEEDED(ok) && GetObjectW(out->handle, sizeof(info), &info) &&
      info.bmWidth > 1 && info.bmHeight > 1)
    return out;
  return {};
}
struct DropSource : IDropSource {
  ULONG refs = 1;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
    if (iid == IID_IUnknown || iid == IID_IDropSource) {
      *out = static_cast<IDropSource *>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override {
    auto n = --refs;
    if (!n)
      delete this;
    return n;
  }
  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape,
                                              DWORD keys) override {
    return escape                 ? DRAGDROP_S_CANCEL
           : !(keys & MK_LBUTTON) ? DRAGDROP_S_DROP
                                  : S_OK;
  }
  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override {
    return DRAGDROP_S_USEDEFAULTCURSORS;
  }
};
struct FormatEnum : IEnumFORMATETC {
  LONG refs = 1;
  ULONG index = 0;
  std::vector<FORMATETC> formats;
  explicit FormatEnum(std::vector<FORMATETC> values)
      : formats(std::move(values)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
    if (id == IID_IUnknown || id == IID_IEnumFORMATETC) {
      *out = static_cast<IEnumFORMATETC *>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refs);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    auto count = InterlockedDecrement(&refs);
    if (!count)
      delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Next(ULONG count, FORMATETC *out,
                                 ULONG *fetched) override {
    if (!out || (!fetched && count != 1))
      return E_POINTER;
    ULONG n = 0;
    while (n < count && index < formats.size())
      out[n++] = formats[index++];
    if (fetched)
      *fetched = n;
    return n == count ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Skip(ULONG count) override {
    auto before = index;
    index = std::min<ULONG>(index + count, ULONG(formats.size()));
    return index - before == count ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Reset() override {
    index = 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC **out) override {
    if (!out)
      return E_POINTER;
    auto copy = new FormatEnum(formats);
    copy->index = index;
    *out = copy;
    return S_OK;
  }
};
struct FileObject : IDataObject {
  LONG refs = 1;
  std::wstring path;
  CLIPFORMAT effect =
      CLIPFORMAT(RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT));
  explicit FileObject(std::wstring value) : path(std::move(value)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
    if (id == IID_IUnknown || id == IID_IDataObject) {
      *out = static_cast<IDataObject *>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refs);
  }
  ULONG STDMETHODCALLTYPE Release() override {
    auto count = InterlockedDecrement(&refs);
    if (!count)
      delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *format) override {
    if (!format)
      return E_POINTER;
    if (!(format->tymed & TYMED_HGLOBAL) ||
        format->dwAspect != DVASPECT_CONTENT || format->lindex != -1)
      return DV_E_FORMATETC;
    return format->cfFormat == CF_HDROP || format->cfFormat == CF_UNICODETEXT ||
                   format->cfFormat == effect
               ? S_OK
               : DV_E_FORMATETC;
  }
  HRESULT STDMETHODCALLTYPE GetData(FORMATETC *format,
                                    STGMEDIUM *out) override {
    if (!out)
      return E_POINTER;
    ZeroMemory(out, sizeof(*out));
    if (FAILED(QueryGetData(format)))
      return DV_E_FORMATETC;
    size_t bytes = format->cfFormat == CF_HDROP
                       ? sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t)
                   : format->cfFormat == effect
                       ? sizeof(DWORD)
                       : (path.size() + 1) * sizeof(wchar_t);
    auto memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!memory)
      return E_OUTOFMEMORY;
    auto raw = GlobalLock(memory);
    if (!raw) {
      GlobalFree(memory);
      return E_OUTOFMEMORY;
    }
    if (format->cfFormat == CF_HDROP) {
      auto drop = static_cast<DROPFILES *>(raw);
      drop->pFiles = sizeof(DROPFILES);
      drop->fWide = TRUE;
      memcpy(static_cast<char *>(raw) + sizeof(DROPFILES), path.c_str(),
             (path.size() + 1) * sizeof(wchar_t));
    } else if (format->cfFormat == effect)
      *static_cast<DWORD *>(raw) = DROPEFFECT_COPY;
    else
      memcpy(raw, path.c_str(), (path.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(memory);
    out->tymed = TYMED_HGLOBAL;
    out->hGlobal = memory;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override {
    return DATA_E_FORMATETC;
  }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *,
                                                  FORMATETC *out) override {
    if (!out)
      return E_POINTER;
    out->ptd = nullptr;
    return DATA_S_SAMEFORMATETC;
  }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC *, STGMEDIUM *, BOOL) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction,
                                          IEnumFORMATETC **out) override {
    if (!out)
      return E_POINTER;
    if (direction != DATADIR_GET)
      return E_NOTIMPL;
    *out = new FormatEnum(
        {FORMATETC{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
         FORMATETC{CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1,
                   TYMED_HGLOBAL},
         FORMATETC{effect, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}});
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *,
                                    DWORD *) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
};
inline IDataObject *object(const fs::path &path) {
  std::error_code error;
  if (!fs::exists(path, error))
    return nullptr;
  return new FileObject(fs::absolute(path).wstring());
}
inline void copy(const fs::path &path) {
  auto data = object(path);
  if (!data)
    throw std::runtime_error("Cannot copy this file.");
  auto ok = OleSetClipboard(data);
  if (SUCCEEDED(ok))
    OleFlushClipboard();
  data->Release();
  if (FAILED(ok))
    throw std::runtime_error("Clipboard is unavailable.");
}
inline bool copy_text_to_clipboard(HWND owner, const std::wstring &text) {
  if (!OpenClipboard(owner))
    return false;
  bool copied = false;
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  if (auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    if (auto destination = GlobalLock(memory)) {
      std::memcpy(destination, text.c_str(), bytes);
      GlobalUnlock(memory);
      copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
    }
    if (!copied)
      GlobalFree(memory);
  }
  CloseClipboard();
  return copied;
}

// Keep generated text and images in memory only. Explorer files are streamed
// from their original paths only after the user confirms the review.
struct BinClipboard {
  std::vector<fs::path> files;
  std::string bytes;
  std::wstring excerpt;
  std::shared_ptr<Bitmap> preview;

  static std::string block(UINT format) {
    auto handle = GetClipboardData(format);
    auto size = handle ? GlobalSize(handle) : 0;
    if (!size || size > 256u * 1024 * 1024)
      throw std::runtime_error("Cannot read this clipboard item.");
    std::string value(size, '\0');
    auto data = GlobalLock(handle);
    if (!data)
      throw std::runtime_error("Clipboard is unavailable.");
    std::memcpy(value.data(), data, size);
    GlobalUnlock(handle);
    return value;
  }

  void read(DWORD sequence) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    std::string png;
    {
      if (!OpenClipboard(nullptr))
        throw std::runtime_error("Clipboard is unavailable.");
      struct Close {
        ~Close() { CloseClipboard(); }
      } close;
      if (sequence != GetClipboardSequenceNumber())
        throw std::runtime_error("Clipboard changed. Try again.");
      if (auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP))) {
        auto count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        if (!count || count > 16)
          throw std::runtime_error("Copy 1–16 files.");
        for (UINT i = 0; i < count; ++i) {
          std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
          if (path.size() == 1 ||
              DragQueryFileW(drop, i, path.data(), UINT(path.size())) !=
                  path.size() - 1)
            throw std::runtime_error("Cannot read a copied file.");
          path.pop_back();
          files.emplace_back(path);
        }
      } else {
        auto format = RegisterClipboardFormatW(L"PNG");
        if (IsClipboardFormatAvailable(format))
          png = block(format);
        else if (auto image =
                     static_cast<HBITMAP>(GetClipboardData(CF_BITMAP))) {
          BITMAP info{};
          if (!GetObjectW(image, sizeof(info), &info) ||
              std::uint64_t(info.bmWidth) * info.bmHeight > 64000000 ||
              FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                      CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory))) ||
              FAILED(factory->CreateBitmapFromHBITMAP(
                  image, nullptr, WICBitmapIgnoreAlpha, &bitmap)))
            throw std::runtime_error("Cannot read the clipboard image.");
        } else if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
          auto raw = block(CF_UNICODETEXT);
          std::wstring text(raw.size() / sizeof(wchar_t), L'\0');
          std::memcpy(text.data(), raw.data(), text.size() * sizeof(wchar_t));
          auto end = text.find(L'\0');
          if (!end || end == std::wstring::npos)
            throw std::runtime_error("No text on the clipboard.");
          text.resize(end);
          excerpt = text.substr(0, 512);
          if (text.size() > excerpt.size()) {
            if (IS_HIGH_SURROGATE(excerpt.back()))
              excerpt.pop_back();
            excerpt += L"…";
          }
          bytes = utf8(text);
          if (bytes.empty())
            throw std::runtime_error("Cannot read the clipboard text.");
          files.emplace_back(L"clipboard.txt");
          return;
        } else
          throw std::runtime_error("Copy text, an image or files first.");
      }
    }

    if (!files.empty()) {
      for (const auto &path : files) {
        std::error_code ec;
        if (!path.is_absolute() || !fs::is_regular_file(path, ec))
          throw std::runtime_error("Copy only accessible files.");
      }
      return;
    }
    // Decode the registered PNG format when available to preserve alpha.
    // Windows also supplies CF_BITMAP for DIB and DIBV5 clipboard images.
    ComPtr<IWICStream> input;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    IWICBitmapSource *source = bitmap.Get();
    if (!png.empty()) {
      if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory))) ||
          FAILED(factory->CreateStream(&input)) ||
          FAILED(input->InitializeFromMemory(
              reinterpret_cast<BYTE *>(png.data()), DWORD(png.size()))) ||
          FAILED(factory->CreateDecoder(GUID_ContainerFormatPng, nullptr,
                                        &decoder)) ||
          FAILED(decoder->Initialize(input.Get(),
                                     WICDecodeMetadataCacheOnDemand)) ||
          FAILED(decoder->GetFrame(0, &frame)))
        throw std::runtime_error("Cannot read the clipboard image.");
      source = frame.Get();
    }
    preview = scaled_bitmap(factory.Get(), source, 440, 64000000);
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> output;
    STATSTG stat{};
    if (!preview || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr,
                                      &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&output, nullptr)) ||
        FAILED(output->Initialize(nullptr)) ||
        FAILED(output->WriteSource(source, nullptr)) ||
        FAILED(output->Commit()) || FAILED(encoder->Commit()) ||
        FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.HighPart ||
        !stat.cbSize.LowPart ||
        FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr)))
      throw std::runtime_error("Cannot prepare the clipboard image.");
    bytes.resize(stat.cbSize.LowPart);
    ULONG count = 0;
    if (FAILED(stream->Read(bytes.data(), ULONG(bytes.size()), &count)) ||
        count != bytes.size())
      throw std::runtime_error("Cannot read the prepared image.");
    files.emplace_back(L"clipboard.png");
  }
};

inline std::wstring decode_text(std::string text) {
  if (text.starts_with("\xef\xbb\xbf"))
    text.erase(0, 3);
  if (text.starts_with("\xff\xfe") || text.starts_with("\xfe\xff")) {
    bool little = text.starts_with("\xff\xfe");
    std::wstring decoded;
    decoded.reserve((text.size() - 2) / 2);
    for (size_t i = 2; i + 1 < text.size(); i += 2) {
      auto low = static_cast<unsigned char>(text[i + !little]);
      auto high = static_cast<unsigned char>(text[i + little]);
      decoded += wchar_t(low | (high << 8));
    }
    return decoded;
  }
  auto decoded = wide(text);
  if (decoded.empty() && !text.empty()) {
    int count = MultiByteToWideChar(CP_ACP, 0, text.data(), int(text.size()),
                                    nullptr, 0);
    decoded.resize(count);
    MultiByteToWideChar(CP_ACP, 0, text.data(), int(text.size()), decoded.data(),
                        count);
  }
  return decoded;
}
inline void drag(const fs::path &path) {
  auto data = object(path);
  if (!data)
    return;
  auto source = new DropSource;
  DWORD effect = 0;
  DoDragDrop(data, source, DROPEFFECT_COPY, &effect);
  source->Release();
  data->Release();
}
struct Prompt {
  bool done = false, ok = false;
  std::wstring value;
  HWND edit = nullptr;
};
inline std::optional<std::wstring> prompt(HWND owner, const std::wstring &title,
                                          const std::wstring &initial = {},
                                          bool password = false,
                                          bool multiline = false) {
  static const wchar_t name[] = L"KalwerValuePrompt";
  WNDCLASSW wc{};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = name;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  static HBRUSH background = CreateSolidBrush(RGB(8, 26, 24));
  wc.hbrBackground = background;
  wc.lpfnWndProc = +[](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT {
    auto p = reinterpret_cast<Prompt *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (m == WM_CREATE) {
      p = static_cast<Prompt *>(
          reinterpret_cast<CREATESTRUCTW *>(b)->lpCreateParams);
      SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
    }
    if (p && m == WM_COMMAND && (LOWORD(a) == IDOK || LOWORD(a) == IDCANCEL)) {
      p->ok = LOWORD(a) == IDOK;
      if (p->ok) {
        int n = GetWindowTextLengthW(p->edit);
        p->value.resize(n + 1);
        GetWindowTextW(p->edit, p->value.data(), n + 1);
        p->value.resize(n);
      }
      p->done = true;
      return 0;
    }
    if (p && m == WM_CLOSE) {
      p->done = true;
      return 0;
    }
    if (m == WM_CTLCOLOREDIT) {
      SetTextColor(reinterpret_cast<HDC>(a), RGB(140, 233, 179));
      SetBkColor(reinterpret_cast<HDC>(a), RGB(8, 26, 24));
      return static_cast<LRESULT>(GetClassLongPtrW(w, GCLP_HBRBACKGROUND));
    }
    return DefWindowProcW(w, m, a, b);
  };
  if (!GetClassInfoW(wc.hInstance, name, &wc))
    RegisterClassW(&wc);
  auto dpi = owner ? GetDpiForWindow(owner) : 96;
  if (!dpi)
    dpi = 96;
  auto px = [&](int n) { return MulDiv(n, dpi, 96); };
  Prompt p;
  auto window = CreateWindowExW(WS_EX_DLGMODALFRAME, name, title.c_str(),
                                WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0,
                                px(480), px(multiline ? 330 : 180), owner,
                                nullptr, GetModuleHandleW(nullptr), &p);
  if (!window)
    return {};
  RECT bounds{};
  GetWindowRect(owner, &bounds);
  SetWindowPos(window, nullptr, bounds.left + px(20), bounds.top + px(80), 0, 0,
               SWP_NOSIZE | SWP_NOZORDER);
  p.edit =
      CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", initial.c_str(),
                      WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                          (multiline ? ES_MULTILINE | ES_WANTRETURN |
                                           ES_AUTOVSCROLL | WS_VSCROLL
                                     : ES_AUTOHSCROLL) |
                          (password ? ES_PASSWORD : 0),
                      px(14), px(18), px(440), px(multiline ? 180 : 34), window,
                      reinterpret_cast<HMENU>(100), wc.hInstance, nullptr);
  SendMessageW(p.edit, EM_SETLIMITTEXT, password ? 64 : 65536, 0);
  CreateWindowW(L"BUTTON", L"OK",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, px(260),
                px(multiline ? 225 : 75), px(90), px(34), window,
                reinterpret_cast<HMENU>(IDOK), wc.hInstance, nullptr);
  CreateWindowW(L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                px(360), px(multiline ? 225 : 75), px(90), px(34), window,
                reinterpret_cast<HMENU>(IDCANCEL), wc.hInstance, nullptr);
  auto font =
      CreateFontW(-px(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Consolas");
  for (int id : {100, IDOK, IDCANCEL})
    SendMessageW(GetDlgItem(window, id), WM_SETFONT,
                 reinterpret_cast<WPARAM>(font), FALSE);
  EnableWindow(owner, FALSE);
  ShowWindow(window, SW_SHOW);
  SetFocus(p.edit);
  MSG message{};
  while (!p.done && GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.message == WM_KEYDOWN && message.wParam == 'A' &&
        (GetKeyState(VK_CONTROL) & 0x8000) && GetFocus() == p.edit) {
      SendMessageW(p.edit, EM_SETSEL, 0, -1);
      continue;
    }
    if (message.message == WM_KEYDOWN &&
        (message.wParam == VK_ESCAPE ||
         (message.wParam == VK_RETURN &&
          (!multiline || (GetKeyState(VK_CONTROL) & 0x8000))))) {
      SendMessageW(window, WM_COMMAND,
                   message.wParam == VK_RETURN ? IDOK : IDCANCEL, 0);
      continue;
    }
    if (!IsDialogMessageW(window, &message)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }
  DestroyWindow(window);
  DeleteObject(font);
  EnableWindow(owner, TRUE);
  SetForegroundWindow(owner);
  return p.ok ? std::optional<std::wstring>(p.value) : std::nullopt;
}
struct Entry {
  fs::path path;
  std::wstring name;
  bool folder = false;
  std::uint64_t date = 0, size = 0;
  std::string url, thumb, kind;
  bool bin_text = false;
  std::string meme_id;
};
inline void sort_entries(std::vector<Entry> &out, bool mixed) {
  std::stable_sort(out.begin(), out.end(), [mixed](auto &a, auto &b) {
    if (!mixed && a.folder != b.folder)
      return a.folder;
    if (a.date != b.date)
      return a.date > b.date;
    return lower(a.name) < lower(b.name);
  });
}
struct Hit {
  float x, y, w, h;
  std::function<void()> action;
};
struct Panel : std::enable_shared_from_this<Panel> {
  HWND owner = nullptr;
  bool incoming = false;
  std::vector<fs::path> shared_paths;
  std::shared_ptr<const BinClipboard> clipboard;
  std::atomic<bool> alive = true;
  std::string video_server, video_link;
  video_download::Options video_options;
  std::atomic<std::uint64_t> video_bytes{0};
  std::uint64_t displayed_video_bytes = 0;
  bool reload_requested = false;
  bool busy = false, preview = false, choosing = false, review = false,
       meme = false, preview_bin_text = false;
  std::string service, query, service_query, cat = "all", message;
  std::vector<std::string> categories;
  std::vector<Entry> entries;
  std::vector<size_t> visible;
  std::vector<fs::path> bookmarks;
  fs::path directory, selected, pending_file;
  int selection = 0, scroll = 0, next = -1, text_scroll = 0, text_lines = 0;
  std::uint64_t generation = 0;
  Http http;
  std::mutex mutex;
  std::deque<std::function<void(Panel &)>> completions;
  std::map<fs::path, std::shared_ptr<Bitmap>> bitmaps;
  std::set<fs::path> image_pending;
  unsigned image_active = 0;
  std::vector<Hit> hits;
  int hovered = -1, pressed = -1;
  bool animating = false;
  std::map<int, float> hover_amount;
  std::unique_ptr<Gif> animation;
  std::unique_ptr<kalwer::winmedia::Player> video;
  bool video_playing = false, video_failed = false, video_wanted = false,
       gif_limited_reported = false;
  std::wstring preview_text;
  std::map<fs::path, std::wstring> note_bodies;
  std::function<void()> changed, close, note_saved;
  ~Panel() { http.cancel(); }
  void shutdown() {
    alive = false;
    http.cancel();
    clipboard.reset();
    video.reset();
    animation.reset();
  }
  template <class Work, class Done> void run(Work work, Done done) {
    if (busy || !alive)
      return;
    busy = true;
    message = "Loading…";
    auto self = shared_from_this();
    auto serial = generation;
    std::thread([self, serial, work = std::move(work),
                 done = std::move(done)]() mutable {
      CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      try {
        auto result = work(self->http);
        std::lock_guard lock(self->mutex);
        self->completions.push_back([result = std::move(result),
                                     done = std::move(done),
                                     serial](Panel &p) mutable {
          p.busy = false;
          if (serial != p.generation)
            return;
          p.message.clear();
          done(p, std::move(result));
        });
      } catch (const std::exception &e) {
        auto error = std::string(e.what());
        std::lock_guard lock(self->mutex);
        self->completions.push_back([error, serial](Panel &p) {
          p.busy = false;
          if (serial == p.generation)
            p.message = error;
        });
      }
      CoUninitialize();
    }).detach();
  }
  static std::string video_token(Http& h, const std::string& server) {
    h.download_base = server;
    const auto cache = data() / ("download-cookie-" + hash(server));
    if (h.download_cookie.empty()) {
      std::string cookie;
      std::ifstream input(cache, std::ios::binary);
      if (std::getline(input, cookie) &&
          std::regex_match(cookie, std::regex(R"(kalwer_visitor=[a-f0-9]{32}\.[a-f0-9]{64})")))
        h.download_cookie = wide(cookie);
    }
    const auto reply = Json::parse(h.request(server+"session"));
    std::ofstream(cache, std::ios::binary | std::ios::trunc) << utf8(h.download_cookie);
    const auto token = reply.value("token", std::string{});
    if (token.size() != 64) throw std::runtime_error("Download server returned an invalid session.");
    return token;
  }

  static constexpr auto video_headers = "Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json\r\n";

  void check_video() {
    if (busy || video_link.empty()) return;
    video_options = {};
    video_bytes = 0;
    run([server=video_server, link=video_link](Http& h) {
      const auto token = video_token(h, server);
      const auto reply = Json::parse(h.request(server+"formats", "POST",
          video_download::parameters(token, link), video_headers));
      video_download::Options result;
      result.title = reply.value("title", std::string{});
      result.audio = reply.value("audio", false);
      for (const int height : reply.value("heights", std::vector<int>{}))
        if (height > 0 && height <= 1080) result.heights.push_back(height);
      return result;
    }, [](Panel& p, video_download::Options result) { p.video_options = std::move(result); });
    message = "Checking link…";
  }

  void edit_video() {
    if (busy) return;
    auto keep_alive = shared_from_this();
    auto value = prompt(owner, L"Video link", wide(video_link));
    if (!value || value->empty() || !alive) return;
    video_link = utf8(*value);
    check_video();
  }

  void save_video(int height) {
    if (busy) return;
    auto keep_alive = shared_from_this();
    const std::string kind = height ? "mp4" : "mp3";
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf()))))
      throw std::runtime_error("Could not open the save dialog.");
    const COMDLG_FILTERSPEC filter{height ? L"MP4 video" : L"MP3 audio", height ? L"*.mp4" : L"*.mp3"};
    dialog->SetFileTypes(1, &filter);
    dialog->SetDefaultExtension(height ? L"mp4" : L"mp3");
    dialog->SetFileName(wide(video_download::filename(video_options.title,kind)).c_str());
    DWORD flags = 0;
    if (SUCCEEDED(dialog->GetOptions(&flags)))
      dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    if (FAILED(dialog->Show(owner)) || !alive) return;
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR name = nullptr;
    if (FAILED(dialog->GetResult(item.GetAddressOf())) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)))
      throw std::runtime_error("Invalid download file path.");
    fs::path target(name);
    CoTaskMemFree(name);
    video_bytes = 0;
    run([this, server=video_server, link=video_link, target, kind, height](Http& h) {
      const auto token = video_token(h, server);
      GUID id{};
      wchar_t suffix[40]{};
      if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, suffix, 40))
        throw std::runtime_error("Could not create the download file.");
      const auto temporary = target.parent_path() / (std::wstring(L".kalwer-") + suffix + L".part");
      try {
        h.request(server+"download", "POST", video_download::parameters(token, link) +
          "&kind=" + kind + "&height=" + (height ? std::to_string(height) : ""), video_headers,
          {}, 8ULL*1024*1024*1024, {}, {}, temporary, &video_bytes,
          height ? L"video/mp4" : L"audio/mpeg");
        h.check();
        if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
          throw std::runtime_error("Could not save the download.");
      } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
      }
      return utf8(target.filename().wstring());
    }, [](Panel& p, std::string name) { p.message = "Saved " + name; });
    message = "Starting download…";
  }

  bool poll() {
    bool changed = false;
    const auto bytes = video_bytes.load();
    if (displayed_video_bytes != bytes) {
      displayed_video_bytes = bytes;
      if (busy && bytes) message = video_download::progress(bytes);
      changed = true;
    }
    if (animation) {
      if (animation->data->limited && !gif_limited_reported) {
        gif_limited_reported = true;
        message = "Large animation: use Open.";
        changed = true;
      }
      std::lock_guard lock(animation->data->mutex);
      if (animation->shown != animation->data->revision) {
        animation->shown = animation->data->revision;
        bitmaps[selected] = animation->data->frame;
        changed = true;
      }
    }
    if (video) {
      if (video_playing != video->state->playing ||
          video_failed != video->state->failed ||
          video_wanted != video->state->wanted) {
        video_playing = video->state->playing;
        video_failed = video->state->failed;
        video_wanted = video->state->wanted;
        if (video_failed)
          message = "Preview unavailable. Use Open.";
        changed = true;
      }
    }
    std::deque<std::function<void(Panel &)>> jobs;
    {
      std::lock_guard lock(mutex);
      jobs.swap(completions);
    }
    for (auto &job : jobs)
      if (alive)
        job(*this);
    if (!busy && reload_requested && alive) {
      reload_requested = false;
      fetch();
      changed = true;
    }
    return changed || !jobs.empty();
  }
  void filter() {
    visible.clear();
    auto needle = lower(wide(query));
    for (size_t i = 0; i < entries.size(); i++)
      if (lower(entries[i].name + (service == "notes"
                                       ? L" " + note_bodies[entries[i].path]
                                       : L""))
              .find(needle) != std::wstring::npos)
        visible.push_back(i);
    selection = 0;
    scroll = 0;
  }
  void save_places() {
    Json rows = Json::array();
    for (auto &p : bookmarks)
      rows.push_back(utf8(p.wstring()));
    atomic_save(data() / L"file-bookmarks.json", rows.dump());
  }
  void load_places() {
    try {
      for (auto &item : Json::parse(read(data() / L"file-bookmarks.json")))
        bookmarks.push_back(wide(item.get<std::string>()));
    } catch (...) {
      for (auto id :
           {&FOLDERID_Downloads, &FOLDERID_Desktop, &FOLDERID_Documents}) {
        auto path = known(*id);
        if (!path.empty())
          bookmarks.push_back(path);
      }
    }
  }
  void browse(fs::path path) {
    if (busy)
      return;
    if (path.empty())
      path = known(FOLDERID_Downloads);
    auto raw = path.wstring();
    if (raw.starts_with(L"~"))
      path = known(FOLDERID_Profile) /
             raw.substr(
                 raw.size() > 1 && (raw[1] == L'\\' || raw[1] == L'/') ? 2 : 1);
    wchar_t expanded[32768];
    if (ExpandEnvironmentStringsW(path.c_str(), expanded, 32768) > 0)
      path = expanded;
    std::error_code kind_error;
    pending_file.clear();
    if (fs::is_regular_file(path, kind_error)) {
      pending_file = path;
      path = path.parent_path();
    }
    ++generation;
    preview = review = false;
    directory = path;
    query.clear();
    run(
        [path](Http &http) {
          std::vector<Entry> out;
          std::error_code ec;
          for (fs::directory_iterator
                   it(path, fs::directory_options::skip_permission_denied, ec),
               end;
               it != end; it.increment(ec)) {
            http.check();
            if (ec)
              break;
            auto &e = *it;
            auto name = e.path().filename().wstring();
            if (name.empty() || name.front() == L'.')
              continue;
            auto attr = GetFileAttributesW(e.path().c_str());
            if (attr != INVALID_FILE_ATTRIBUTES &&
                (attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
              continue;
            Entry entry;
            entry.path = e.path();
            entry.name = name;
            entry.folder = e.is_directory(ec);
            auto time = e.last_write_time(ec);
            if (!ec)
              entry.date = (std::uint64_t(time.time_since_epoch().count()) ^
                            (1ULL << 63));
            out.push_back(std::move(entry));
          }
          if (ec)
            throw std::runtime_error("Cannot open this folder.");
          sort_entries(out, downloads(path));
          return out;
        },
        [](Panel &p, std::vector<Entry> rows) {
          p.entries = std::move(rows);
          p.filter();
          if (!p.pending_file.empty()) {
            auto path = p.pending_file;
            p.pending_file.clear();
            p.show(path);
          }
        });
  }
  void fetch(bool more = false) {
    if (service == "notes") {
      notes_fetch();
      return;
    }
    if (busy) {
      if (!more)
        reload_requested = true;
      return;
    }
    preview = review = false;
    auto mode = service, q = query, c = cat;
    int offset = more ? next : 0;
    if (!more) {
      ++generation;
      entries.clear();
      visible.clear();
      scroll = 0;
      selection = 0;
    }
    run(
        [mode, q, c, offset](Http &h) {
          return mode == "memes"
                     ? winservices::memes(h, q, c, offset)
                     : Json::parse(h.request("https://bin.aridlin.pl/items"));
        },
        [more](Panel &p, Json page) {
          auto rows = p.meme ? page.at("items") : page;
          if (p.meme) {
            p.categories =
                page.at("categories").get<std::vector<std::string>>();
            p.next = page["next"].is_null() ? -1 : page["next"].get<int>();
          } else
            p.next = -1;
          for (auto &row : rows) {
            Entry e;
            e.name = wide(row.value("name", "file"));
            e.url = media(row.at("url").get<std::string>(), p.meme);
            e.thumb = row.value("thumbnail", "");
            e.kind = row.value("kind", row.value("mime", "file"));
            if (p.meme)
              e.meme_id = row.value("id", "");
            e.bin_text = !p.meme &&
                         row.value("text", e.kind == "text" ||
                                               e.kind.starts_with("text/"));
            e.date = row.value("mtime", std::uint64_t(0));
            e.size = row.value("size", std::uint64_t(0));
            e.path = cached_path(e.url, utf8(e.name));
            p.entries.push_back(std::move(e));
          }
          int previous = p.scroll, selection = p.selection;
          p.filter();
          if (more) {
            p.scroll = previous;
            p.selection = selection;
          }
        });
  }
  void get_image(const Entry &e) {
    if (!alive)
      return;
    if (e.kind == "note")
      return;
    if (bitmaps.contains(e.path) || image_pending.contains(e.path) ||
        image_active >= 2 || e.folder)
      return;
    auto self = shared_from_this();
    auto item = e;
    image_pending.insert(e.path);
    ++image_active;
    std::thread([self, item] {
      CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      std::shared_ptr<Bitmap> bitmap;
      try {
        fs::path path = item.path;
        if (!fs::exists(path) && !item.thumb.empty()) {
          Http client;
          if (!self->alive)
            throw std::runtime_error("Closed");
          if (self->meme && item.kind == "video")
            path = download(client, item.url, utf8(item.name), 24 * 1024 * 1024);
          else
            path = download(client, media(item.thumb, self->meme),
                            "thumbnail.jpg", 8 * 1024 * 1024);
        }
        if (fs::exists(path))
          bitmap = thumbnail(path);
      } catch (...) {
      }
      std::lock_guard lock(self->mutex);
      self->completions.push_back([path = item.path, bitmap](Panel &p) {
        p.image_pending.erase(path);
        --p.image_active;
        if (p.bitmaps.size() >= 64)
          p.bitmaps.erase(p.bitmaps.begin());
        p.bitmaps[path] = bitmap;
      });
      CoUninitialize();
    }).detach();
  }
  void open_index() {
    if (busy || visible.empty())
      return;
    auto item =
        entries[visible[std::clamp(selection, 0, int(visible.size()) - 1)]];
    if (item.kind == "note") {
      selected = item.path;
      preview = true;
      preview_text = note_bodies[item.path];
      return;
    }
    if (item.folder) {
      browse(item.path);
      return;
    }
    if (choosing) {
      selected = item.path;
      review = true;
      preview = false;
      return;
    }
    bool bin_text = item.bin_text;
    if (!fs::exists(item.path) && !item.url.empty()) {
      run(
          [item](Http &h) {
            return download(h, item.url, utf8(item.name), 1073741824);
          },
          [bin_text](Panel &p, fs::path path) { p.show(path, bin_text); });
      return;
    }
    show(item.path, bin_text);
  }
  void show(fs::path path, bool bin_text = false) {
    video.reset();
    animation.reset();
    gif_limited_reported = false;
    selected = path;
    preview = true;
    preview_bin_text = bin_text;
    review = false;
    preview_text.clear();
    text_scroll = 0;
    auto ext = lower(path.extension().wstring());
    if (ext == L".gif" && fs::file_size(path) <= 16 * 1024 * 1024)
      animation = std::make_unique<Gif>(path);
    if (ext == L".mp4" || ext == L".webm" || ext == L".mov" || ext == L".avi" ||
        ext == L".mkv" || ext == L".mp3" || ext == L".wav")
      video = std::make_unique<kalwer::winmedia::Player>(owner, path);
    if (bin_text || ext == L".txt" || ext == L".md" || ext == L".json" ||
        ext == L".csv" || ext == L".log") {
      std::ifstream in(path, std::ios::binary);
      std::string text(65536, ' ');
      in.read(text.data(), text.size());
      text.resize(size_t(in.gcount()));
      preview_text = decode_text(std::move(text));
    } else {
      run([path](Http &) { return thumbnail(path, 1280); },
          [path](Panel &p, std::shared_ptr<Bitmap> bitmap) {
            if (p.selected == path)
              p.bitmaps[path] = std::move(bitmap);
          });
    }
  }
  void back() {
    if (clipboard) {
      if (busy) {
        close();
      } else {
        clipboard.reset();
        review = false;
        message.clear();
      }
      return;
    }
    if (incoming && !preview && !review) {
      close();
      return;
    }
    if (preview || review) {
      ++generation;
      if (!shared_paths.empty() && review) {
        incoming = true;
        service.clear();
        meme = false;
      }
      video.reset();
      animation.reset();
      preview = review = false;
      return;
    }
    if (busy)
      return;
    if (choosing) {
      choosing = false;
      query = service_query;
      fetch();
      return;
    }
    if (service.empty()) {
      auto parent = directory.parent_path();
      if (parent != directory)
        browse(parent);
    } else
      close();
  }
  void copy_bin_text(fs::path path, std::string url = {}, std::string name = {}) {
    run(
        [path, url, name](Http &h) {
          auto file = !url.empty() ? download(h, url, name, 1073741824) : path;
          std::ifstream in(file, std::ios::binary | std::ios::ate);
          auto size = in.tellg();
          if (size < 0 || size > 1073741824)
            throw std::runtime_error("Could not read this text.");
          std::string text(static_cast<size_t>(size), '\0');
          in.seekg(0);
          if (!in.read(text.data(), text.size()))
            throw std::runtime_error("Could not read this text.");
          return decode_text(std::move(text));
        },
        [](Panel &p, std::wstring text) {
          p.message = copy_text_to_clipboard(p.owner, text)
                          ? "Copied."
                          : "Clipboard is unavailable.";
        });
  }
  const Entry *selected_meme() const {
    if (!meme || review || choosing)
      return nullptr;
    if (!preview)
      return visible.empty() ? nullptr : &entries[visible[selection]];
    auto item = std::find_if(entries.begin(), entries.end(), [&](const Entry &entry) {
      return entry.path == selected;
    });
    return item == entries.end() ? nullptr : &*item;
  }
  void share_meme_link() {
    if (auto item = selected_meme()) {
      auto uri = wide("mailto:?body=" + encode(item->url));
      if (reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", uri.c_str(),
                                                  nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        message = "Could not open your email app.";
    }
  }
  void copy_meme_image() {
    if (!preview || busy)
      return;
    run(
        [path = selected](Http &) {
          auto bitmap = image_thumbnail(path, (std::numeric_limits<int>::max)());
          if (!bitmap)
            throw std::runtime_error("Could not copy this image.");
          return bitmap;
        },
        [](Panel &p, std::shared_ptr<Bitmap> bitmap) {
          bool copied = false;
          if (OpenClipboard(p.owner)) {
            copied = EmptyClipboard() && SetClipboardData(CF_BITMAP, bitmap->handle);
            if (copied)
              bitmap->handle = nullptr;
            CloseClipboard();
          }
          p.message = copied ? "Copied." : "Clipboard is unavailable.";
        });
  }
  void copy_selected() {
    if (busy)
      return;
    if (auto item = selected_meme()) {
      if (!copy_text_to_clipboard(owner, wide(item->url))) {
        message = "Clipboard is unavailable.";
        return;
      }
      message = "Copied.";
      struct CopyEvent {
        std::weak_ptr<Panel> panel;
        std::string id;
      };
      auto event = new CopyEvent{weak_from_this(), item->meme_id};
      if (!TrySubmitThreadpoolCallback(
              [](PTP_CALLBACK_INSTANCE, void *data) {
                std::unique_ptr<CopyEvent> event(static_cast<CopyEvent *>(data));
                try {
                  Http http;
                  count_meme_copy(http, event->id);
                } catch (const std::exception &) {
                  if (auto panel = event->panel.lock()) {
                    std::lock_guard lock(panel->mutex);
                    panel->completions.push_back([](Panel &p) {
                      p.message = "Copied. Popularity could not be updated.";
                    });
                  }
                }
              },
              event, nullptr)) {
        delete event;
        message = "Copied. Popularity could not be updated.";
      }
      return;
    }
    if (service == "notes" && preview) {
      copy_text_to_clipboard(owner, preview_text);
      return;
    }
    if (preview && preview_bin_text) {
      copy_bin_text(selected);
      return;
    }
    if (preview || review) {
      copy(selected);
      return;
    }
    if (visible.empty())
      return;
    auto item = entries[visible[selection]];
    if (item.bin_text) {
      copy_bin_text(item.path, item.url, utf8(item.name));
      return;
    }
    if (!fs::exists(item.path) && !item.url.empty()) {
      run(
          [item](Http &h) {
            return download(h, item.url, utf8(item.name), 1073741824);
          },
          [](Panel &p, fs::path path) {
            copy(path);
            p.message = "Copied.";
          });
    } else {
      copy(item.path);
      message = "Copied.";
    }
  }
  inline Json notes_request(Http &h, const std::string &action,
                            const Json &body = Json()) {
    auto reply = Json::parse(h.request(
        "https://notes.aridlin.pl/api.php?action=" + action,
        body.is_null() ? "GET" : "POST", body.is_null() ? "" : body.dump(),
        body.is_null() ? "" : "Content-Type: application/json\r\n"));
    if (!reply.value("ok", false)) {
      auto error = reply.value("error", "Request failed.");
      if (error == "authentication_required")
        error = "Sign in using Login.";
      throw std::runtime_error(error);
    }
    return reply;
  }
  void notes_fetch(const kalwer::notes::Command &command = {"read", "", true,
                                                            false},
                   const std::string &username = {},
                   const std::string &password = {}) {
    if (busy)
      return;
    ++generation;
    preview = review = false;
    query = command.listing ? command.text : "";
    run(
        [command, username, password](Http &h) {
          if (h.cookies[L"notes.aridlin.pl"].empty())
            h.cookies[L"notes.aridlin.pl"] =
                wide(secret(L"notes-session.dpapi"));
          auto request = [&](const std::string &action,
                             const Json &body = Json()) {
            auto reply = Json::parse(h.request(
                "https://notes.aridlin.pl/api.php?action=" + action,
                body.is_null() ? "GET" : "POST",
                body.is_null() ? "" : body.dump(),
                body.is_null() ? "" : "Content-Type: application/json\r\n"));
            if (!reply.value("ok", false))
              throw std::runtime_error(
                  reply.value("error", "Notes request failed."));
            return reply;
          };
          auto session = request("session");
          auto csrf = session.value("csrf", "");
          if (command.name == "login") {
            request("login", {{"csrf", csrf},
                              {"username", username},
                              {"password", password}});
            secret(L"notes-session.dpapi",
                   utf8(h.cookies[L"notes.aridlin.pl"]));
            session = request("session");
          }
          if (!session.value("authenticated", false))
            throw std::runtime_error("Sign in with Login or *login.");
          if (command.name == "logout") {
            request("logout", {{"csrf", csrf}});
            secret(L"notes-session.dpapi", "");
            return Json::array();
          }
          if (command.save) {
            auto type = command.name == "task"   ? "checklist"
                        : command.name == "idea" ? "project"
                                                 : "markdown";
            auto life = command.name == "soon" || command.name == "someday" ||
                                command.name == "disposable"
                            ? command.name
                            : "reference";
            Json content =
                command.name == "task"
                    ? Json{{"items", Json::array({Json{{"text", command.text},
                                                       {"done", false}}})}}
                : command.name == "idea"
                    ? Json{{"idea", command.text}, {"stage", "captured"}}
                    : Json{{"markdown", command.text}};
            auto saved = request("save-note", {{"csrf", csrf},
                                               {"type", type},
                                               {"lifecycle", life},
                                               {"content", content}});
            if (!saved.contains("note") ||
                saved["note"].value("id", "").empty())
              throw std::runtime_error(
                  "Save not confirmed. Check *read before retrying.");
            return Json::array({saved["note"]});
          }
          auto rows = request("bootstrap").at("notes");
          Json filtered = Json::array();
          for (auto &n : rows) {
            if (n.value("status", "") == "archived" ||
                n.value("status", "") == "abandoned")
              continue;
            bool matches =
                command.name == "read" || command.name == "sync" ||
                command.name == "login" ||
                (command.name == "task" &&
                 n.value("type", "") == "checklist") ||
                (command.name == "idea" && n.value("type", "") == "project") ||
                n.value("lifecycle", "") == command.name;
            if (matches)
              filtered.push_back(n);
          }
          return filtered;
        },
        [saved = command.save,
         signed_out = command.name == "logout"](Panel &p, Json rows) {
          p.entries.clear();
          p.note_bodies.clear();
          for (auto &n : rows) {
            Entry e;
            auto id = n.value("id", "");
            e.path = wide(id);
            e.kind = "note";
            std::string body;
            if (n.contains("content") && n["content"].is_object()) {
              auto &c = n["content"];
              for (auto key : {"markdown", "text", "idea", "next_action",
                               "caption", "filename"})
                if (c.contains(key) && c[key].is_string()) {
                  if (!body.empty())
                    body += "\n\n";
                  body += c[key].get<std::string>();
                }
              if (c.contains("items") && c["items"].is_array())
                for (auto &item : c["items"])
                  body += (item.value("done", false) ? "[x] " : "[ ] ") +
                          item.value("text", "") + "\n";
            }
            e.name = wide(n.value("title", body.substr(0, body.find('\n'))));
            if (e.name.empty())
              e.name = L"Untitled note";
            p.note_bodies[e.path] = wide(body);
            p.entries.push_back(std::move(e));
          }
          p.filter();
          if (p.entries.empty())
            p.message = "No notes.";
          if (saved) {
            p.message = "Saved.";
            if (p.note_saved)
              p.note_saved();
          }
          if (signed_out)
            p.message = "Signed out.";
        });
  }
  void notes_login() {
    if (busy)
      return;
    auto user = prompt(owner, L"Notes username");
    if (!user)
      return;
    auto pass = prompt(owner, L"Notes password", {}, true);
    if (!pass)
      return;
    notes_fetch({"login", ""}, utf8(*user), utf8(*pass));
  }

  void paste_bin() {
    if (service != "binup" || busy || preview || review || !shared_paths.empty())
      return;
    run(
        [sequence = GetClipboardSequenceNumber()](Http &) {
          auto clip = std::make_shared<BinClipboard>();
          clip->read(sequence);
          return clip;
        },
        [](Panel &p, std::shared_ptr<BinClipboard> clip) {
          p.clipboard = std::move(clip);
          p.review = true;
        });
    message = "Reading clipboard…";
  }
  void upload() {
    if (busy || (!clipboard && selected.empty()))
      return;
    auto file = selected;
    auto files =
        shared_paths.empty() ? std::vector<fs::path>{file} : shared_paths;
    auto c = cat == "all" ? (categories.empty() ? "image" : categories.front())
                          : cat;
    auto name = utf8(file.stem().wstring());
    if (meme && files.size() == 1) {
      auto title = prompt(owner, L"Name", file.stem().wstring());
      if (!title)
        return;
      name = utf8(*title);
    }
    auto m = meme;
    run(
        [files, c, name, m, clip = clipboard](Http &h) {
          if (clip)
            return upload_bin(h, clip->files, clip->bytes);
          if (!m)
            return upload_bin(h, files);
          std::string links;
          for (auto &path : files) {
            if (!links.empty())
              links += '\n';
            links += upload_meme(
                h, path, c,
                files.size() == 1 ? name : utf8(path.stem().wstring()));
          }
          return links;
        },
        [](Panel &p, std::string link) {
          auto copied = copy_text_to_clipboard(p.owner, wide(link));
          p.clipboard.reset();
          p.choosing = p.review = false;
          p.shared_paths.clear();
          p.query.clear();
          p.fetch();
          p.message = copied ? "Uploaded. Link copied." : "Uploaded.";
        });
    message = "Uploading…";
  }
  void places_menu() {
    if (busy)
      return;
    auto menu = CreatePopupMenu();
    for (size_t i = 0; i < bookmarks.size(); i++)
      AppendMenuW(menu, MF_STRING, UINT_PTR(i + 1),
                  bookmarks[i].wstring().c_str());
    POINT point{};
    GetCursorPos(&point);
    auto id = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x,
                               point.y, owner, nullptr);
    DestroyMenu(menu);
    if (id > 0 && id <= bookmarks.size())
      browse(bookmarks[id - 1]);
  }
  void category_menu() {
    if (busy)
      return;
    auto menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"All categories");
    for (size_t i = 0; i < categories.size(); i++)
      AppendMenuW(menu, MF_STRING, UINT_PTR(i + 2),
                  wide(categories[i]).c_str());
    POINT point{};
    GetCursorPos(&point);
    auto id = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x,
                               point.y, owner, nullptr);
    DestroyMenu(menu);
    if (!id)
      return;
    cat = id == 1 ? "all" : categories[id - 2];
    if (!review)
      fetch();
  }
  void change_query() {
    auto value = prompt(owner, L"Search", wide(query));
    if (!value)
      return;
    query = utf8(*value);
    if (service.empty() || choosing || service == "notes")
      filter();
    else
      fetch();
  }
  void key() {
    auto value = prompt(owner, L"Private Memes upload key", {}, true);
    if (!value)
      return;
    auto text = utf8(*value);
    if (!std::regex_match(text, std::regex("[a-f0-9]{64}"))) {
      message = "Enter a valid 64-character key.";
      return;
    }
    secret(L"memes-upload-key.dpapi", text);
    message = "Key saved.";
  }
  void click(float x, float y, bool twice) {
    try {
      for (auto &h : hits)
        if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) {
          pressed = int(&h - hits.data());
          return;
        }
      if (preview || review)
        return;
      if (x < 0 || x > 440 || y < 112 || y >= 472)
        return;
      int index = scroll + int((y - 112) / 108) * 4 + int(x / 110);
      if (index >= 0 && index < int(visible.size())) {
        selection = index;
        if (twice)
          open_index();
      }
    } catch (const std::exception &e) {
      message = e.what();
    }
  }
  void release(float x, float y) {
    if (pressed < 0)
      return;
    auto index = pressed;
    pressed = -1;
    if (index >= int(hits.size()))
      return;
    auto hit = hits[index];
    if (x >= hit.x && x < hit.x + hit.w && y >= hit.y && y < hit.y + hit.h)
      try {
        hit.action();
      } catch (const std::exception &e) {
        message = e.what();
      }
  }
  void hover(float x, float y) {
    hovered = -1;
    for (size_t i = 0; i < hits.size(); i++) {
      auto &h = hits[i];
      if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) {
        hovered = int(i);
        break;
      }
    }
  }
  void wheel(int delta) {
    if (preview && !preview_text.empty()) {
      text_scroll = std::clamp(text_scroll + (delta < 0 ? 3 : -3), 0,
                               std::max(0, text_lines - 18));
      return;
    }
    if (preview || review)
      return;
    scroll = std::clamp(scroll + (delta < 0 ? 4 : -4), 0,
                        std::max(0, ((int(visible.size()) - 1) / 4 - 2) * 4));
    if (service.size() && !choosing && delta < 0 &&
        scroll + 16 >= int(visible.size()) && next >= 0)
      fetch(true);
  }
  bool keydown(UINT key, bool control) {
    try {
      if (clipboard) {
        if (key == VK_ESCAPE || key == VK_BACK)
          back();
        else if (key == VK_RETURN)
          upload();
        return true;
      }
      if (service == "video-download") {
        if (key == VK_ESCAPE) close();
        else if (!busy && (key == VK_RETURN || (control && key == 'L'))) edit_video();
        return true;
      }
      if (key == VK_ESCAPE) {
        if (preview || review || choosing)
          back();
        else
          close();
      } else if (control && key == 'V')
        paste_bin();
      else if (control && key == 'C')
        copy_selected();
      else if (control && key == 'L' && (service.empty() || choosing)) {
        auto value = prompt(owner, L"Folder", directory.wstring());
        if (value)
          browse(*value);
      } else if (control && (key == 'F' || key == 'L'))
        change_query();
      else if (key == VK_BACK)
        back();
      else if (key == VK_SPACE && preview) {
        if (video)
          video->toggle();
        else if (animation)
          animation->data->paused = !animation->data->paused;
      } else if (key == VK_RETURN && !preview && !review)
        open_index();
      else if (key == VK_RETURN && review)
        upload();
      else if (key == VK_F5) {
        if (service.empty() || choosing)
          browse(directory);
        else
          fetch();
      } else if (!visible.empty() && !preview && !review) {
        int step = key == VK_LEFT    ? -1
                   : key == VK_RIGHT ? 1
                   : key == VK_UP    ? -4
                   : key == VK_DOWN  ? 4
                   : key == VK_NEXT  ? 12
                   : key == VK_PRIOR ? -12
                                     : 0;
        selection = std::clamp(selection + step, 0, int(visible.size()) - 1);
        if (selection < scroll)
          scroll = (selection / 4) * 4;
        if (selection >= scroll + 12)
          scroll = (selection / 4 - 2) * 4;
      }
      return true;
    } catch (const std::exception &e) {
      message = e.what();
      return true;
    }
  }
};
} // namespace kalwer::winfiles
