#include "desktop_backdrop.h"

#include "../log.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace atrium {

namespace {

constexpr DWORD kWallpaperPollMs = 3000;

std::wstring TranscodedWallpaper()
{
    PWSTR roaming = nullptr;
    std::wstring p;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)))
        p = std::wstring(roaming) + L"\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
    CoTaskMemFree(roaming);
    return p;
}

std::wstring FileStamp(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
        return L"-";
    return std::to_wstring(a.ftLastWriteTime.dwLowDateTime) + L"." + std::to_wstring(a.nFileSizeLow);
}

struct WallpaperScreen {
    RECT rect;
    std::wstring path;
};

std::vector<WallpaperScreen> QueryWallpaperScreens(IDesktopWallpaper* dw)
{
    std::vector<WallpaperScreen> screens;
    UINT n = 0;
    dw->GetMonitorDevicePathCount(&n);
    for (UINT i = 0; i < n; ++i) {
        LPWSTR id = nullptr, path = nullptr;
        RECT r{};
        if (SUCCEEDED(dw->GetMonitorDevicePathAt(i, &id)) && SUCCEEDED(dw->GetMonitorRECT(id, &r)) && r.right > r.left) {
            dw->GetWallpaper(id, &path);
            std::wstring p = path ? path : L"";
            if (p.empty() || GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES)
                p = TranscodedWallpaper(); // the picture Windows shows (Spotlight, a file moved away)
            screens.push_back({r, p});
        }
        CoTaskMemFree(id);
        CoTaskMemFree(path);
    }
    return screens;
}

std::wstring BuildWallpaperSignature(DESKTOP_WALLPAPER_POSITION pos, COLORREF bg, const RECT& virt, const std::vector<WallpaperScreen>& screens)
{
    std::wstring sig = std::to_wstring(int(pos)) + L"|" + std::to_wstring(bg) + L"|" + std::to_wstring(virt.left) + L"," + std::to_wstring(virt.top) + L"," +
                       std::to_wstring(virt.right) + L"," + std::to_wstring(virt.bottom);
    for (const WallpaperScreen& s : screens)
        sig += L"|" + std::to_wstring(s.rect.left) + L"," + std::to_wstring(s.rect.top) + L"," + std::to_wstring(s.rect.right) + L"," +
               std::to_wstring(s.rect.bottom) + L":" + s.path + L"@" + FileStamp(s.path);
    return sig;
}

// One monitor's wallpaper as Windows lays it out, drawn into `canvas` (BGRA, width x height) at
// `target` (canvas px). Explorer's monitor rects can lag a display change: what falls off the canvas is left out.
bool Place(IWICImagingFactory* wic, const std::wstring& path, RECT target, DESKTOP_WALLPAPER_POSITION pos, uint8_t* canvas, int width, int height)
{
    const int stride = width * 4;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put())) ||
        FAILED(decoder->GetFrame(0, frame.put())) || FAILED(wic->CreateFormatConverter(converter.put())) ||
        FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return false;
    UINT iw = 0, ih = 0;
    converter->GetSize(&iw, &ih);
    int tw = target.right - target.left, th = target.bottom - target.top;
    if (!iw || !ih || tw <= 0 || th <= 0)
        return false;
    double sx = 1, sy = 1;
    switch (pos) {
    case DWPOS_FILL:
    case DWPOS_SPAN: sx = sy = std::max(double(tw) / iw, double(th) / ih); break;
    case DWPOS_FIT: sx = sy = std::min(double(tw) / iw, double(th) / ih); break;
    case DWPOS_STRETCH:
        sx = double(tw) / iw;
        sy = double(th) / ih;
        break;
    default: // centre, tile: the picture's own size
        break;
    }
    UINT sw = std::max(1u, UINT(std::lround(iw * sx))), sh = std::max(1u, UINT(std::lround(ih * sy)));
    winrt::com_ptr<IWICBitmapSource> source = converter.as<IWICBitmapSource>();
    if (sw != iw || sh != ih) {
        winrt::com_ptr<IWICBitmapScaler> scaler;
        if (FAILED(wic->CreateBitmapScaler(scaler.put())) || FAILED(scaler->Initialize(converter.get(), sw, sh, WICBitmapInterpolationModeHighQualityCubic)))
            return false;
        source = scaler.as<IWICBitmapSource>();
    }
    // Copies the picture placed at (dx, dy) of the target, clipped to it.
    auto blit = [&](int dx, int dy) {
        int x0 = std::max({0, dx, int(-target.left)}), y0 = std::max({0, dy, int(-target.top)});
        int x1 = std::min({tw, dx + int(sw), width - int(target.left)}), y1 = std::min({th, dy + int(sh), height - int(target.top)});
        if (x1 <= x0 || y1 <= y0)
            return true;
        WICRect rc{x0 - dx, y0 - dy, x1 - x0, y1 - y0};
        uint8_t* at = canvas + size_t(target.top + y0) * size_t(stride) + size_t(target.left + x0) * 4;
        return SUCCEEDED(source->CopyPixels(&rc, UINT(stride), UINT(size_t(stride) * size_t(y1 - y0 - 1) + size_t(x1 - x0) * 4), at));
    };
    if (pos == DWPOS_TILE) {
        for (int y = 0; y < th; y += int(sh))
            for (int x = 0; x < tw; x += int(sw))
                if (!blit(x, y))
                    return false;
        return true;
    }
    return blit((tw - int(sw)) / 2, (th - int(sh)) / 2);
}

