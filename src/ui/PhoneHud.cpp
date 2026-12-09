// SPDX-License-Identifier: Apache-2.0
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "PhoneHud.h"
#include "RuntimeProfile.h"

#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>

namespace ScalerPhone
{
    namespace
    {
        constexpr auto viewPath = "ScalerPhone/SizeScaler.html";
        std::atomic<PrismaHandle> domReady{};
        std::atomic<std::uint64_t> rendered{};

        // Prisma publishes primitives only. The game thread owns view and session state.
        void DomReady(PrismaHandle handle) { domReady.store(handle); }

        void Acknowledge(const char* text)
        {
            if (!text) {
                return;
            }
            const auto end = text + std::strlen(text);
            std::uint64_t sequence{};
            const auto [where, error] = std::from_chars(text, end, sequence);
            if (error != std::errc{} || where != end) {
                return;
            }
            auto previous = rendered.load();
            while (sequence > previous && !rendered.compare_exchange_weak(previous, sequence)) {}
        }


    }

    void PhoneHud::Initialize()
    {
        const auto module = GetModuleHandleW(L"PrismaUI.dll");
        if (!module
            || !std::filesystem::is_regular_file("Data/PrismaUI/views/ScalerPhone/SizeScaler.html")) {
            spdlog::warn("Phone HUD unavailable: Prisma UI V1 or the Size Scaler view is missing");
            return;
        }
        const auto request = std::bit_cast<void* (*)(std::uint8_t)>(GetProcAddress(module, "RequestPluginAPI"));
        if (request) {
            api_ = static_cast<PrismaViewV1*>(request(0));
        }
        if (api_) {
            view_ = api_->CreateView(viewPath, DomReady);
            if (view_) {
                api_->Hide(view_);
            }
        }
        spdlog::info("Phone HUD view requested: {}", view_);
    }

    bool PhoneHud::Open(Clock::time_point now)
    {
        if (!view_ || domReady.load() != view_ || !api_->IsValid(view_) || api_->HasAnyActiveFocus()) {
            return false;
        }
        if (!listenerRegistered_) {
            api_->RegisterJSListener(view_, "scalerPhoneAcknowledge", Acknowledge);
            listenerRegistered_ = true;
        }
        acknowledgement_.Begin(now);
        lastSnapshot_.reset();
        open_ = true;
        suspended_ = false;
        api_->Show(view_);
        return true;
    }

    void PhoneHud::Close()
    {
        if (!std::exchange(open_, false)) {
            return;
        }
        acknowledgement_.Close();
        lastSnapshot_.reset();
        if (view_ && api_->IsValid(view_)) {
            const auto payload = std::format(R"({{"seq":{},"hidden":true}})", acknowledgement_.Next());
            api_->InteropCall(view_, "scalerPhoneRender", payload.c_str());
            api_->Hide(view_);
        }
    }

    void PhoneHud::SetSuspended(bool suspended, Clock::time_point now)
    {
        if (!open_ || std::exchange(suspended_, suspended) == suspended || suspended) return;
        acknowledgement_.Begin(now);
        lastSnapshot_.reset();
        if (api_->IsValid(view_) && api_->IsHidden(view_)) api_->Show(view_);
    }

    bool PhoneHud::Ready(Clock::time_point now)
    {
        if (!open_ || Failure(now) || !api_->IsValid(view_) || api_->IsHidden(view_) || api_->HasFocus(view_)) {
            return false;
        }
        return suspended_ ? acknowledgement_.HasAcknowledged() : acknowledgement_.Ready(now);
    }

    const char* PhoneHud::Failure(Clock::time_point now)
    {
        if (!open_ || suspended_) {
            return nullptr;
        }
        if (!api_->IsValid(view_)) {
            return "Prisma view became invalid";
        }
        if (api_->IsHidden(view_) && acknowledgement_.HasAcknowledged()) {
            return "Prisma view became hidden";
        }
        acknowledgement_.Observe(rendered.load(), now);
        return acknowledgement_.Expired(now) ? "render acknowledgement expired" : nullptr;
    }

    bool PhoneHud::HasAnyFocus() const { return view_ && api_->HasAnyActiveFocus(); }

    void PhoneHud::Publish(HudSnapshot sample, Clock::time_point now)
    {
        if (!open_ || !api_->IsValid(view_)) {
            return;
        }
        if (!sample.feedback || sample.feedbackAgeMs >= 220) {
            sample.feedback = 0;
            sample.feedbackAgeMs = 999;
        }
        if (lastSnapshot_ == sample) {
            if (now < nextHeartbeat_) return;
            const auto heartbeat = std::format(R"({{"seq":{},"heartbeat":true}})", acknowledgement_.Next());
            api_->InteropCall(view_, "scalerPhoneRender", heartbeat.c_str());
            nextHeartbeat_ = now + std::chrono::milliseconds(500);
            return;
        }
        const auto payload = BuildHudPacket(sample, acknowledgement_.Next(), {version[0], version[1], version[2], version[3]});
        api_->InteropCall(view_, "scalerPhoneRender", payload.c_str());
        lastSnapshot_ = std::move(sample);
        nextHeartbeat_ = now + std::chrono::milliseconds(500);
    }
}
