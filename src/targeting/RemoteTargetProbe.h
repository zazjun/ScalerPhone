// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace ScalerPhone
{
    enum class PhoneHand;

    struct RemoteProbeRequest
    {
        PhoneHand hand{};
        unsigned generation{};
        std::uint64_t trace{};
    };

    class RemoteProbeMailbox
    {
    public:
        static constexpr std::size_t capacity = 8;
        enum class SubmitResult { queued, full, invalidated };

        struct Batch
        {
            std::array<RemoteProbeRequest, capacity> entries{};
            std::size_t size{};
            std::uint64_t epoch{};
        };

        [[nodiscard]] std::uint64_t Epoch() const { return epoch_.load(); }
        SubmitResult Submit(RemoteProbeRequest request, std::uint64_t epoch);
        Batch Drain(unsigned generation);
        void Clear();

    private:
        std::mutex mutex_;
        std::atomic_uint64_t epoch_{};
        std::array<RemoteProbeRequest, capacity> pending_{};
        std::size_t size_{};
    };

    inline constexpr double remoteTargetRange = 8192.0;

    struct RemotePoint
    {
        double x{}, y{}, z{};
    };

    class RemoteRay
    {
    public:
        static std::optional<RemoteRay> From(RemotePoint origin, RemotePoint forward);
        [[nodiscard]] RemotePoint Origin() const { return origin_; }
        [[nodiscard]] RemotePoint Direction() const { return direction_; }
        [[nodiscard]] std::optional<double> SphereEntry(RemotePoint center, double radius,
                                                       std::optional<double> obstacle = {}) const;

    private:
        RemoteRay(RemotePoint origin, RemotePoint direction) : origin_(origin), direction_(direction) {}

        RemotePoint origin_, direction_;
    };

    template<class Pick, class Collector>
    void InitializeRemotePick(Pick& pick, Collector* collector, const RemoteRay& ray, float worldScale)
    {
        const auto origin = ray.Origin();
        const auto direction = ray.Direction();
        const auto range = remoteTargetRange * worldScale;
        const float x = static_cast<float>(origin.x * worldScale);
        const float y = static_cast<float>(origin.y * worldScale);
        const float z = static_cast<float>(origin.z * worldScale);
        const float dx = static_cast<float>(direction.x * range);
        const float dy = static_cast<float>(direction.y * range);
        const float dz = static_cast<float>(direction.z * range);
        pick.rayInput.from = {x, y, z, 1.0F};
        pick.rayInput.to = {x + dx, y + dy, z + dz, 1.0F};
        pick.ray = {dx, dy, dz, 0.0F};
        // A group of zero admits candidates to the collector's actor and obstacle checks.
        pick.rayInput.filterInfo = 0;
        pick.rayHitCollectorA8 = collector;
    }

    class RemoteTargetSelection
    {
    public:
        bool ActorHit(FormID actor, double distance);
        void ObstacleHit(double distance);
        [[nodiscard]] std::optional<double> ObstacleDistance() const { return obstacle_; }
        [[nodiscard]] std::optional<FormID> Target() const;
        [[nodiscard]] double TargetDistance() const { return actorDistance_; }  // Valid when Target() has a value.

    private:
        FormID actor_{};
        double actorDistance_{};
        std::optional<double> obstacle_;
    };
}
