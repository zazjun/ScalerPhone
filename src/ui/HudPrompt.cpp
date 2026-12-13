// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <spdlog/spdlog.h>

#include "HudPrompt.h"
#include "InputDispatch.h"

#include <utility>

namespace ScalerPhone
{
    namespace
    {
        bool Visible(const RE::GFxValue& object)
        {
            if (!object.IsDisplayObject()) {
                return false;
            }
            RE::GFxValue::DisplayInfo info;
            if (object.GetDisplayInfo(&info)) {
                return info.GetVisible() && info.GetAlpha() > 0.0;
            }
            RE::GFxValue value;
            if (!object.GetMember("_visible", &value)
                || !(value.IsBool() ? value.GetBool() : value.IsNumber() && value.GetNumber() > 0.0)) {
                return false;
            }
            return object.GetMember("_alpha", &value) && value.IsNumber() && value.GetNumber() > 0.0;
        }

        bool ReadVisibleLabel(const RE::GFxValue& field, RE::GFxValue& text)
        {
            if (!Visible(field)) {
                return false;
            }
            RE::GFxValue parent;
            if (field.GetMember("_parent", &parent) && parent.IsDisplayObject() && !Visible(parent)) {
                return false;
            }
            return field.GetMember("text", &text) && text.IsString() && text.GetString()
                && !TrimPrompt(text.GetString()).empty();
        }

        bool ReadSelectionWidget(RE::UI& ui, RE::GFxValue& display)
        {
            if (!ui.IsMenuOpen("BTPS Menu")) {
                return false;
            }
            const auto movie = ui.GetMovieView("BTPS Menu");
            RE::GFxValue widget, field;
            return movie && movie->GetVariable(&widget, "mc_SelectionWidget") && Visible(widget)
                && widget.GetMember("ActivateText", &field) && ReadVisibleLabel(field, display);
        }

        const char* ReadNativePrompt(RE::UI& ui, RE::GFxValue& display)
        {
            if (!ui.IsMenuOpen(RE::HUDMenu::MENU_NAME)) {
                return nullptr;
            }
            const auto hud = ui.GetMenu<RE::HUDMenu>();
            if (!hud || !Visible(hud->GetRuntimeData().root)) {
                return nullptr;
            }
            const auto& root = hud->GetRuntimeData().root;
            RE::GFxValue field, container;
            if (root.GetMember("RolloverText", &field) && ReadVisibleLabel(field, display)) {
                return "HUDMenu.RolloverText";
            }
            const bool norden = root.GetMember("RolloverName_mc", &container) && container.IsDisplayObject();
            const auto& parent = norden ? container : root;
            if (Visible(parent) && parent.GetMember("RolloverNameInstance", &field) && ReadVisibleLabel(field, display)) {
                return norden ? "HUDMenu.RolloverName_mc.RolloverNameInstance" : "HUDMenu.RolloverNameInstance";
            }
            return nullptr;
        }

        const char* ActorRejection(const RE::Actor* actor)
        {
            if (!actor) return "null";
            if (actor->IsPlayerRef()) return "player";
            if (actor->IsDeleted()) return "deleted";
            if (actor->IsDisabled()) return "disabled";
            if (actor->IsDead(false)) return "dead";
            if (!actor->Is3DLoaded()) return "no-3d";
            return nullptr;
        }

        const char* PromptActorRejection(const RE::Actor* actor)
        {
            if (const auto* reason = ActorRejection(actor)) return reason;
            return actor->IsActivationBlocked() ? "activation-blocked" : nullptr;
        }

        const char* MatchName(InteractionMatch match)
        {
            switch (match) {
            case InteractionMatch::exact: return "exact";
            case InteractionMatch::possessive: return "possessive";
            case InteractionMatch::alias: return "alias";
            case InteractionMatch::mismatch: return "mismatch";
            }
            return "mismatch";
        }

        InteractionPoint ToPoint(const RE::NiPoint3& point)
        {
            return {point.x, point.y, point.z};
        }

