// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ScalerPhone
{
    class HoldRepeat;
    struct ScaleDirections;
    struct HandsetEquipment;
    enum class PhoneHand;

    struct AttackUserEvents
    {
        std::string_view left, right, dual;
    };

    struct HandsetAttackKeys
    {
        static constexpr std::uint16_t unmapped = 0xFF;  // ControlMap::kInvalid
        struct DeviceKeys { std::uint16_t left{unmapped}, right{unmapped}, dual{unmapped}; };
        std::array<DeviceKeys, 3> devices;

        [[nodiscard]] std::string_view Resolve(unsigned device, unsigned key, AttackUserEvents attacks) const;
    };

    inline std::string_view ResolveHandsetAction(std::string_view event, std::string_view mapped, bool gameplayMapping)
    {
        return event.empty() && gameplayMapping ? mapped : event;
    }

    struct HandsetAttackRoute
    {
        bool consume{};
        bool probe{};
    };

    PhoneHand ResolveProbeHand(PhoneHand equipped, PhoneHand lastValidHand);

    HandsetAttackRoute RouteHandsetAttack(HandsetEquipment equipment, bool drawn, PhoneHand probeHand, std::string_view action,
                                          AttackUserEvents attacks, bool down);

    class PressEdge
    {
    public:
        bool Update(bool active, bool pressed)
        {
            const bool fire = active && pressed && ready_;
            ready_ = active && !pressed;
            return fire;
        }

    private:
        bool ready_ = false;
    };

    class ShortcutPress
    {
    public:
        using Clock = std::chrono::steady_clock;

        bool Poll(bool active, bool down, Clock::time_point now)
        {
            return hardware_.Update(active, down) && Accept(Source::hardware, now);
        }

        bool Engine(bool active, bool downEvent, Clock::time_point now)
        {
            return active && downEvent && Accept(Source::engine, now);
        }

    private:
        enum class Source { hardware, engine };

        bool Accept(Source source, Clock::time_point now)
        {
            if (last_ && source != source_ && now - *last_ < std::chrono::milliseconds(80)) {
                return false;
            }
            source_ = source;
            last_ = now;
            return true;
        }

        PressEdge hardware_;
        std::optional<Clock::time_point> last_;
        Source source_{};
    };

    class WheelDetents
    {
    public:
        int Accumulate(std::int32_t delta, bool writable)
        {
            if (!writable) {
                residual_ = 0;
                return 0;
            }
            const auto sum = static_cast<std::int64_t>(delta) + residual_;
            residual_ = static_cast<int>(sum % 120);
            return static_cast<int>(sum / 120);
        }

        [[nodiscard]] bool HasRemainder() const { return residual_ != 0; }

    private:
        int residual_{};
    };

    class WheelPoll
    {
    public:
        void Begin(std::int32_t delta);
        std::optional<int> Press(int direction);
        void End();
        void Cancel();
        [[nodiscard]] bool HasRemainder() const { return detents_.HasRemainder(); }

    private:
        WheelDetents detents_;
        std::int32_t raw_{};
        int consumed_{};
    };

    enum class ScaleInputKind { step, unbind, press, release, wheel };

    struct ScaleInput
    {
        ScaleInputKind kind{};
        int direction{};
    };

    class ScaleInputBridge
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr auto lease = std::chrono::milliseconds(500);
        struct Permit
        {
            std::uint64_t id{};
            bool canNudge{};
            bool canHold{};
        };
        struct Batch
        {
            std::array<ScaleInput, 64> events;
            std::size_t size{};
            bool restarted{};
        };
        Permit Current(Clock::time_point now);
        bool Submit(Permit permit, Clock::time_point now, std::optional<ScaleInput> event);
        Batch Refresh(Clock::time_point now, bool canNudge);
        Batch Refresh(Clock::time_point now, bool canHold, ScaleDirections directions);
        void OnResetAccepted(HoldRepeat& hold);
        void Revoke();

    private:
        std::mutex mutex_;
        Batch pending_{};
        Clock::time_point expires_{};
        std::uint64_t id_{1};
        bool canNudge_{};
        bool canHold_{};
    };

    bool RouteScaleWheel(ScaleInputBridge& bridge, ScaleInputBridge::Permit permit,
                         ScaleInputBridge::Clock::time_point now, WheelPoll& wheel,
                         bool rawWheel, int direction, bool pressed, bool down);

    template <typename Interaction, typename Console, typename Holder>
    bool BindPreferredTarget(bool open, Interaction tryInteraction, Console tryConsole, Holder tryHolder)
    {
        return open && (tryInteraction() || tryConsole() || tryHolder());
    }

    template <typename Event, typename Consume, typename Forward>
    void DispatchInput(Event** events, Consume consume, Forward forward)
    {
        if (!events || !*events) {
            forward(events);
            return;
        }

        auto* head = *events;
        struct Restore
        {
            struct Link { Event** address; Event* original; };
            std::vector<Link> links;
            ~Restore()
            {
                for (auto entry = links.rbegin(); entry != links.rend(); ++entry) {
                    *entry->address = entry->original;
                }
            }
        } restore;

        auto** link = &head;
        while (*link) {
            if (consume(**link)) {
                restore.links.push_back({ link, *link });
                *link = (*link)->next;
            } else {
                link = &(*link)->next;
            }
        }
        forward(restore.links.empty() ? events : &head);
    }

    inline std::string_view TrimPrompt(std::string_view text)
    {
        constexpr auto whitespace = " \t\r\n";
        const auto first = text.find_first_not_of(whitespace);
        return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(whitespace) + 1 - first);
    }

    enum class InteractionMatch { mismatch, exact, possessive, alias };

    inline bool HasPossessiveOwner(std::string_view prefix)
    {
        const auto hasOwner = [](std::string_view text, std::string_view marker) {
            return text.ends_with(marker) && !TrimPrompt(text.substr(0, text.size() - marker.size())).empty();
        };
        auto owner = TrimPrompt(prefix);
        // Match UTF-8 U+7684 and U+306E regardless of the compiler's code page.
        if (hasOwner(owner, "\xE7\x9A\x84") || hasOwner(owner, "\xE3\x81\xAE")) {
            return true;
        }
        if (!prefix.ends_with(' ') && !prefix.ends_with('\t')) {
            return false;
        }
        if (owner.ends_with('s') || owner.ends_with('S')) {
            owner.remove_suffix(1);
        }
        return hasOwner(owner, "'") || hasOwner(owner, "\xE2\x80\x99");
    }

    inline InteractionMatch MatchPromptLine(std::string_view text, std::string_view name, bool allowPossessive)
    {
        name = TrimPrompt(name);
        auto match = InteractionMatch::mismatch;
        while (!text.empty() && !name.empty()) {
            const auto split = text.find_first_of("\r\n");
            const auto line = TrimPrompt(text.substr(0, split));
            if (line == name) {
                return InteractionMatch::exact;
            }
            if (allowPossessive && line.ends_with(name) && HasPossessiveOwner(line.substr(0, line.size() - name.size()))) {
                match = InteractionMatch::possessive;
            }
            if (split == std::string_view::npos) {
                break;
            }
            text.remove_prefix(split + 1);
        }
        return match;
    }

    inline InteractionMatch MatchInteractionLabel(std::string_view display, std::string_view actorName,
                                                 std::string_view sameReferenceMessage)
    {
        const auto match = MatchPromptLine(display, actorName, true);
        if (match != InteractionMatch::mismatch) {
            return match;
        }
        // An activation message can carry a reference-specific alias as its last line.
        const auto message = TrimPrompt(sameReferenceMessage);
        const auto split = message.find_last_of("\r\n");
        if (split != std::string_view::npos
            && MatchPromptLine(display, message.substr(split + 1), false) == InteractionMatch::exact) {
            return InteractionMatch::alias;
        }
        return InteractionMatch::mismatch;
    }

    inline bool InteractionLabelMatches(std::string_view display, std::string_view actorName,
                                        std::string_view sameReferenceMessage)
    {
        return MatchInteractionLabel(display, actorName, sameReferenceMessage) != InteractionMatch::mismatch;
    }

    struct InteractionLabel
    {
        std::string_view name;
        std::string_view sameReferenceMessage;
        bool eligible{};
    };

    inline std::optional<std::size_t> SelectDirectInteraction(
        std::string_view display, std::span<const InteractionLabel> direct)
    {
        for (std::size_t i = 0; i < direct.size(); ++i) {
            const auto& candidate = direct[i];
            if (candidate.eligible && InteractionLabelMatches(display, candidate.name, candidate.sameReferenceMessage)) {
                return i;
            }
        }
        return {};
    }

    struct InteractionPoint { double x{}, y{}, z{}; };
    struct InteractionView { InteractionPoint eye, forward; };
    struct NearbyInteraction
    {
        std::string_view name;
        std::array<InteractionPoint, 3> points;  // Root, midpoint, head.
    };

    struct CrosshairActor
    {
        std::array<InteractionPoint, 4> points;  // Feet, midpoint, head, bound center.
    };

    template<class Candidate, class Matches>
    std::optional<std::size_t> SelectActorInView(const InteractionView& view, std::span<const Candidate> nearby,
                                                 double maxDistance, double minAlignment, Matches matches)
    {
        const auto dot = [](InteractionPoint a, InteractionPoint b) {
            return a.x * b.x + a.y * b.y + a.z * b.z;
        };
        const double forwardLength = std::sqrt(dot(view.forward, view.forward));
        if (!(forwardLength > 0.0) || !std::isfinite(forwardLength)) {
            return {};
        }

        std::optional<std::size_t> best;
        double bestAlignment = minAlignment;
        double bestDistanceSquared = maxDistance * maxDistance;
        for (std::size_t i = 0; i < nearby.size(); ++i) {
            if (!matches(nearby[i])) {
                continue;
            }
            for (const auto& point : nearby[i].points) {
                const InteractionPoint offset{point.x - view.eye.x, point.y - view.eye.y, point.z - view.eye.z};
                const double distanceSquared = dot(offset, offset);
                if (!(distanceSquared > 0.0 && distanceSquared <= maxDistance * maxDistance)) {
                    continue;
                }
                const double alignment = dot(offset, view.forward) / (std::sqrt(distanceSquared) * forwardLength);
                if (alignment >= minAlignment && (!best || alignment > bestAlignment
                    || (alignment == bestAlignment && distanceSquared < bestDistanceSquared))) {
                    best = i;
                    bestAlignment = alignment;
                    bestDistanceSquared = distanceSquared;
                }
            }
        }
        return best;
    }

    inline std::optional<std::size_t> SelectNearbyInteraction(
        std::string_view display, const InteractionView& view, std::span<const NearbyInteraction> nearby)
    {
        return SelectActorInView(view, nearby, 1200.0, 0.35, [&](const NearbyInteraction& candidate) {
            return InteractionLabelMatches(display, candidate.name, {});
        });
    }

    inline std::optional<std::size_t> SelectCrosshairActor(
        const InteractionView& view, std::span<const CrosshairActor> nearby)
    {
        return SelectActorInView(view, nearby, 1800.0, 0.965, [](const CrosshairActor&) { return true; });
    }
}
