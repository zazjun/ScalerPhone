#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace ScalerPhone::Screen::Diagnostics
{
    // Local snapshot of NiTexture::RendererData. GameProbe checks it against CommonLib.
    struct RendererDataLayout
    {
        ID3D11Texture2D* texture;
        std::uint64_t unk08;
        ID3D11ShaderResourceView* resourceView;
        std::uint16_t width;
        std::uint16_t height;
        std::uint8_t unk1C;
        std::uint8_t unk1D;
        std::uint16_t unk1E;
        std::uint32_t unk20;
        std::uint32_t unk24;
    };

    inline std::string FormatDxgiFormat(DXGI_FORMAT format)
    {
        switch (format) {
#define SCALERPHONE_DXGI_NAME(name) case DXGI_FORMAT_##name: return #name
        SCALERPHONE_DXGI_NAME(UNKNOWN);
        SCALERPHONE_DXGI_NAME(B8G8R8A8_TYPELESS);
        SCALERPHONE_DXGI_NAME(B8G8R8A8_UNORM);
        SCALERPHONE_DXGI_NAME(B8G8R8A8_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(B8G8R8X8_TYPELESS);
        SCALERPHONE_DXGI_NAME(B8G8R8X8_UNORM);
        SCALERPHONE_DXGI_NAME(B8G8R8X8_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(R8G8B8A8_TYPELESS);
        SCALERPHONE_DXGI_NAME(R8G8B8A8_UNORM);
        SCALERPHONE_DXGI_NAME(R8G8B8A8_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(R16G16B16A16_TYPELESS);
        SCALERPHONE_DXGI_NAME(R16G16B16A16_FLOAT);
        SCALERPHONE_DXGI_NAME(BC1_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC1_UNORM);
        SCALERPHONE_DXGI_NAME(BC1_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(BC2_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC2_UNORM);
        SCALERPHONE_DXGI_NAME(BC2_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(BC3_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC3_UNORM);
        SCALERPHONE_DXGI_NAME(BC3_UNORM_SRGB);
        SCALERPHONE_DXGI_NAME(BC4_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC4_UNORM);
        SCALERPHONE_DXGI_NAME(BC4_SNORM);
        SCALERPHONE_DXGI_NAME(BC5_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC5_UNORM);
        SCALERPHONE_DXGI_NAME(BC5_SNORM);
        SCALERPHONE_DXGI_NAME(BC6H_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC6H_UF16);
        SCALERPHONE_DXGI_NAME(BC6H_SF16);
        SCALERPHONE_DXGI_NAME(BC7_TYPELESS);
        SCALERPHONE_DXGI_NAME(BC7_UNORM);
        SCALERPHONE_DXGI_NAME(BC7_UNORM_SRGB);
#undef SCALERPHONE_DXGI_NAME
        default: return std::to_string(static_cast<unsigned>(format));
        }
    }

    inline std::string FormatD3D11Usage(D3D11_USAGE usage)
    {
        switch (usage) {
        case D3D11_USAGE_DEFAULT: return "DEFAULT";
        case D3D11_USAGE_IMMUTABLE: return "IMMUTABLE";
        case D3D11_USAGE_DYNAMIC: return "DYNAMIC";
        case D3D11_USAGE_STAGING: return "STAGING";
        default: return std::to_string(static_cast<unsigned>(usage));
        }
    }

    struct SrvMipRange
    {
        UINT first;
        UINT count;
        bool operator==(const SrvMipRange&) const = default;
    };

    inline std::optional<SrvMipRange> GetSrvMipRange(const D3D11_SHADER_RESOURCE_VIEW_DESC& desc)
    {
        switch (desc.ViewDimension) {
        case D3D11_SRV_DIMENSION_TEXTURE1D: return SrvMipRange{desc.Texture1D.MostDetailedMip, desc.Texture1D.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURE1DARRAY: return SrvMipRange{desc.Texture1DArray.MostDetailedMip, desc.Texture1DArray.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURE2D: return SrvMipRange{desc.Texture2D.MostDetailedMip, desc.Texture2D.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURE2DARRAY: return SrvMipRange{desc.Texture2DArray.MostDetailedMip, desc.Texture2DArray.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURE3D: return SrvMipRange{desc.Texture3D.MostDetailedMip, desc.Texture3D.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURECUBE: return SrvMipRange{desc.TextureCube.MostDetailedMip, desc.TextureCube.MipLevels};
        case D3D11_SRV_DIMENSION_TEXTURECUBEARRAY: return SrvMipRange{desc.TextureCubeArray.MostDetailedMip, desc.TextureCubeArray.MipLevels};
        default: return std::nullopt;
        }
    }

    inline bool ReadableMemory(const void* address, std::size_t size)
    {
        if (!address) return false;
        auto start = reinterpret_cast<std::uintptr_t>(address);
        while (size != 0) {
            MEMORY_BASIC_INFORMATION page{};
            if (VirtualQuery(reinterpret_cast<const void*>(start), &page, sizeof(page)) == 0 ||
                page.State != MEM_COMMIT || (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
            switch (page.Protect & 0xFFu) {
            case PAGE_READONLY:
            case PAGE_READWRITE:
            case PAGE_WRITECOPY:
            case PAGE_EXECUTE_READ:
            case PAGE_EXECUTE_READWRITE:
            case PAGE_EXECUTE_WRITECOPY:
                break;
            default:
                return false;
            }
            const auto offset = start - reinterpret_cast<std::uintptr_t>(page.BaseAddress);
            const auto remaining = page.RegionSize - offset;
            if (size <= remaining) return true;
            start += remaining;
            size -= remaining;
        }
        return true;
    }

    inline HRESULT QueryCandidate(IUnknown* candidate, REFIID iid, void** result) noexcept
    {
        // A readable page and an executable entry point can still belong to the wrong object.
        __try {
            return candidate->QueryInterface(iid, result);
        } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION || GetExceptionCode() == EXCEPTION_IN_PAGE_ERROR
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            return HRESULT_FROM_WIN32(ERROR_NOACCESS);
        }
    }

    template <class Interface>
    HRESULT QueryD3D11Interface(void* candidate, Microsoft::WRL::ComPtr<Interface>& result)
    {
        if (!candidate) return E_POINTER;
        const void* table{};
        if (!ReadableMemory(candidate, sizeof(table))) return HRESULT_FROM_WIN32(ERROR_NOACCESS);
        std::memcpy(&table, candidate, sizeof(table));
        const void* entry{};
        if (!ReadableMemory(table, 3 * sizeof(entry))) return HRESULT_FROM_WIN32(ERROR_NOACCESS);
        std::memcpy(&entry, table, sizeof(entry));
        MEMORY_BASIC_INFORMATION code{};
        if (!entry || VirtualQuery(entry, &code, sizeof(code)) == 0 || code.State != MEM_COMMIT ||
            (code.Protect & PAGE_GUARD) != 0) return HRESULT_FROM_WIN32(ERROR_NOACCESS);
        switch (code.Protect & 0xFFu) {
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            break;
        default:
            return HRESULT_FROM_WIN32(ERROR_NOACCESS);
        }
        const HRESULT status = QueryCandidate(static_cast<IUnknown*>(candidate), __uuidof(Interface),
            reinterpret_cast<void**>(result.ReleaseAndGetAddressOf()));
        return SUCCEEDED(status) && !result ? E_UNEXPECTED : status;
    }

    enum class SurfaceFailure
    {
        none, missingLayout, unreadableLayout, textureInterface, srvInterface, resourceInterface,
        differentResource, differentDimensions
    };

    inline std::string_view DescribeSurfaceFailure(SurfaceFailure failure)
    {
        switch (failure) {
        case SurfaceFailure::none: return "none";
        case SurfaceFailure::missingLayout: return "rendererTexture is null";
        case SurfaceFailure::unreadableLayout: return "rendererTexture range is unreadable";
        case SurfaceFailure::textureInterface: return "ID3D11Texture2D QueryInterface failed";
        case SurfaceFailure::srvInterface: return "ID3D11ShaderResourceView QueryInterface failed";
        case SurfaceFailure::resourceInterface: return "SRV resource is not ID3D11Texture2D";
        case SurfaceFailure::differentResource: return "SRV references a different texture";
        case SurfaceFailure::differentDimensions: return "rendererTexture dimensions disagree with texture description";
        }
        return "unknown";
    }

    struct SurfaceInspection
    {
        SurfaceFailure failure{SurfaceFailure::missingLayout};
        std::optional<RendererDataLayout> layout;
        HRESULT textureQI{E_PENDING};
        HRESULT srvQI{E_PENDING};
        HRESULT resourceQI{E_PENDING};
        std::optional<D3D11_TEXTURE2D_DESC> texDesc;
        std::optional<D3D11_SHADER_RESOURCE_VIEW_DESC> srvDesc;

        bool Verified() const { return failure == SurfaceFailure::none; }
    };

    inline SurfaceInspection InspectD3D11Surface(const void* address)
    {
        SurfaceInspection result;
        if (!address) return result;
        if (!ReadableMemory(address, sizeof(RendererDataLayout))) {
            result.failure = SurfaceFailure::unreadableLayout;
            return result;
        }
        auto& layout = result.layout.emplace();
        std::memcpy(&layout, address, sizeof(layout));
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        result.textureQI = QueryD3D11Interface(layout.texture, tex);
        result.srvQI = QueryD3D11Interface(layout.resourceView, srv);
        if (SUCCEEDED(result.textureQI)) tex->GetDesc(&result.texDesc.emplace());
        if (SUCCEEDED(result.srvQI)) srv->GetDesc(&result.srvDesc.emplace());

        if (!result.texDesc) {
            result.failure = SurfaceFailure::textureInterface;
        } else if (!result.srvDesc) {
            result.failure = SurfaceFailure::srvInterface;
        } else {
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> srvTex;
            srv->GetResource(resource.GetAddressOf());
            result.resourceQI = resource ? resource.As(&srvTex) : E_POINTER;
            if (FAILED(result.resourceQI) || !srvTex) {
                result.failure = SurfaceFailure::resourceInterface;
            } else if (srvTex.Get() != tex.Get()) {
                result.failure = SurfaceFailure::differentResource;
            } else if (result.texDesc->Width == 0 || result.texDesc->Height == 0 ||
                ((layout.width != 0 || layout.height != 0) &&
                    (result.texDesc->Width != layout.width || result.texDesc->Height != layout.height))) {
                result.failure = SurfaceFailure::differentDimensions;
            } else {
                result.failure = SurfaceFailure::none;
            }
        }
        return result;
    }
}
