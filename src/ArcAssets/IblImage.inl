#include "IblStorage.h"
#include <Arc/Assets/EnvironmentImage.h>
#include <cmath>

#ifdef _WIN32
#include <wincodec.h>
#include <wrl/client.h>
#ifdef _MSC_VER
#pragma comment(lib,"windowscodecs.lib")
#endif
#endif

namespace Arc::Assets::IblStorage
{
// Windows export runs without Qt or a renderer. Decode straight RGBA, then
// apply the same sRGB transfer as lighting.sh before any spherical filtering.
EnvironmentImage panorama(const std::filesystem::path& path)
{
    Assets::EnvironmentImage image;
    if (Assets::isEnvironmentImage(path)) {
        std::string error;
        if (!Assets::loadEnvironmentImage(path,image,error)) throw std::runtime_error(error);
        return image;
    }
#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    const auto check=[](HRESULT hr) {
        if (FAILED(hr)) throw std::runtime_error("IBL_LDR_DECODE_FAILED: "+std::to_string(hr));
    };
    const auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if (hr!=RPC_E_CHANGED_MODE) check(hr);
    struct Apartment {
        bool owned;
        ~Apartment() { if (owned) CoUninitialize(); }
    } apartment{SUCCEEDED(hr)};
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0,&frame));
    UINT w=0,h=0;
    check(frame->GetSize(&w,&h));
    if (!w || !h || std::uint64_t(w)*h>32ULL*1024*1024)
        throw std::runtime_error("IBL_LDR_DIMENSIONS");
    ComPtr<IWICFormatConverter> converter;
    check(factory->CreateFormatConverter(&converter));
    check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,nullptr,0.,WICBitmapPaletteTypeCustom));
    std::vector<BYTE> row(w*4);
    image.width=w;
    image.height=h;
    image.rgba.resize(std::size_t(w)*h*4);
    float lut[256];
    for (int i=0;i<256;++i) {
        const float c=i/255.F;
        lut[i]=c<.04045F?c/12.92F:std::pow((c+.055F)/1.055F,2.4F);
    }
    for (UINT y=0;y<h;++y) {
        WICRect rect{0,int(y),int(w),1};
        check(converter->CopyPixels(&rect,w*4,w*4,row.data()));
        auto* dest=image.rgba.data()+std::size_t(y)*w*4;
        for (UINT i=0;i<w*4;++i) dest[i]=i%4==3?row[i]/255.F:lut[row[i]];
    }
    return image;
#else
    throw std::runtime_error("IBL_LDR_WINDOWS_EXPORT_REQUIRED");
#endif
}
}