// A picture WIC cannot read (a format without its codec, a slideshow's file mid-change): fall back
// to the copy Windows made of it for the desktop.
bool PlaceWithFallback(IWICImagingFactory* wic, const std::wstring& path, RECT target, DESKTOP_WALLPAPER_POSITION pos, uint8_t* canvas, int width, int height)
{
    if (Place(wic, path, target, pos, canvas, width, height))
        return true;
    const std::wstring transcoded = TranscodedWallpaper();
    return path != transcoded && Place(wic, transcoded, target, pos, canvas, width, height);
}

bool ComposeWallpaperData(IDesktopWallpaper* dw, IWICImagingFactory* wic, HANDLE stopEvent, std::wstring& composed, bool& composedOnce, int& outWidth,
                          int& outHeight, POINT& outOrigin, std::vector<uint8_t>& outPixels, bool& wallpaperInterfaceFailed)
{
    wallpaperInterfaceFailed = false;
    if (!dw || !wic)
        return false;
    DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL;
    COLORREF bg = 0;
    if (FAILED(dw->GetPosition(&pos)) || FAILED(dw->GetBackgroundColor(&bg))) {
        wallpaperInterfaceFailed = true;
        return false;
    }
    const std::vector<WallpaperScreen> screens = QueryWallpaperScreens(dw);
    RECT virt{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    virt.right = virt.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virt.bottom = virt.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    const std::wstring sig = BuildWallpaperSignature(pos, bg, virt, screens);
    if (sig == composed)
        return false;
    outWidth = virt.right - virt.left;
    outHeight = virt.bottom - virt.top;
    outOrigin = POINT{virt.left, virt.top};
    if (outWidth <= 0 || outHeight <= 0)
        return false;
    if (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0)
        return false;
    outPixels.resize(size_t(outWidth) * size_t(outHeight) * 4);
    for (size_t i = 0; i < outPixels.size(); i += 4) {
        outPixels[i] = GetBValue(bg);
        outPixels[i + 1] = GetGValue(bg);
        outPixels[i + 2] = GetRValue(bg);
        outPixels[i + 3] = 255;
    }
    bool ok = true;
    auto local = [&](RECT r) { return RECT{r.left - virt.left, r.top - virt.top, r.right - virt.left, r.bottom - virt.top}; };
    if (pos == DWPOS_SPAN && !screens.empty()) {
        ok = PlaceWithFallback(wic, screens[0].path, local(virt), pos, outPixels.data(), outWidth, outHeight);
    } else {
        for (const WallpaperScreen& s : screens) {
            if (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0)
                return false;
            ok &= PlaceWithFallback(wic, s.path, local(s.rect), pos, outPixels.data(), outWidth, outHeight);
        }
    }
    if (!ok && composedOnce) {
        Log(L"render: a wallpaper could not be read; the last picture stays");
        composed = sig;
        return false;
    }
    for (size_t i = 3; i < outPixels.size(); i += 4)
        outPixels[i] = 255; // opaque, as the desktop is
    composed = sig;
    composedOnce = true;
    Log(L"render: wallpaper composed %dx%d (%zu screens, position %d)%s", outWidth, outHeight, screens.size(), int(pos),
        ok ? L"" : L", a picture could not be read");
    return true;
}

} // namespace

