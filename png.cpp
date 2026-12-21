#include "png.hpp"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {

bool fail(std::wstring& error, const wchar_t* message, HRESULT result) {
    wchar_t code[16];
    swprintf(code, sizeof(code) / sizeof(*code), L"0x%08lX", static_cast<unsigned long>(result));
    error = std::wstring(message) + L" (" + code + L").";
    return false;
}

HRESULT makeFactory(ComPtr<IWICImagingFactory>& factory) {
    return CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(factory.GetAddressOf()));
}

HRESULT openImage(const std::filesystem::path& path, const GUID& expectedFormat, ComPtr<IWICImagingFactory>& factory,
                  ComPtr<IWICBitmapFrameDecode>& frame, UINT& width, UINT& height) {
    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = makeFactory(factory);
    if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                               WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf());
    GUID format{};
    if (SUCCEEDED(hr)) hr = decoder->GetContainerFormat(&format);
    if (SUCCEEDED(hr) && format != expectedFormat) return WINCODEC_ERR_UNKNOWNIMAGEFORMAT;
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, frame.GetAddressOf());
    if (SUCCEEDED(hr)) hr = frame->GetSize(&width, &height);
    return hr;
}

HRESULT decodePixels(IWICImagingFactory& factory, IWICBitmapSource& source, Sprite& output) {
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = factory.CreateFormatConverter(converter.GetAddressOf());
    if (SUCCEEDED(hr)) hr = converter->Initialize(&source, GUID_WICPixelFormat32bppBGRA,
                                                   WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = converter->CopyPixels(nullptr, output.width * sizeof(Pixel),
                                                    output.pixels.size() * sizeof(Pixel),
                                                    reinterpret_cast<BYTE*>(output.pixels.data()));
    if (SUCCEEDED(hr)) {
        for (auto& pixel : output.pixels) if ((pixel >> 24) == 0) pixel = 0;
    }
    return hr;
}

HRESULT encode(const std::filesystem::path& path, const Sprite& sprite) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> bitmap;
    HRESULT hr = makeFactory(factory);
    if (SUCCEEDED(hr)) hr = factory->CreateStream(stream.GetAddressOf());
    if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf());
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(frame.GetAddressOf(), nullptr);
    if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = frame->SetSize(sprite.width, sprite.height);
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
    if (SUCCEEDED(hr)) {
        const auto* pixels = reinterpret_cast<const BYTE*>(sprite.pixels.data());
        hr = factory->CreateBitmapFromMemory(sprite.width, sprite.height, GUID_WICPixelFormat32bppBGRA,
                                            sprite.width * sizeof(Pixel), sprite.pixels.size() * sizeof(Pixel),
                                            const_cast<BYTE*>(pixels), bitmap.GetAddressOf());
    }
    if (SUCCEEDED(hr)) hr = frame->WriteSource(bitmap.Get(), nullptr);
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    return hr;
}

bool readImage(const std::filesystem::path& path, Sprite& sprite, std::wstring& error,
               const GUID& format, const wchar_t* formatError, const wchar_t* openError) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0;
    UINT height = 0;
    HRESULT hr = openImage(path, format, factory, frame, width, height);
    if (hr == WINCODEC_ERR_UNKNOWNIMAGEFORMAT) {
        error = formatError;
        return false;
    }
    if (FAILED(hr)) return fail(error, openError, hr);
    if (width == 0 || height == 0 || width > maxSpriteSize || height > maxSpriteSize) {
        error = L"Le sprite doit mesurer entre 1 et 16 384 pixels sur chaque côté.";
        return false;
    }

    try {
        Sprite loaded(static_cast<int>(width), static_cast<int>(height));
        hr = decodePixels(*factory.Get(), *frame.Get(), loaded);
        if (FAILED(hr)) return fail(error, L"Impossible de lire les pixels", hr);
        sprite = std::move(loaded);
        return true;
    } catch (const std::bad_alloc&) {
        error = L"Mémoire insuffisante pour ouvrir ce sprite.";
        return false;
    }
}

} // namespace

