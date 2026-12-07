#include "icons.hpp"
#include "resource.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
constexpr int cell = 96;
constexpr int atlasWidth = cell * static_cast<int>(Icon::count);

std::vector<Pixel> loadAtlas() {
    const auto instance = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(instance, MAKEINTRESOURCEW(ID_ICON_ATLAS), RT_RCDATA);
    const auto data = resource ? LoadResource(instance, resource) : nullptr;
    if (!data) return {};

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = factory->CreateStream(stream.GetAddressOf());
    if (SUCCEEDED(hr)) hr = stream->InitializeFromMemory(static_cast<BYTE*>(LockResource(data)), SizeofResource(instance, resource));
    if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf());
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, frame.GetAddressOf());
    UINT w = 0;
    UINT h = 0;
    if (SUCCEEDED(hr)) hr = frame->GetSize(&w, &h);
    if (FAILED(hr) || w != atlasWidth || h != cell) return {};
    hr = factory->CreateFormatConverter(converter.GetAddressOf());
    if (SUCCEEDED(hr)) hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                                   WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    std::vector<Pixel> pixels(static_cast<std::size_t>(w) * h);
    if (SUCCEEDED(hr)) hr = converter->CopyPixels(nullptr, w * sizeof(Pixel), pixels.size() * sizeof(Pixel),
                                                   reinterpret_cast<BYTE*>(pixels.data()));
    if (FAILED(hr)) return {};
    return pixels;
}

struct IconBuffer {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;
    Pixel* pixels = nullptr;

    explicit IconBuffer(int size) {
        dc = CreateCompatibleDC(nullptr);
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size;
        info.bmiHeader.biHeight = -size;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* data = nullptr;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (bitmap) original = SelectObject(dc, bitmap);
        pixels = static_cast<Pixel*>(data);
    }

    ~IconBuffer() {
        if (original) SelectObject(dc, original);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
};

std::vector<BYTE> resizeIcon(const std::vector<Pixel>& atlas, Icon icon, int size) {
    std::vector<BYTE> result(static_cast<std::size_t>(size) * size);
    const int cellStart = static_cast<int>(icon) * cell;
    // Use fractional source-pixel coverage for sharp edges at every Windows DPI.
    for (int y = 0; y < size; ++y) {
        const int top = y * cell;
        const int bottom = top + cell;
        for (int x = 0; x < size; ++x) {
            const int left = x * cell;
            const int right = left + cell;
            unsigned sum = 0;
            for (int sy = top / size; sy <= (bottom - 1) / size; ++sy) {
                const int dy = std::min(bottom, (sy + 1) * size) - std::max(top, sy * size);
                for (int sx = left / size; sx <= (right - 1) / size; ++sx) {
                    const int dx = std::min(right, (sx + 1) * size) - std::max(left, sx * size);
                    sum += (atlas[sy * atlasWidth + cellStart + sx] >> 24) * dx * dy;
                }
            }
            result[y * size + x] = static_cast<BYTE>((sum + cell * cell / 2) / (cell * cell));
        }
    }
    return result;
}

} // namespace