        RE::NiPointer<RE::TESObjectREFR> PickPromptlessActor()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto* playerCell = player ? player->GetParentCell() : nullptr;
            if (!playerCell) return {};

            const bool interior = playerCell->IsInteriorCell();
            const auto* world = interior ? nullptr : player->GetWorldspace();
            const auto eligible = [playerCell, interior, world](const RE::Actor* actor) {
                if (ActorRejection(actor)) return false;
                const auto* cell = actor->GetParentCell();
                return interior ? cell == playerCell
                    : cell && !cell->IsInteriorCell() && world && actor->GetWorldspace() == world;
            };
            if (const auto* pick = RE::CrosshairPickData::GetSingleton()) {
                for (const auto handle : {&pick->targetActor, &pick->target}) {
                    const auto ref = handle->get();
                    if (ref && eligible(ref->As<RE::Actor>())) {
                        spdlog::info("Promptless actor {:08X} picked via crosshair ({})", ref->GetFormID(),
                                     handle == &pick->targetActor ? "targetActor" : "target");
                        return ref;
                    }
                }
            }
            const auto* processes = RE::ProcessLists::GetSingleton();
            if (!processes) return {};

            RE::NiPoint3 eye, forward;
            player->GetEyeVector(eye, forward, true);
            const InteractionView view{ToPoint(eye), ToPoint(forward)};
            std::vector<CrosshairActor> nearby;
            std::vector<RE::NiPointer<RE::Actor>> actors;
            for (const auto& handle : processes->highActorHandles) {
                auto actor = handle.get();
                if (!eligible(actor.get())) continue;
                auto* root = actor->Get3D();
                if (!root) continue;

                const auto feet = root->world.translate;
                const auto& center = root->worldBound.center;
                const auto* headNode = root->GetObjectByName("NPC Head [Head]");
                const auto head = headNode ? headNode->world.translate
                    : RE::NiPoint3{center.x, center.y, center.z + root->worldBound.radius};
                const auto middle = feet + (head - feet) * 0.5F;
                nearby.push_back({{ToPoint(feet), ToPoint(middle), ToPoint(head), ToPoint(center)}});
                actors.push_back(std::move(actor));
            }
            if (const auto best = SelectCrosshairActor(view, nearby)) {
                spdlog::info("Promptless actor {:08X} picked via crosshair view-cone fallback", actors[*best]->GetFormID());
                return actors[*best];
            }
            return {};
        }
    }

    void HudPrompt::Observe(const RE::UIMessage& message)
    {
        if (message.type == RE::UI_MESSAGE_TYPE::kHide || message.type == RE::UI_MESSAGE_TYPE::kForceHide) {
            Clear();
            return;
        }
        if (!message.data || (message.type != RE::UI_MESSAGE_TYPE::kUpdate
            && message.type != RE::UI_MESSAGE_TYPE::kUserEvent)) {
            return;
        }
        const auto* data = skyrim_cast<const RE::HUDData*>(message.data);
        if (!data) {
            return;
        }
        if (data->type == RE::HUDData::Type::kActivate || data->type == RE::HUDData::Type::kActivateNoLabel) {
            std::scoped_lock lock(mutex_);
            shown_.reset();
            text_.clear();
            if (data->type == RE::HUDData::Type::kActivate && data->crossHairRef) {
                text_ = data->text.c_str();
                shown_ = data->crossHairRef;
            }
        } else if (data->type == RE::HUDData::Type::kCrosshairHide) {
            Clear();
        }
    }

    void HudPrompt::Clear()
    {
        std::scoped_lock lock(mutex_);
        shown_.reset();
        text_.clear();
    }

    RE::NiPointer<RE::TESObjectREFR> HudPrompt::Target(RE::UI& ui) const
    {
        RE::GFxValue display;
        const auto* source = ReadSelectionWidget(ui, display)
            ? "BTPS Menu.mc_SelectionWidget.ActivateText" : ReadNativePrompt(ui, display);
        if (!source) {
            spdlog::debug("No visible interaction prompt in BTPS or HUDMenu");
            return PickPromptlessActor();
        }
        const std::string_view label = display.GetString();
        spdlog::info("Interaction prompt from {}: {:?}", source, label);

        RE::ObjectRefHandle shown;
        std::string message;
        {
            std::scoped_lock lock(mutex_);
            shown = shown_;
            message = text_;
        }
        const auto* pick = RE::CrosshairPickData::GetSingleton();
        using Reference = RE::NiPointer<RE::TESObjectREFR>;
        const std::array refs{
            shown.get(),
            pick ? pick->target.get() : Reference{},
            pick ? pick->targetActor.get() : Reference{},
        };
        constexpr std::array routes{"shown", "pick->target", "pick->targetActor"};
        std::array<InteractionLabel, refs.size()> direct{};
        for (std::size_t i = 0; i < refs.size(); ++i) {
            const auto& ref = refs[i];
            const auto* name = ref ? ref->GetDisplayFullName() : nullptr;
            auto& candidate = direct[i];
            candidate.name = name ? name : "";
            if (ref && ref == refs.front()) {
                candidate.sameReferenceMessage = message;
            }
            const auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            const auto* rejection = ref && !actor ? "not-actor" : PromptActorRejection(actor);
            const auto commander = actor ? actor->GetCommandingActor() : RE::NiPointer<RE::Actor>{};
            const auto* commanderName = commander ? commander->GetDisplayFullName() : nullptr;
            candidate.eligible = !rejection;
            spdlog::info("Interaction direct {}: {:08X} {:?}, commander={:08X} {:?}, eligible={}, rejection={}, match={}",
                         routes[i], ref ? ref->GetFormID() : 0, candidate.name,
                         commander ? commander->GetFormID() : 0, commanderName ? commanderName : "",
                         candidate.eligible, rejection ? rejection : "none",
                         MatchName(MatchInteractionLabel(label, candidate.name, candidate.sameReferenceMessage)));
        }
        if (const auto best = SelectDirectInteraction(label, direct)) {
            spdlog::info("Interaction selected {:08X} via {}", refs[*best]->GetFormID(), routes[*best]);
            return refs[*best];
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* processes = RE::ProcessLists::GetSingleton();
        if (!player || !processes) {
            spdlog::info("Interaction found no direct match; process-list fallback unavailable");
            return {};
        }
        RE::NiPoint3 eye, forward;
        player->GetEyeVector(eye, forward, true);
        const InteractionView view{ToPoint(eye), ToPoint(forward)};
        std::vector<NearbyInteraction> nearby;
        std::vector<RE::NiPointer<RE::Actor>> actors;
        for (const auto& handle : processes->highActorHandles) {
            auto actor = handle.get();
            if (PromptActorRejection(actor.get())) {
                continue;
            }
            const auto* name = actor->GetDisplayFullName();
            if (!name || !InteractionLabelMatches(label, name, {})) {
                continue;
            }
            auto* root = actor->Get3D();
            if (!root) {
                continue;
            }
            const auto feet = root->world.translate;
            const auto* headNode = root->GetObjectByName("NPC Head [Head]");
            const auto head = headNode ? headNode->world.translate : RE::NiPoint3{
                feet.x, feet.y, root->worldBound.center.z + root->worldBound.radius};
            const auto middle = feet + (head - feet) * 0.5F;
            nearby.push_back({name, {ToPoint(feet), ToPoint(middle), ToPoint(head)}});
            actors.push_back(std::move(actor));
        }
        if (const auto best = SelectNearbyInteraction(label, view, nearby)) {
            spdlog::info("Interaction selected {:08X} {:?} via process-list fallback",
                         actors[*best]->GetFormID(), nearby[*best].name);
            return actors[*best];
        }
        spdlog::info("Interaction found no direct match; {} eligible process-list name matches, none in view range",
                     nearby.size());
        return {};
    }
}
