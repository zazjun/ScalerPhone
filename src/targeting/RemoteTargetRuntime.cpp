// SPDX-License-Identifier: Apache-2.0
#include "RuntimeState.h"
#include "RemoteTargetProbe.h"

#include <RE/H/hkpClosestRayHitCollector.h>
#include <RE/T/TESHavokUtilities.h>

#include <cmath>

namespace ScalerPhone::RuntimeDetail
{
    namespace
    {
        RemotePoint Point(const RE::NiPoint3& point)
        {
            return {point.x, point.y, point.z};
        }

        bool IsSolidWorldLayer(RE::COL_LAYER layer)
        {
            switch (layer) {
            case RE::COL_LAYER::kWeapon:
            case RE::COL_LAYER::kProjectile:
            case RE::COL_LAYER::kSpell:
            case RE::COL_LAYER::kBiped:
            case RE::COL_LAYER::kWater:
            case RE::COL_LAYER::kTrigger:
            case RE::COL_LAYER::kNonCollidable:
            case RE::COL_LAYER::kCloudTrap:
            case RE::COL_LAYER::kPortal:
            case RE::COL_LAYER::kAcousticSpace:
            case RE::COL_LAYER::kActorZone:
            case RE::COL_LAYER::kProjectileZone:
            case RE::COL_LAYER::kGasTrap:
            case RE::COL_LAYER::kShellCasting:
            case RE::COL_LAYER::kCharController:
            case RE::COL_LAYER::kStairHelper:
            case RE::COL_LAYER::kDeadBip:
            case RE::COL_LAYER::kBipedNoCC:
            case RE::COL_LAYER::kAvoidBox:
            case RE::COL_LAYER::kCameraSphere:
            case RE::COL_LAYER::kDoorDetection:
            case RE::COL_LAYER::kConeProjectile:
            case RE::COL_LAYER::kSpellExplosion:
                return false;
            default:
                return true;
            }
        }

        // PickObject's A8 collector uses this Havok layout and calls AddRayHit.
        // Only a world obstacle shortens the cast, so actor shapes (including the
        // player in third person) cannot hide an obstacle farther down the ray.
        class RemoteHitCollector final : public RE::hkpRayHitCollector
        {
        public:
            void AddRayHit(const RE::hkpCdBody& body, const RE::hkpShapeRayCastCollectorOutput& hit) override
            {
                const auto fraction = hit.hitFraction;
                if (!(fraction >= 0.0F && fraction <= earlyOutHitFraction)) return;
                const auto* root = &body;
                while (root->parent) root = root->parent;
                const auto& collidable = static_cast<const RE::hkpCollidable&>(*root);
                const auto layer = static_cast<RE::COL_LAYER>(collidable.broadPhaseHandle.collisionFilterInfo & 0x7FU);
                const auto distance = fraction * distanceScale;
                if (layer == RE::COL_LAYER::kWeapon) return;
                auto* ref = RE::TESHavokUtilities::FindCollidableRef(collidable);
                if (auto* actor = ref ? ref->As<RE::Actor>() : nullptr) {
                    ConsiderActor(*actor, distance);
                } else if (IsSolidWorldLayer(layer)) {
                    selection.ObstacleHit(distance);
                    earlyOutHitFraction = fraction;
                    rayHit.rootCollidable = &collidable;
                    rayHit.hitFraction = fraction;
                }
            }

            bool ConsiderActor(RE::Actor& actor, double distance)
            {
                if (&actor == player || !actor.Is3DLoaded() || actor.IsDisabled() || actor.IsDeleted() || actor.IsDead(false)) return false;
                const auto* cell = actor.GetParentCell();
                if (!cell) return false;
                const bool sameScene = playerCell->IsInteriorCell() ? cell == playerCell
                    : !cell->IsInteriorCell() && playerWorld && actor.GetWorldspace() == playerWorld;
                if (!sameScene || !selection.ActorHit(actor.GetFormID(), distance)) return false;
                target = &actor;
                return true;
            }

            RE::hkpWorldRayCastOutput rayHit{};
            double distanceScale{};
            RE::PlayerCharacter* player{};
            const RE::TESObjectCELL* playerCell{};
            const RE::TESWorldSpace* playerWorld{};
            RemoteTargetSelection selection;
            RE::Actor* target{};
        };
        static_assert(offsetof(RE::hkpRayHitCollector, earlyOutHitFraction) == 0x08);
        static_assert(offsetof(RemoteHitCollector, rayHit) == offsetof(RE::hkpClosestRayHitCollector, rayHit));
        static_assert(offsetof(RemoteHitCollector, distanceScale) == sizeof(RE::hkpClosestRayHitCollector));
        static_assert(offsetof(RE::hkpWorldRayCastInput, from) == 0x00 && offsetof(RE::hkpWorldRayCastInput, to) == 0x10);
        static_assert(offsetof(RE::hkpWorldRayCastInput, enableShapeCollectionFilter) == 0x20
            && offsetof(RE::hkpWorldRayCastInput, filterInfo) == 0x24);
        static_assert(offsetof(RE::bhkPickData, rayInput) == 0x00 && offsetof(RE::bhkPickData, rayOutput) == 0x30);
        static_assert(offsetof(RE::bhkPickData, ray) == 0x90 && offsetof(RE::bhkPickData, unkC0) == 0xC0);
        static_assert(offsetof(RE::bhkPickData, rayHitCollectorA0) == 0xA0 && offsetof(RE::bhkPickData, rayHitCollectorA8) == 0xA8);
        static_assert(offsetof(RE::bhkPickData, rayHitCollectorB0) == 0xB0 && offsetof(RE::bhkPickData, rayHitCollectorB8) == 0xB8);
    }

