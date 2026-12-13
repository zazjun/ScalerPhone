#pragma once

#include <cstdint>

namespace ScalerPhone
{
    // V1 interface order from Prisma UI 1.4.1's public modder API.
    // https://github.com/PrismaUI-SKSE/framework/blob/8594d7762a91635f40df9dde5bd4acd87fc71777/src/PrismaUI_API.h
    using PrismaHandle = std::uint64_t;
    using PrismaDomCallback = void (*)(PrismaHandle);
    using PrismaStringCallback = void (*)(const char*);

    class PrismaViewV1
    {
    protected:
        ~PrismaViewV1() = default;

    public:
        virtual PrismaHandle CreateView(const char*, PrismaDomCallback) noexcept = 0;
        virtual void Invoke(PrismaHandle, const char*, PrismaStringCallback) noexcept = 0;
        virtual void InteropCall(PrismaHandle, const char*, const char*) noexcept = 0;
        virtual void RegisterJSListener(PrismaHandle, const char*, PrismaStringCallback) noexcept = 0;
        virtual bool HasFocus(PrismaHandle) noexcept = 0;
        virtual bool Focus(PrismaHandle, bool, bool) noexcept = 0;
        virtual void Unfocus(PrismaHandle) noexcept = 0;
        virtual void Show(PrismaHandle) noexcept = 0;
        virtual void Hide(PrismaHandle) noexcept = 0;
        virtual bool IsHidden(PrismaHandle) noexcept = 0;
        virtual int GetScrollingPixelSize(PrismaHandle) noexcept = 0;
        virtual void SetScrollingPixelSize(PrismaHandle, int) noexcept = 0;
        virtual bool IsValid(PrismaHandle) noexcept = 0;
        virtual void Destroy(PrismaHandle) noexcept = 0;
        virtual void SetOrder(PrismaHandle, int) noexcept = 0;
        virtual int GetOrder(PrismaHandle) noexcept = 0;
        virtual void CreateInspectorView(PrismaHandle) noexcept = 0;
        virtual void SetInspectorVisibility(PrismaHandle, bool) noexcept = 0;
        virtual bool IsInspectorVisible(PrismaHandle) noexcept = 0;
        virtual void SetInspectorBounds(PrismaHandle, float, float, unsigned int, unsigned int) noexcept = 0;
        virtual bool HasAnyActiveFocus() noexcept = 0;
    };
}