void DesktopBackdrop::UploadWallpaperPicture(std::unique_ptr<Picture> pic)
{
    if (!pic || pic->width <= 0 || pic->height <= 0 || pic->pixels.size() < size_t(pic->width) * size_t(pic->height) * 4)
        return;
    D3D11_TEXTURE2D_DESC d{};
    if (texture_)
        texture_->GetDesc(&d);
    if (!texture_ || int(d.Width) != pic->width || int(d.Height) != pic->height) {
        texture_ = nullptr;
        D3D11_TEXTURE2D_DESC nd{UINT(pic->width), UINT(pic->height), 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, 0, 0, 0};
        if (FAILED(gpu_.device->CreateTexture2D(&nd, nullptr, texture_.put())))
            return;
    }
    gpu_.context->UpdateSubresource(texture_.get(), 0, nullptr, pic->pixels.data(), UINT(pic->width * 4), 0);
    origin_ = pic->origin;
    // Release the temporary CPU buffer immediately after GPU upload; device recovery recreates
    // DesktopBackdrop and recomposes from disk if needed.
    pic.reset();
    ++version_;
    Changed(RECT{LONG_MIN / 2, LONG_MIN / 2, LONG_MAX / 2, LONG_MAX / 2}); // a new wallpaper: everywhere
}

DesktopBackdrop::Wallpaper::Wallpaper(HANDLE frameEvent) : stop(CreateEventW(nullptr, TRUE, FALSE, nullptr)), done(CreateEventW(nullptr, TRUE, FALSE, nullptr))
{
    if (frameEvent)
        DuplicateHandle(GetCurrentProcess(), frameEvent, GetCurrentProcess(), &wake, 0, FALSE, DUPLICATE_SAME_ACCESS);
}

DesktopBackdrop::Wallpaper::~Wallpaper()
{
    for (HANDLE h : {stop, done, wake})
        if (h)
            CloseHandle(h);
}

void DesktopBackdrop::StartWallpaper()
{
    ReclaimRetired();
    if (wallpaper_ || !retired_.empty())
        return;
    static std::mutex workLock;
    static std::unordered_map<void*, std::shared_ptr<Wallpaper>> jobs;
    auto work = std::make_shared<Wallpaper>(frameEvent_);
    {
        std::lock_guard g(workLock);
        jobs.emplace(work.get(), work);
    }
    auto callback = [](PTP_CALLBACK_INSTANCE, PVOID ctx) {
        std::shared_ptr<Wallpaper> local;
        {
            std::lock_guard g(workLock);
            if (auto it = jobs.find(ctx); it != jobs.end()) {
                local = std::move(it->second);
                jobs.erase(it);
            }
        }
        if (!local)
            return;
        WallpaperLoop(*local);
        local->finished.store(true, std::memory_order_release);
        if (local->done)
            SetEvent(local->done);
        if (local->wake)
            SetEvent(local->wake);
    };
    if (!TrySubmitThreadpoolCallback(callback, work.get(), nullptr)) {
        std::lock_guard g(workLock);
        jobs.erase(work.get());
        return;
    }
    wallpaper_ = std::move(work);
    Log(L"render: widgets' backdrop: the wallpaper");
}

std::unique_ptr<DesktopBackdrop::Picture> DesktopBackdrop::TakePicture()
{
    if (!wallpaper_)
        return nullptr;
    std::lock_guard g(wallpaper_->lock);
    return std::move(wallpaper_->picture);
}

void DesktopBackdrop::StopWallpaper()
{
    ReclaimRetired();
    gdiDesktop_ = nullptr;
    if (!wallpaper_)
        return;
    if (wallpaper_->stop)
        SetEvent(wallpaper_->stop);
    {
        std::lock_guard g(wallpaper_->lock);
        wallpaper_->picture.reset();
    }
    retired_.push_back(std::move(wallpaper_));
}

