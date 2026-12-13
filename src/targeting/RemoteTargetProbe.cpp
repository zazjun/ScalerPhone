// SPDX-License-Identifier: Apache-2.0
#include "RemoteTargetProbe.h"

#include <algorithm>
#include <cmath>

namespace ScalerPhone
{
    RemoteProbeMailbox::SubmitResult RemoteProbeMailbox::Submit(RemoteProbeRequest request, std::uint64_t epoch)
    {
        std::scoped_lock lock(mutex_);
        if (epoch != Epoch()) return SubmitResult::invalidated;
        if (size_ == capacity) return SubmitResult::full;
        pending_[size_++] = request;
        return SubmitResult::queued;
    }

    RemoteProbeMailbox::Batch RemoteProbeMailbox::Drain(unsigned generation)
    {
        std::scoped_lock lock(mutex_);
        Batch batch;
        batch.epoch = Epoch();
        for (std::size_t i = 0; i < size_; ++i) {
            const auto& request = pending_[i];
            if (request.generation == generation) batch.entries[batch.size++] = request;
        }
        size_ = 0;
        return batch;
    }

    void RemoteProbeMailbox::Clear()
    {
        std::scoped_lock lock(mutex_);
        size_ = 0;
        ++epoch_;
    }

    namespace
    {
        bool Finite(RemotePoint point)
        {
            return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
        }

        double Dot(RemotePoint a, RemotePoint b)
        {
            return a.x * b.x + a.y * b.y + a.z * b.z;
        }

        bool WithinRange(double distance)
        {
            return distance >= 0.0 && distance <= remoteTargetRange;
        }
    }

    std::optional<RemoteRay> RemoteRay::From(RemotePoint origin, RemotePoint forward)
    {
        const auto length = std::hypot(forward.x, forward.y, forward.z);
        if (!Finite(origin) || !std::isfinite(length) || length <= 0.0) return {};
        return RemoteRay(origin, {forward.x / length, forward.y / length, forward.z / length});
    }

    std::optional<double> RemoteRay::SphereEntry(RemotePoint center, double radius, std::optional<double> obstacle) const
    {
        if (!Finite(center) || !std::isfinite(radius) || radius <= 0.0) return {};
        const RemotePoint offset{center.x - origin_.x, center.y - origin_.y, center.z - origin_.z};
        const auto along = Dot(offset, direction_);
        // A coarse visual bound can protrude through a wall while its actor is behind it.
        if (obstacle && along >= *obstacle) return {};
        const RemotePoint perpendicular{offset.x - along * direction_.x, offset.y - along * direction_.y,
                                        offset.z - along * direction_.z};
        const auto chordSquared = radius * radius - Dot(perpendicular, perpendicular);
        if (!(chordSquared >= 0.0)) return {};
        const auto halfChord = std::sqrt(chordSquared);
        const auto entry = std::max(0.0, along - halfChord);
        if (along + halfChord < 0.0 || !WithinRange(entry) || (obstacle && entry >= *obstacle)) return {};
        return entry;
    }

    bool RemoteTargetSelection::ActorHit(FormID actor, double distance)
    {
        if (!actor || actor == 0x14 || !WithinRange(distance) || (obstacle_ && distance >= *obstacle_)
            || (actor_ && distance >= actorDistance_)) return false;
        actor_ = actor;
        actorDistance_ = distance;
        return true;
    }

    void RemoteTargetSelection::ObstacleHit(double distance)
    {
        if (WithinRange(distance) && (!obstacle_ || distance < *obstacle_)) obstacle_ = distance;
    }

    std::optional<FormID> RemoteTargetSelection::Target() const
    {
        if (!actor_ || (obstacle_ && actorDistance_ >= *obstacle_)) return {};
        return actor_;
    }
}