void drawIcon(ui::Painter p, Icon icon, int x, int y, int size, COLORREF tint) {
    static const auto atlas = loadAtlas();
    if (atlas.empty() || size < 1) return;
    static std::map<int, IconBuffer> buffers;
    static std::map<std::pair<Icon, int>, std::vector<BYTE>> masks;
    auto& buffer = buffers.try_emplace(size, size).first->second;
    if (!buffer.pixels) return;
    auto [mask, insert] = masks.try_emplace({icon, size});
    if (insert) mask->second = resizeIcon(atlas, icon, size);
    const auto& opacity = mask->second;

    GdiFlush();
    for (std::size_t i = 0; i < opacity.size(); ++i) {
        const Pixel a = opacity[i];
        const Pixel r = (GetRValue(tint) * a + 127) / 255;
        const Pixel g = (GetGValue(tint) * a + 127) / 255;
        const Pixel b = (GetBValue(tint) * a + 127) / 255;
        buffer.pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }
    AlphaBlend(p.dc, x, y, size, size, buffer.dc, 0, 0, size, size, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
}


HCURSOR createDropperCursor(int size) {
    const auto atlas = loadAtlas();
    if (atlas.empty() || size < 8) return nullptr;
    const int inset = std::max(1, size / 16);
    const int inner = size - 2 * inset;
    const auto mask = resizeIcon(atlas, Icon::dropper, inner);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size; info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    const HBITMAP image = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!image || !data) { if (image) DeleteObject(image); return nullptr; }
    auto* pixels = static_cast<Pixel*>(data);
    std::fill(pixels, pixels + size * size, Pixel{0});
    // A dark halo keeps the white pipette visible on either checkerboard colour.
    for (int y = 0; y < inner; ++y) for (int x = 0; x < inner; ++x) {
        if (mask[static_cast<std::size_t>(y) * inner + x] < 48) continue;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            const int px = x + inset + dx, py = y + inset + dy;
            if (px >= 0 && py >= 0 && px < size && py < size) pixels[py * size + px] = 0xff161616;
        }
    }
    for (int y = 0; y < inner; ++y) for (int x = 0; x < inner; ++x) {
        const Pixel a = mask[static_cast<std::size_t>(y) * inner + x];
        if (a) pixels[(y + inset) * size + x + inset] = 0xff000000 | (a << 16) | (a << 8) | a;
    }
    const std::vector<BYTE> emptyMask(static_cast<std::size_t>((size + 15) / 16 * 2) * size, 0);
    const HBITMAP monoMask = CreateBitmap(size, size, 1, 1, emptyMask.data());
    ICONINFO icon{}; icon.fIcon = FALSE; icon.xHotspot = size / 7; icon.yHotspot = size - size / 7;
    icon.hbmColor = image; icon.hbmMask = monoMask;
    const auto cursor = CreateIconIndirect(&icon);
    if (monoMask) DeleteObject(monoMask);
    DeleteObject(image);
    return cursor;
}

HCURSOR createGrabCursor(int size) {
    if (size < 8) return nullptr;
    // Closed hand silhouette, kept independent of the current application theme.
    const POINT shape[] = {{4, 12}, {5, 10}, {7, 10}, {8, 11}, {8, 6}, {9, 5}, {11, 5},
                           {12, 6}, {12, 5}, {13, 4}, {15, 5}, {15, 6}, {16, 5},
                           {18, 6}, {18, 8}, {19, 7}, {21, 8}, {21, 14}, {20, 17},
                           {18, 20}, {18, 22}, {9, 22}, {9, 20}, {7, 18}, {4, 14}};
    POINT scaled[std::size(shape)]{};
    for (std::size_t i = 0; i < std::size(shape); ++i) {
        scaled[i] = {MulDiv(shape[i].x, size, 24), MulDiv(shape[i].y, size, 24)};
    }
    const HRGN region = CreatePolygonRgn(scaled, static_cast<int>(std::size(shape)), WINDING);
    if (!region) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size; info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    const auto image = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!image || !data) { if (image) DeleteObject(image); DeleteObject(region); return nullptr; }
    auto* pixels = static_cast<Pixel*>(data);
    std::fill(pixels, pixels + size * size, Pixel{0});
    const int edge = std::max(1, size / 24);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        if (!PtInRegion(region, x, y)) continue;
        bool outline = false;
        for (int dy = -edge; dy <= edge; ++dy) for (int dx = -edge; dx <= edge; ++dx)
            if (!PtInRegion(region, x + dx, y + dy)) outline = true;
        const int nx = MulDiv(x, 24, size), ny = MulDiv(y, 24, size);
        if ((nx == 12 && ny >= 6 && ny <= 11) || (nx == 15 && ny >= 6 && ny <= 11) ||
            (nx == 18 && ny >= 8 && ny <= 12) || (nx == 8 && ny >= 11 && ny <= 15)) outline = true;
        pixels[y * size + x] = outline ? 0xff161616 : 0xffffffff;
    }
    DeleteObject(region);
    const std::vector<BYTE> emptyMask(static_cast<std::size_t>((size + 15) / 16 * 2) * size, 0);
    const HBITMAP monoMask = CreateBitmap(size, size, 1, 1, emptyMask.data());
    ICONINFO icon{}; icon.fIcon = FALSE; icon.xHotspot = size / 2; icon.yHotspot = size / 2;
    icon.hbmColor = image; icon.hbmMask = monoMask;
    const auto cursor = CreateIconIndirect(&icon);
    if (monoMask) DeleteObject(monoMask);
    DeleteObject(image);
    return cursor;
}