    RE::Actor* FindRemoteTarget(RE::PlayerCharacter& player, std::uint64_t trace)
    {
        const auto* camera = RE::PlayerCamera::GetSingleton();
        const auto* cell = player.GetParentCell();
        auto* world = cell ? cell->GetbhkWorld() : nullptr;
        if (!camera || !camera->cameraRoot || !world || !world->GetWorld1()) {
            if (trace) spdlog::debug("Probe {} RAY skipped: cameraRoot={} world={}", trace,
                camera && camera->cameraRoot, world && world->GetWorld1());
            return nullptr;
        }

        const auto& root = *camera->cameraRoot;
        const RE::NiCamera* view = nullptr;
        for (const auto& child : root.GetChildren()) {
            if (child && (view = skyrim_cast<RE::NiCamera*>(child.get()))) break;
        }
        const auto& transform = view ? view->world : root.world;
        // NiCamera's projection uses local +X for depth. The stock parent uses +Y.
        const auto& rotate = transform.rotate.entry;
        const auto forwardAxis = view ? 0 : 1;
        const auto ray = RemoteRay::From(Point(transform.translate),
            {rotate[0][forwardAxis], rotate[1][forwardAxis], rotate[2][forwardAxis]});
        const auto worldScale = RE::bhkWorld::GetWorldScale();
        const auto inverseWorldScale = RE::bhkWorld::GetWorldScaleInverse();
        if (!ray || !std::isfinite(worldScale) || worldScale <= 0.0F
            || !std::isfinite(inverseWorldScale) || inverseWorldScale <= 0.0F) {
            if (trace) spdlog::debug("Probe {} RAY skipped: validRay={} worldScale={} inverse={}", trace,
                ray.has_value(), worldScale, inverseWorldScale);
            return nullptr;
        }

        RemoteHitCollector collector{};
        collector.distanceScale = remoteTargetRange * worldScale * inverseWorldScale;
        collector.player = &player;
        collector.playerCell = cell;
        collector.playerWorld = player.GetWorldspace();

        RE::bhkPickData pick{};
        InitializeRemotePick(pick, reinterpret_cast<RE::hkpClosestRayHitCollector*>(&collector), *ray, worldScale);
        const bool pickResult = world->PickObject(pick);
        const auto havokActor = collector.selection.Target();
        RE::FormID fallbackActor = 0;

        // An obstacle-free sweep can return false. C0 means no sweep took place.
        if (const auto* tes = pick.unkC0 ? nullptr : RE::TES::GetSingleton()) {
            tes->ForEachReference([&](RE::TESObjectREFR* ref) {
                auto* actor = ref && ref != &player ? ref->As<RE::Actor>() : nullptr;
                const auto* root = actor ? actor->Get3D(false) : nullptr;
                if (root) {
                    // NiAVObject's world bound already includes the live visual scale.
                    const auto& bounds = root->worldBound;
                    if (const auto distance = ray->SphereEntry(Point(bounds.center), bounds.radius,
                            collector.selection.ObstacleDistance())) {
                        if (collector.ConsiderActor(*actor, *distance)) fallbackActor = actor->GetFormID();
                    }
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        const auto selected = pick.unkC0 ? std::nullopt : collector.selection.Target();
        if (trace) {
            const auto origin = ray->Origin();
            const auto direction = ray->Direction();
            spdlog::debug("Probe {} RAY camera={} origin=({},{},{}) dir=({},{},{}) range={} worldScale={} "
                "pickResult={} unkC0={} obstacleDist={} havokHitActor={:08X} fallbackHitActor={:08X}", trace,
                view ? "NiCamera" : "cameraRoot", origin.x, origin.y, origin.z, direction.x, direction.y, direction.z,
                remoteTargetRange, worldScale, pickResult, pick.unkC0, collector.selection.ObstacleDistance().value_or(-1.0),
                havokActor.value_or(0), fallbackActor);
            if (selected) {
                const auto* name = collector.target->GetDisplayFullName();
                spdlog::debug("Probe {} ACTOR form={:08X} name='{}' distance={} source={}", trace, *selected, name ? name : "",
                    collector.selection.TargetDistance(), fallbackActor ? "bounds" : "havok");
            } else {
                spdlog::debug("Probe {} ACTOR none ({})", trace, pick.unkC0 ? "pick-declined" : "no-visible-actor");
            }
        }
        return selected ? collector.target : nullptr;
    }
}