bool readPng(const std::filesystem::path& path, Sprite& sprite, std::wstring& error) {
    return readImage(path, sprite, error, GUID_ContainerFormatPng,
                     L"Ce fichier n’est pas une image PNG.", L"Impossible d’ouvrir le PNG");
}

bool readJpeg(const std::filesystem::path& path, Sprite& sprite, std::wstring& error) {
    return readImage(path, sprite, error, GUID_ContainerFormatJpeg,
                     L"Ce fichier n’est pas une image JPEG.", L"Impossible d’ouvrir le JPEG");
}

bool readWebp(const std::filesystem::path& path, Sprite& sprite, std::wstring& error) {
    return readImage(path, sprite, error, GUID_ContainerFormatWebp,
                     L"Impossible de lire ce WebP. Vérifiez le fichier et le codec WebP de Windows.",
                     L"Impossible d’ouvrir le WebP");
}

ImageReader imageReaderForPath(const std::filesystem::path& path) {
    const auto extension = path.extension();
    if (_wcsicmp(extension.c_str(), L".png") == 0) return readPng;
    if (_wcsicmp(extension.c_str(), L".jpeg") == 0 || _wcsicmp(extension.c_str(), L".jpg") == 0) return readJpeg;
    if (_wcsicmp(extension.c_str(), L".webp") == 0) return readWebp;
    return nullptr;
}

std::optional<PngThumbnail> readPngThumbnail(const std::filesystem::path& path, unsigned maxSide) {
    if (maxSide == 0) return {};
    maxSide = std::min(maxSide, static_cast<unsigned>(maxSpriteSize));
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0;
    UINT height = 0;
    HRESULT hr = openImage(path, GUID_ContainerFormatPng, factory, frame, width, height);
    if (FAILED(hr) || width == 0 || height == 0) return {};

    const UINT longSide = std::max(width, height);
    UINT w = width;
    UINT h = height;
    IWICBitmapSource* source = frame.Get();
    ComPtr<IWICBitmapScaler> scaler;
    if (longSide > maxSide) {
        w = std::max(1u, static_cast<UINT>(std::uint64_t{width} * maxSide / longSide));
        h = std::max(1u, static_cast<UINT>(std::uint64_t{height} * maxSide / longSide));
        hr = factory->CreateBitmapScaler(scaler.GetAddressOf());
        if (SUCCEEDED(hr)) hr = scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeNearestNeighbor);
        if (FAILED(hr)) return {};
        source = scaler.Get();
    }
    Sprite image(static_cast<int>(w), static_cast<int>(h));
    if (FAILED(decodePixels(*factory.Get(), *source, image))) return {};
    return PngThumbnail{std::move(image), width, height};
}

bool writePng(const std::filesystem::path& path, const Sprite& sprite, std::wstring& error, bool replaceExisting) {
    GUID id{};
    const HRESULT guidResult = CoCreateGuid(&id);
    if (FAILED(guidResult)) return fail(error, L"Impossible de préparer l’enregistrement", guidResult);
    wchar_t name[40];
    StringFromGUID2(id, name, static_cast<int>(sizeof(name) / sizeof(*name)));
    const auto temporary = path.parent_path() / (std::wstring(L".sprite-") + name + L".tmp");
    HRESULT hr = encode(temporary, sprite);
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replaceExisting ? MOVEFILE_REPLACE_EXISTING : 0);
    if (SUCCEEDED(hr) && !MoveFileExW(temporary.c_str(), path.c_str(), flags)) {
        hr = HRESULT_FROM_WIN32(GetLastError());
    }
    if (SUCCEEDED(hr)) return true;
    DeleteFileW(temporary.c_str());
    return fail(error, L"Impossible d’enregistrer le PNG", hr);
}