void DesktopBackdrop::StartGdiCapture(HWND desktop)
{
    ReclaimRetired();
    if (gdiDesktop_ == desktop && wallpaper_ && !wallpaper_->finished.load(std::memory_order_acquire))
        return;
    if (!IsWindow(desktop))
        return;
    StopWallpaper();
    static std::mutex workLock;
    static std::unordered_map<void*, std::shared_ptr<Wallpaper>> jobs;
    auto work = std::make_shared<Wallpaper>(frameEvent_);
    work->captureWindow = desktop;
    {
        std::lock_guard g(workLock);
        jobs.emplace(work.get(), work);
    }
    auto callback = [](PTP_CALLBACK_INSTANCE, PVOID ctx) {
        std::shared_ptr<Wallpaper> local;
        {
            std::lock_guard g(workLock);
            if (auto it = jobs.find(ctx); it != jobs.end()) {
                local = std::move(it->second);
                jobs.erase(it);
            }
        }
        if (!local)
            return;
        GdiCaptureLoop(*local);
        local->finished.store(true, std::memory_order_release);
        if (local->done)
            SetEvent(local->done);
        if (local->wake)
            SetEvent(local->wake);
    };
    if (!TrySubmitThreadpoolCallback(callback, work.get(), nullptr)) {
        std::lock_guard g(workLock);
        jobs.erase(work.get());
        return;
    }
    wallpaper_ = std::move(work);
    gdiDesktop_ = desktop;
    Log(L"render: live wallpaper fallback: PrintWindow(PW_RENDERFULLCONTENT)");
}

void DesktopBackdrop::GdiCaptureLoop(Wallpaper& work)
{
    SetThreadDescription(GetCurrentThread(), L"Atrium wallpaper (PrintWindow)");
    RECT wr{};
    if (!GetWindowRect(work.captureWindow, &wr))
        return;
    const int width = wr.right - wr.left, height = wr.bottom - wr.top;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384)
        return;
    HDC screen = GetDC(nullptr);
    if (!screen)
        return;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    void* bits = nullptr;
    if (mem) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width;
        bmi.bmiHeader.biHeight = -height; // top-down, matching a D3D texture
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        bitmap = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap)
            oldBitmap = SelectObject(mem, bitmap);
    }
    ReleaseDC(nullptr, screen);
    if (!mem || !bitmap || !bits) {
        if (bitmap)
            DeleteObject(bitmap);
        if (mem)
            DeleteDC(mem);
        return;
    }
    const size_t bytes = size_t(width) * size_t(height) * 4;
    std::vector<uint8_t> last(bytes);
    bool haveLast = false;
    while (WaitForSingleObject(work.stop, 0) == WAIT_TIMEOUT) {
        if (!IsWindow(work.captureWindow) || !PrintWindow(work.captureWindow, mem, PW_RENDERFULLCONTENT)) {
            haveLast = false;
            if (WaitForSingleObject(work.stop, 250) == WAIT_OBJECT_0)
                break;
            continue;
        }
        auto* px = static_cast<uint8_t*>(bits);
        for (size_t i = 3; i < bytes; i += 4)
            px[i] = 255; // opaque, as the desktop is
        const bool changed = !haveLast || std::memcmp(last.data(), px, bytes) != 0;
        if (changed) {
            std::memcpy(last.data(), px, bytes);
            haveLast = true;
            auto pic = std::make_unique<Picture>();
            pic->width = width;
            pic->height = height;
            pic->origin = POINT{wr.left, wr.top};
            pic->pixels.assign(px, px + bytes);
            {
                std::lock_guard g(work.lock);
                work.picture = std::move(pic);
            }
            if (work.wake)
                SetEvent(work.wake);
        }
        // A playing video changes every frame. A paused one only wakes the compositor looking for changes.
        if (WaitForSingleObject(work.stop, changed ? 16 : 100) == WAIT_OBJECT_0)
            break;
    }
    SelectObject(mem, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(mem);
}

void DesktopBackdrop::WallpaperLoop(Wallpaper& work)
{
    SetThreadDescription(GetCurrentThread(), L"Atrium wallpaper");
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return;
    {
        winrt::com_ptr<IDesktopWallpaper> dw;
        winrt::com_ptr<IWICImagingFactory> wic;
        std::wstring composed; // what the last picture was made of
        bool composedOnce = false;
        do {
            if (!dw && FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(dw.put()))))
                dw = nullptr;
            if (!wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))))
                wic = nullptr;
            auto pic = std::make_unique<Picture>();
            bool dwFailed = false;
            if (dw && wic &&
                ComposeWallpaperData(dw.get(), wic.get(), work.stop, composed, composedOnce, pic->width, pic->height, pic->origin, pic->pixels, dwFailed)) {
                {
                    std::lock_guard g(work.lock);
                    work.picture = std::move(pic);
                }
                if (work.wake)
                    SetEvent(work.wake);
            } else if (dwFailed) {
                dw = nullptr;
            }
        } while (work.stop && WaitForSingleObject(work.stop, kWallpaperPollMs) == WAIT_TIMEOUT);
    }
    CoUninitialize();
}

void WallpaperCapture::SetPaused(bool paused)
{
    if (paused == paused_)
        return;
    paused_ = paused;
    if (paused_) {
        wallpaper_.Update(L"off");
        version_ = 0;
    }
}

ID3D11Texture2D* WallpaperCapture::Acquire()
{
    if (paused_)
        return nullptr;
    wallpaper_.Update(mode_);
    ID3D11Texture2D* picture = wallpaper_.Texture();
    if (!picture || wallpaper_.Version() == version_)
        return nullptr;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor_, &mi))
        return nullptr;
    const RECT m = mi.rcMonitor;
    if (m.right <= m.left || m.bottom <= m.top)
        return nullptr;
    const UINT w = UINT(m.right - m.left), h = UINT(m.bottom - m.top);
    D3D11_TEXTURE2D_DESC pd{}, have{};
    picture->GetDesc(&pd);
    if (texture_)
        texture_->GetDesc(&have);
    if (!texture_ || have.Width != w || have.Height != h || have.Format != pd.Format) {
        texture_ = nullptr;
        hasTexture_ = false;
        D3D11_TEXTURE2D_DESC d{w, h, 1, 1, pd.Format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 0};
        if (FAILED(gpu_.device->CreateTexture2D(&d, nullptr, texture_.put()))) {
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(gpu_.device->CreateTexture2D(&d, nullptr, texture_.put())))
                return nullptr;
        }
    }
    // The monitor's part of the desktop's picture.
    const POINT o = wallpaper_.Origin();
    const LONG srcLeft = std::max(0L, m.left - o.x);
    const LONG srcTop = std::max(0L, m.top - o.y);
    const LONG dstX = std::max(0L, o.x - m.left);
    const LONG dstY = std::max(0L, o.y - m.top);
    if (srcLeft >= LONG(pd.Width) || srcTop >= LONG(pd.Height) || dstX >= LONG(w) || dstY >= LONG(h))
        return nullptr;
    const UINT copyW = std::min(pd.Width - UINT(srcLeft), w - UINT(dstX));
    const UINT copyH = std::min(pd.Height - UINT(srcTop), h - UINT(dstY));
    if (copyW == 0 || copyH == 0)
        return nullptr;
    if (dstX > 0 || dstY > 0 || copyW < w || copyH < h) {
        winrt::com_ptr<ID3D11RenderTargetView> rtv;
        if (SUCCEEDED(gpu_.device->CreateRenderTargetView(texture_.get(), nullptr, rtv.put()))) {
            const float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            gpu_.context->ClearRenderTargetView(rtv.get(), clear);
        }
    }
    const D3D11_BOX box{UINT(srcLeft), UINT(srcTop), 0, UINT(srcLeft) + copyW, UINT(srcTop) + copyH, 1};
    gpu_.context->CopySubresourceRegion(texture_.get(), 0, UINT(dstX), UINT(dstY), 0, picture, 0, &box);
    version_ = wallpaper_.Version();
    hasTexture_ = true;
    return texture_.get();
}

} // namespace atrium
