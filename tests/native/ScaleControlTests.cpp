#include "ScaleControl.h"
#include "BindingRecord.h"
#include "BackendPolicy.h"
#include "PlacedScale.h"
#include <cstring>
#include "Settings.h"
#include "SettingsDraft.h"
#include "ShortcutKeys.h"
#include "TargetMenu.h"
#include "InputController.h"
#include "InputDispatch.h"
#include "RemoteTargetProbe.h"
#include "GtsMotion.h"
#include "GtsScale.h"
#include "HandsetState.h"
#include "DeferredScale.h"
#include "PhoneHud.h"
#include <thread>
#include "HudAck.h"
#include "StartupLog.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>
#if defined(SCALER_TEST_SETTINGS_FILE)
#include <fstream>
#include <Windows.h>
#endif

using namespace ScalerPhone;

namespace
{
    struct BindingStream
    {
        struct Record
        {
            std::uint32_t type = bindingTag;
            std::uint32_t version = bindingVersion;
            std::uint32_t size = sizeof(BindingRecord);
            BindingRecord value{};
            OriginalRecord original{};
            AcquisitionGrantRecord acquisitionGrant{};
            std::uint8_t powerState{};
            bool shortRead{};
        };
        std::vector<Record> records;
        std::size_t next = 0;
        FormID missing{};

        bool WriteRecord(std::uint32_t type, std::uint32_t version, const BindingRecord& value)
        {
            records.push_back({ type, version, sizeof(value), value });
            return true;
        }

        bool WriteRecord(std::uint32_t type, std::uint32_t version, const OriginalRecord& value)
        {
            records.push_back({type, version, sizeof(value), {}, value});
            return true;
        }

        bool WriteRecord(std::uint32_t type, std::uint32_t version, const AcquisitionGrantRecord& value)
        {
            records.push_back({type, version, sizeof(value), {}, {}, value});
            return true;
        }

        bool WriteRecord(std::uint32_t type, std::uint32_t version, std::uint8_t value)
        {
            records.push_back({type, version, sizeof(value), {}, {}, {}, value});
            return true;
        }

        std::uint32_t ReadRecordData(AcquisitionGrantRecord& value) const
        {
            value = records[next - 1].acquisitionGrant;
            return records[next - 1].shortRead ? 1u : sizeof(value);
        }

        std::uint32_t ReadRecordData(std::uint8_t& value) const
        {
            value = records[next - 1].powerState;
            return records[next - 1].shortRead ? 0u : sizeof(value);
        }

        std::uint32_t ReadRecordData(OriginalRecord& value) const
        {
            value = records[next - 1].original;
            return records[next - 1].shortRead ? 4u : sizeof(value);
        }

        bool GetNextRecordInfo(std::uint32_t& type, std::uint32_t& version, std::uint32_t& size)
        {
            if (next == records.size()) {
                return false;
            }
            const auto& record = records[next++];
            type = record.type;
            version = record.version;
            size = record.size;
            return true;
        }

        std::uint32_t ReadRecordData(BindingRecord& value) const
        {
            value = records[next - 1].value;
            return records[next - 1].shortRead ? 4u : sizeof(value);
        }

        bool ResolveFormID(FormID oldID, FormID& newID) const
        {
            newID = IsDynamicReference(oldID) ? oldID : oldID + 0x01000000;
            return oldID != missing;
        }
    };

    void Require(bool value, const char* detail)
    {
        if (!value) {
            throw std::runtime_error(detail);
        }
    }

    struct SettingsMenuHarness
    {
        explicit SettingsMenuHarness(Settings initial = {}) : draft(initial), applied(initial), onDisk(initial) {}

        SettingsDraftStore draft;
        Settings applied;
        Settings onDisk;
        MenuResult result{};
        int applies{};
        int writes{};
        bool canWrite{true};

        void Save() { draft.RequestSave(SettingsAction::saveManually); }
        void Close() { draft.RequestSave(SettingsAction::saveOnClose); }
        void Drain(std::function<void()> duringWrite = {})
        {
            for (const auto& command : draft.TakePending()) {
                if (const auto* config = std::get_if<Settings>(&command)) {
                    applied = *config;
                    ++applies;
                } else if (draft.ShouldSave(applied, std::get<SettingsAction>(command))) {
                    ++writes;
                    if (duringWrite) duringWrite();
                    if (canWrite) onDisk = applied;
                    result = draft.CompleteSave(applied, canWrite);
                }
            }
        }
    };

    void Near(double value, double expected)
    {
        if (std::abs(value - expected) > 0.000001 || !std::isfinite(value)) {
            throw std::runtime_error("unexpected overall scale");
        }
    }

    Observation Sample(ReferenceScale actual = 200, double factor = 1.0)
    {
        return { { 0xA2C94, { 0x123, true, true }, Sex::female, true, true, true },
                 { 0x123, true, true }, { factor, actual, {NaturalSource::authored, 100} } };
    }

    void Immediate(ScaleControl& control)
    {
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        Require(control.Configure(options), "immediate mode setup");
    }

    void Tick(ScaleControl& control, Observation& sample, double seconds = 0.02)
    {
        if (const auto next = control.Advance(sample, seconds, true)) {
            sample.scale.actual = *next;
            Require(control.Confirm(sample.scale.actual), "valid native result was rejected");
        }
    }

    struct GtsSetterFixture
    {
        GtsSetterFixture(GtsCapSemantics version, float natural, float personal, float target) :
            version(version), natural(natural), personal(personal), relativeTarget(target / natural)
        {}

        float ReadTarget() const { return relativeTarget * natural; }

        GtsWriteResult Submit(float command)
        {
            return SubmitGtsTarget(command, [this](float requested) {
                if (version == GtsCapSemantics::overall) {
                    // GTS 3.5.5.0 stores the clamped target in the relative coordinate.
                    const auto divisor = std::max(natural, .0075F);
                    const auto minimum = .0075F / divisor;
                    relativeTarget = std::clamp(requested / divisor, minimum, std::max(personal / divisor, minimum));
                } else {
                    // GTS 3.5.2.5 compares in the relative coordinate and clamps in overall scale.
                    constexpr float epsilon = 1.0e-5F;
                    if (requested / natural < personal + epsilon) {
                        relativeTarget = requested / natural;
                    } else if (ReadTarget() < personal - epsilon || ReadTarget() > personal + epsilon) {
                        relativeTarget = personal / natural;
                    }
                }
                return true;
            }, [this] { return std::optional(ReadTarget()); });
        }

        GtsCapSemantics version;
        float natural;
        float personal;
        float relativeTarget;
    };

    struct ResetInputHarness
    {
        explicit ResetInputHarness(ScaleBackend backend) : backend(backend)
        {
            Require(native.Bind(sample, true) && gts.Configure({}, {}) && hold.Configure(.05, .10), "prepare reset and hold");
            bridge.Refresh(now, true);
        }

        void Submit(ScaleInputBridge::Permit permit, ScaleInput action)
        {
            if (action.kind == ScaleInputKind::wheel) {
                WheelPoll wheel;
                wheel.Begin(120 * action.direction);
                Require(RouteScaleWheel(bridge, permit, now, wheel, true, action.direction, true, true), "queue engine wheel");
            } else {
                Require(bridge.Submit(permit, now, action), "queue engine arrow");
            }
        }

        void ResetFrame(bool timer, std::optional<ScaleInput> before = {}, std::optional<ScaleInput> after = {})
        {
            const auto permit = bridge.Current(now);
            if (timer) {
                if (before) Submit(permit, *before);
                Require(!resetKey.Poll(true, false, now) && resetKey.Poll(true, true, now), "timer reset edge");
                AcceptReset();
                // Engine input can enqueue from a worker before the timer drains the mailbox.
                if (after) Submit(permit, *after);
            } else {
                struct Event { std::optional<ScaleInput> action; Event* next; };
                Event afterEvent{after, nullptr};
                Event resetEvent{{}, after ? &afterEvent : nullptr};
                Event beforeEvent{before, &resetEvent};
                auto* head = before ? &beforeEvent : &resetEvent;
                DispatchInput(&head, [&](Event& event) {
                    if (event.action) {
                        Submit(permit, *event.action);
                    } else if (resetKey.Engine(true, true, now)) {
                        AcceptReset();
                    }
                    return true;
                }, [](Event** remaining) { Require(!*remaining, "engine consumed the full event list"); });
            }
            Drain();
        }

        void Drain()
        {
            using namespace std::chrono_literals;
            now += 100ms;
            const auto batch = bridge.Refresh(now, true);
            bool freshHold = false;
            for (std::size_t i = 0; i < batch.size; ++i) {
                const auto& action = batch.events[i];
                if (action.kind == ScaleInputKind::wheel) Nudge(action.direction);
                if (action.kind == ScaleInputKind::press && hold.Press(action.direction)) {
                    freshHold = true;
                    Nudge(action.direction);
                }
                if (action.kind == ScaleInputKind::release) hold.Release(action.direction);
            }
            if (!freshHold) Nudge(hold.Advance(.10));
        }

        double Goal() const
        {
            return (backend == ScaleBackend::native ? native.Requested() : gts.Requested()).value();
        }

        ScaleInputBridge bridge;
        ScaleInputBridge::Clock::time_point now{};
        HoldRepeat hold;

    private:
        void AcceptReset()
        {
            Require(backend == ScaleBackend::native ? native.Reset(sample, true) : gts.Reset(gtsSample), "backend accepts reset");
            bridge.OnResetAccepted(hold);
        }

        void Nudge(int count)
        {
            if (count) {
                Require(backend == ScaleBackend::native ? native.Nudge(sample, count, true)
                    : gts.Nudge(gtsSample, count, native.Step(), true), "backend accepts scale input");
            }
        }

        ScaleBackend backend;
        ScaleControl native;
        GtsMotion gts;
        ShortcutPress resetKey;
        Observation sample = Sample();
        GtsScaleSample gtsSample{2.0F, 2.0F, 5.0F, 1.0F, 1.0F, {NaturalSource::authored, 100}};
    };
}

int main(int argc, char** argv)
{
#if defined(SCALER_TEST_SETTINGS_FILE)
    if (argc == 3 && std::string_view(argv[1]) == "--check-stock-placements") {
        std::ifstream file(argv[2], std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (size <= 0 || size > 384 * 1024 * 1024) return 1;
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return 1;
        const auto entries = IndexPlacedScales(bytes);
        if (!entries || entries->size() != 10504 || entries->at(0x198E7) != 96) return 1;
        std::cout << "PASS native parser indexed 10,504 stock ACHR records and decoded reference 000198E7 XSCL=0.96\n";
        return 0;
    }
#endif
    int failed = 0;
    int passed = 0;
    auto test = [&](const char* name, auto run) {
        try {
            run();
            ++passed;
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    };

    test("phone bounds are independent and accept finite values above the native range", [] {
        const Settings defaults;
        Require(defaults.minimum == .10 && defaults.maximum == 100.0, "new phone defaults");
        for (const auto& [minimum, maximum] : {std::pair{.10, 0.0}, std::pair{0.0, 100.0},
                 std::pair{0.0, 0.0}, std::pair{2.0, 2.0}, std::pair{.000001, 3.0e38}}) {
            auto config = defaults;
            config.minimum = minimum;
            config.maximum = maximum;
            Require(ValidateSettings(config) == SettingsError::none, "accept independent bounds");
        }
        auto config = defaults;
        config.minimum = 5;
        config.maximum = 2;
        Require(ValidateSettings(config) == SettingsError::invertedBounds, "reject inverted enabled bounds");
        for (const double invalid : {-1.0, std::numeric_limits<double>::quiet_NaN(),
                                    std::numeric_limits<double>::infinity()}) {
            config = defaults;
            config.minimum = invalid;
            Require(ValidateSettings(config) == SettingsError::scale, "reject invalid lower bound");
            config = defaults;
            config.maximum = invalid;
            Require(ValidateSettings(config) == SettingsError::scale, "reject invalid upper bound");
        }
    });

    test("native nudges approach only the bound in the direction of travel", [] {
        ScaleControl control;
        ScaleOptions options;
        options.minimum = .10;
        options.maximum = 10.0;
        options.mode = ScaleMode::immediate;
        Require(control.Configure(options), "configure Native");
        for (const auto& [step, expected] : {std::pair{.01, 6}, std::pair{.10, 15}}) {
            auto sample = Sample(5);
            Require(control.Bind(sample, true) && control.SetStep(step), "bind below the floor");
            Require(control.Directions(sample) == ScaleDirections{true, false}, "HUD permits only growth below the floor");
            Require(!control.Nudge(sample, -1, true), "reject shrink below the floor");
            Require(control.Nudge(sample, 1, true), "accept grow below the floor");
            Tick(control, sample, 0.0);
            Require(sample.scale.actual == expected, "grow by the normal step");
        }
        auto sample = Sample(804, 1.25);
        Require(control.Bind(sample, true) && control.SetStep(.01), "bind at overall 10.05");
        Require(control.Directions(sample) == ScaleDirections{false, true}, "HUD permits only shrink above the ceiling");
        Require(!control.Nudge(sample, 1, true), "reject growth above 10.00");
        Require(control.Nudge(sample, -1, true), "accept shrink above 10.00");
        Tick(control, sample, 0.0);
        Require(sample.scale.actual == 803, "write closest native hundredth to overall 10.04");
    });

    test("GTS nudges approach only the bound in the direction of travel", [] {
        GtsMotion motion;
        ScaleOptions options;
        options.minimum = .10;
        options.maximum = 10.0;
        options.mode = ScaleMode::immediate;
        for (const double step : {.01, .10}) {
            const GtsScaleSample sample{.05F, .05F, 40, 1, 1, {}};
            Require(motion.Configure(options, options.maximum), "configure GTS");
            Require(motion.Directions(sample, step, true) == ScaleDirections{true, false}, "GTS below-floor HUD");
            Require(motion.Directions(sample, step, false) == ScaleDirections{}, "GTS growth permission also applies");
            Require(!motion.Nudge(sample, -1, step, true), "reject shrink below the floor");
            Require(motion.Nudge(sample, 1, step, true), "accept grow below the floor");
            Near(motion.Advance(sample, 0, true).value_or(0), step == .01 ? .06 : .15);
        }
        const GtsScaleSample sample{10.05F, 10.05F, 40, 1, 1, {}};
        Require(motion.Configure(options, options.maximum), "configure upper bound");
        Require(motion.Directions(sample, .01, true) == ScaleDirections{false, true}, "GTS above-ceiling HUD");
        Require(!motion.Nudge(sample, 1, .01, true), "reject grow above the ceiling");
        Require(motion.Nudge(sample, -1, .01, true), "accept shrink above the ceiling");
        Near(motion.Advance(sample, 0, true).value_or(0), 10.04);
    });

    test("disabled phone bounds retain backend safety independently", [] {
        for (const auto& [minimum, maximum] : {std::pair{0.0, .20}, std::pair{.10, 0.0}, std::pair{0.0, 0.0}}) {
            ScaleOptions options;
            options.minimum = minimum;
            options.maximum = maximum;
            options.mode = ScaleMode::immediate;
            auto sample = Sample(18);
            ScaleControl native;
            Require(native.Configure(options) && native.Bind(sample, true) && native.Nudge(sample, -100, true),
                "Native shrink using configured floor or engine floor");
            const auto floor = minimum > 0 ? 10 : 1;
            Tick(native, sample, 0);
            Require(sample.scale.actual == floor && !native.Nudge(sample, -1, true), "no zero native write");
            Require(native.Nudge(sample, 200, true), "Native grow using configured cap or engine cap");
            Tick(native, sample, 0);
            Require(sample.scale.actual == (maximum > 0 ? 20 : 1000), "native raw hard cap remains in effect");

            GtsMotion motion;
            GtsScaleSample gts{.18F, .18F, 20, 1, 1, {}};
            Require(motion.Configure(options, maximum) && motion.Nudge(gts, -100, .10, true), "GTS shrink to floor");
            const auto command = motion.Advance(gts, 0, true);
            Require(command && *command > 0 && motion.Confirm(*command), "no zero GTS write");
            Near(*command, floor / 100.0);
            gts.target = gts.visual = *command;
            Require(!motion.Nudge(gts, -1, .10, true) && motion.Nudge(gts, 300, .10, true), "GTS floor and cap");
            Near(motion.Advance(gts, 0, true).value_or(0), maximum > 0 ? .20 : 20.0);
        }
    });

    test("delayed nudges accumulate while external targets cannot reverse an accepted direction", [] {
        ScaleOptions options;
        options.minimum = .10;
        options.maximum = .50;
        options.mode = ScaleMode::delayed;
        auto sample = Sample(5);
        ScaleControl native;
        Require(native.Configure(options) && native.Bind(sample, true) && native.SetStep(.01), "configure native gesture");
        Require(native.Nudge(sample, 1, true, true) && native.Nudge(sample, 2, true, true), "accumulate below the floor");
        Near(*native.Requested(), .08);
        sample.scale.actual = 6;
        Require(native.Nudge(sample, 1, true, true) && native.Resume(sample, true), "safe drift keeps the original goal");
        Near(*native.Requested(), .09);
        Tick(native, sample, .1);
        Require(sample.scale.actual == 9, "write ordinary steps below the floor");
        Require(native.Nudge(sample, 2, true, true), "queue another grow");
        sample.scale.actual = 50;
        Require(!native.Nudge(sample, 1, true, true) && !native.Resume(sample, true),
            "fresh native cap and crossed goal block stale work");
        Require(!native.Advance(sample, .1, true), "no reverse native command");

        GtsMotion motion;
        GtsScaleSample gts{.05F, .05F, 20, 1, 1, {}};
        Require(motion.Configure(options, options.maximum) && motion.Nudge(gts, 1, .01, true, true)
            && motion.Nudge(gts, 2, .01, true, true), "accumulate GTS detents below the floor");
        Near(*motion.Requested(), .08);
        gts.visual = gts.target = .06F;
        Require(motion.Nudge(gts, 1, .01, true, true) && motion.Resume(gts, true), "re-anchor to safe GTS drift");
        const auto command = motion.Advance(gts, .1, true);
        Near(command.value_or(0), .09);
        Require(motion.Confirm(*command), "confirm GTS gesture");
        gts.visual = gts.target = *command;
        Require(motion.Nudge(gts, 2, .01, true, true), "queue another GTS grow");
        gts.visual = gts.target = .50F;
        Require(!motion.Nudge(gts, 1, .01, true, true) && !motion.Resume(gts, true)
            && !motion.Advance(gts, .1, true), "GTS cap invalidates the stale grow");
    });

    test("changing phone bounds discards conflicting motion without commanding a boundary", [] {
        ScaleOptions options;
        options.mode = ScaleMode::delayed;
        auto sample = Sample(50);
        ScaleControl native;
        Require(native.Configure(options) && native.Bind(sample, true) && native.Nudge(sample, 2, true), "queue native grow");
        GtsMotion motion;
        GtsScaleSample gts{.50F, .50F, 20, 1, 1, {}};
        Require(motion.Configure(options, options.maximum) && motion.Nudge(gts, 2, .10, true), "queue GTS grow");
        options.maximum = .40;
        Require(native.Configure(options) && motion.Configure(options, options.maximum), "change only the ceiling");
        Require(!native.Advance(sample, .1, true) && !motion.Advance(gts, .1, true), "configuration issues no corrective command");
        Require(!native.Nudge(sample, 1, true) && !motion.Nudge(gts, 1, .01, true), "new ceiling rejects further grow");
        Require(native.SetStep(.01) && native.Nudge(sample, -1, true) && motion.Nudge(gts, -1, .01, true),
            "a later shrink steps down normally");
        Near(*native.Requested(), .49);
        Near(*motion.Requested(), .49);
    });

    test("GTS accepts phone ceilings above 100 while retaining the personal limit", [] {
        ScaleOptions options;
        options.maximum = 250;
        options.mode = ScaleMode::immediate;
        GtsMotion motion;
        GtsScaleSample sample{120, 120, 300, 1, 1, {}};
        Require(motion.Configure(options, options.maximum) && motion.Nudge(sample, 200, 1, true),
            "no native or default ceiling applies to this GTS nudge");
        Require(motion.Advance(sample, 0, true) == 250 && motion.Confirm(250), "clip at the configured ceiling");
        sample.personalLimit = 200;
        Require(motion.Nudge(sample, 200, 1, true) && motion.Advance(sample, 0, true) == 200,
            "a lower personal cap still wins");
    });

    test("small external GTS drift cannot turn an active grow into a shrink", [] {
        ScaleOptions options;
        options.mode = ScaleMode::smooth;
        GtsMotion motion;
        GtsScaleSample sample{1, 1, 3, 1, 1, {}};
        Require(motion.Configure(options, options.maximum) && motion.Nudge(sample, 1, .0005, true),
            "queue a target within the drift tolerance");
        sample.target = 1.0008F;
        Require(!motion.Advance(sample, .1, true) && !motion.IsMoving(), "do not submit a reverse command");
    });

    test("HUD packets report both direction permissions independently", [] {
        HudSnapshot sample;
        sample.canGrow = {true, false};
        auto packet = BuildHudPacket(sample, 1);
        Require(packet.find("\"canGrow\":true") != std::string::npos
            && packet.find("\"canShrink\":false") != std::string::npos, "HUD reports grow only");
        sample.canGrow = {false, true};
        packet = BuildHudPacket(sample, 2);
        Require(packet.find("\"canGrow\":false") != std::string::npos
            && packet.find("\"canShrink\":true") != std::string::npos, "HUD reports shrink only");
    });

    test("built-in settings default to English, Delayed and a minimum scale of 0.10", [] {
        const Settings config;
        Require(config.language == "en", "interface defaults to English");
        Require(config.mode == ScaleMode::delayed && config.Deferred(), "scale mode defaults to Delayed");
        Require(config.minimum == 0.10, "minimum scale defaults to 0.10");
    });

    test("minimum scales below the default remain configurable", [] {
        for (const double minimum : {0.01, 0.05}) {
            Settings config;
            config.minimum = minimum;
            Require(ValidateSettings(config) == SettingsError::none, "accept a valid minimum below the default");
            Require(config.Scale().minimum == minimum, "pass the configured minimum to scale control");
        }
    });

    test("HUD scale accepts 50–200 percent and defaults to 100", [] {
        Settings config;
        Require(config.hudScale == 100, "default HUD scale stays at 100 percent");
        for (const auto scale : {50, 200}) {
            config.hudScale = scale;
            Require(ValidateSettings(config) == SettingsError::none, "inclusive HUD scale endpoint");
        }
        for (const auto scale : {49, 201}) {
            config.hudScale = scale;
            Require(ValidateSettings(config) == SettingsError::display, "out-of-range HUD scale fails validation");
        }
    });

    test("auto-save applies edits before disk writes and saves the final snapshot on close", [] {
        SettingsMenuHarness menu;
        menu.Close();
        menu.Drain();
        Require(menu.writes == 0 && !menu.draft.Dirty(), "clean close skips writing");
        auto candidate = menu.draft.Draft();
        candidate.hudScale = 113;
        Require(menu.draft.Accept(candidate, false).error == SettingsError::none, "validate the first edit");
        menu.Drain();
        Require(menu.applied == candidate && menu.draft.Dirty() && menu.writes == 0, "apply immediately without disk I/O");

        candidate.lengthUnit = LengthUnit::imperial;
        Require(menu.draft.Accept(candidate, false).error == SettingsError::none, "queue the last edit");
        menu.Close();
        menu.Drain();
        Require(menu.applied == candidate && menu.onDisk == candidate && menu.writes == 1 && !menu.draft.Dirty(),
            "rapid close writes once, after applying the final edit");
        menu.Close();
        menu.Drain();
        Require(menu.writes == 1, "closing again cannot repeat a clean save");
    });

    test("manual Save works in both modes and retries failed writes", [] {
        for (const bool autoSave : {true, false}) {
            Settings initial;
            initial.autoSave = autoSave;
            SettingsMenuHarness menu(initial);
            auto candidate = initial;
            candidate.hudScale = 121;
            candidate.language = "zh-CN";
            menu.draft.Accept(candidate, false);
            menu.Drain();
            if (!autoSave) {
                menu.Close();
                menu.Drain();
                Require(menu.draft.Draft() == candidate && menu.applied == candidate && menu.writes == 0,
                    "reopening uses in-session settings after closing with auto-save off");
            }
            menu.canWrite = false;
            menu.Save();
            Require(menu.result == MenuResult::idle, "queueing Save cannot show confirmation");
            menu.Drain();
            Require(menu.result == MenuResult::writeFailed && menu.draft.Dirty() && menu.onDisk == initial
                && menu.applied == candidate && menu.writes == 1, "failure keeps runtime and disk snapshots distinct");
            menu.canWrite = true;
            menu.Save();
            menu.Drain();
            Require(menu.result == MenuResult::saved && menu.onDisk == candidate && !menu.draft.Dirty()
                && menu.writes == 2, "retry writes all settings and confirms success");
        }
    });

    test("a save completion preserves edits accepted while its snapshot was being written", [] {
        SettingsMenuHarness menu;
        auto first = menu.draft.Draft();
        first.hudScale = 110;
        menu.draft.Accept(first, false);
        menu.Save();
        auto later = first;
        later.marginY = 20;
        menu.Drain([&] { menu.draft.Accept(later, false); });
        Require(menu.onDisk == first && menu.applied == first && menu.draft.Draft() == later && menu.draft.Dirty(),
            "completion records the saved snapshot and leaves the newer draft dirty");
        menu.Close();
        menu.Drain();
        Require(menu.writes == 2 && menu.onDisk == later && !menu.draft.Dirty(),
            "close applies and saves the newer snapshot");
    });

    test("numeric input delivers a candidate only upon edit commit", [] {
        NumericSettingEdit<double> edit;
        Require(edit.Begin(10, 1) == 10, "start from the last valid number");
        Require(!edit.Finish(0.05, true, true, false), "typing does not commit an inverted bound");
        Require(edit.Begin(10, 2) == 0.05, "show the temporary text on the next frame");
        Require(edit.Finish(0.05, false, false, true) == 0.05, "submit on deactivation");
        Require(edit.Begin(10, 3) == 10, "render the last valid value after rejection");
        Require(edit.Finish(9.99, true, false, false) == 9.99, "submit an inactive step-button edit");
        Require(!edit.Finish(0.02, true, true, false), "typing can start again");
        Require(edit.Begin(10, 5) == 10, "discard unfinished edits for a disappeared widget");
    });

    test("inverted bounds roll back each edit in both save modes", [] {
        for (const bool autoSave : {true, false}) {
            Settings initial;
            initial.autoSave = autoSave;
            SettingsMenuHarness menu(initial);
            auto candidate = initial;
            candidate.maximum = 0.05;
            Require(menu.draft.Accept(candidate, false).error == SettingsError::invertedBounds, "reject an illegal first edit");
            menu.Drain();
            Require(menu.applies == 0 && menu.writes == 0 && !menu.draft.Dirty(), "rejection leaves clean state untouched");

            candidate = initial;
            candidate.hudScale = 121;
            candidate.maximum = 0.80;
            Require(menu.draft.Accept(candidate, false).error == SettingsError::none, "accept valid settings");
            menu.Drain();
            auto illegal = candidate;
            illegal.minimum = 0.90;
            Require(menu.draft.Accept(illegal, false).error == SettingsError::invertedBounds, "reject a later illegal edit");
            menu.Drain();
            Require(menu.draft.Draft() == candidate && menu.applied == candidate && menu.onDisk == initial
                && menu.applies == 1 && menu.writes == 0 && menu.draft.Dirty(), "rollback preserves valid unsaved changes");
        }
    });

    test("candidate validation rejects non-finite numbers, illegal enums and locked backend edits", [] {
        Settings initial;
        initial.forceNative = true;
        SettingsDraftStore store(initial);
        const auto reject = [&](auto member, auto val, SettingsError expected, bool locked = false) {
            auto candidate = initial;
            candidate.*member = val;
            Require(store.Accept(candidate, locked).error == expected && store.Draft() == initial, "invalid field rolls back");
        };
        reject(&Settings::minimum, std::numeric_limits<double>::quiet_NaN(), SettingsError::scale);
        reject(&Settings::maximum, std::numeric_limits<double>::infinity(), SettingsError::scale);
        reject(&Settings::minimum, -0.001, SettingsError::scale);
        reject(&Settings::rate, -std::numeric_limits<double>::infinity(), SettingsError::scale);
        reject(&Settings::delay, std::numeric_limits<double>::quiet_NaN(), SettingsError::repeat);
        reject(&Settings::interval, 0.0, SettingsError::repeat);
        reject(&Settings::mode, static_cast<ScaleMode>(99), SettingsError::mode);
        reject(&Settings::hudCorner, 4, SettingsError::display);
        reject(&Settings::language, std::string{}, SettingsError::display);
        reject(&Settings::dynamicScreenMaxHz, 61, SettingsError::display);
        reject(&Settings::forceNative, false, SettingsError::backend, true);
    });

    test("bound edits retain typed precision and rate edits still round", [] {
        Settings initial;
        initial.minimum = 0.015625;
        SettingsDraftStore store(initial);
        auto candidate = initial;
        candidate.maximum = 3.0e38;
        Require(store.Accept(candidate, false).error == SettingsError::none
            && store.Draft().maximum == 3.0e38, "accept large typed maximum");
        candidate.maximum = 0.016;
        Require(store.Accept(candidate, false).error == SettingsError::none, "retain sub-hundredth precision from settings");
        const auto previous = store.Draft();
        candidate.minimum = 0.000001;
        Require(store.Accept(candidate, false).error == SettingsError::none
            && store.Draft().minimum == 0.000001, "a positive typed minimum stays enabled");
        candidate.minimum = 0.016001;
        Require(store.Accept(candidate, false).error == SettingsError::invertedBounds
            && store.Draft().minimum == 0.000001, "check the unrounded pair");
        candidate = previous;
        candidate.rate = 1.237;
        Require(store.Accept(candidate, false, &Settings::rate).error == SettingsError::none
            && store.Draft().rate == 1.24, "accept valid edits at menu precision");
    });

    test("hotkey commits identify the occupied action and preserve every existing binding", [] {
        Settings initial;
        SettingsDraftStore store(initial);
        const auto set = [&](auto member, auto val, HotkeyAction occupied = HotkeyAction::none) {
            const auto previous = store.Draft();
            auto candidate = previous;
            candidate.*member = val;
            const auto issue = store.Accept(candidate, false);
            if (occupied == HotkeyAction::none) {
                Require(issue.error == SettingsError::none && store.Draft() == candidate, "accept valid binding or feature edit");
            } else {
                Require(issue.error == SettingsError::keys && issue.occupiedBy == occupied
                    && store.Draft() == previous, "reject collision without clearing any existing binding");
            }
        };
        set(&Settings::bind, 40, HotkeyAction::reset);
        set(&Settings::toggle, 39, HotkeyAction::bind);
        set(&Settings::bind, 200, HotkeyAction::grow);
        set(&Settings::bind, 208, HotkeyAction::shrink);
        set(&Settings::bind, 203, HotkeyAction::unbind);
        set(&Settings::bind, 205, HotkeyAction::cycleStep);
        set(&Settings::arrows, false);
        set(&Settings::bind, 203);
        set(&Settings::arrows, true, HotkeyAction::bind);
        set(&Settings::bind, 64);
        set(&Settings::allowUnequippedHUD, true, HotkeyAction::bind);
        set(&Settings::bind, 0);
        set(&Settings::reset, 0);
        set(&Settings::allowUnequippedHUD, true);
        set(&Settings::reset, 64, HotkeyAction::implicitToggle);
        set(&Settings::toggle, 65);
        set(&Settings::reset, 64);
        set(&Settings::toggle, 0, HotkeyAction::reset);
        set(&Settings::stepDown, 64);
        set(&Settings::arrows, true, HotkeyAction::reset);
    });

    test("switching auto-save applies the preference without flushing pending settings", [] {
        SettingsMenuHarness menu;
        auto candidate = menu.draft.Draft();
        candidate.autoSave = false;
        candidate.marginX = 18;
        menu.draft.Accept(candidate, false);
        menu.Close();
        menu.Drain();
        Require(menu.applied == candidate && menu.writes == 0 && menu.draft.Dirty(), "off prevents the close write");
        candidate.autoSave = true;
        menu.draft.Accept(candidate, false);
        menu.Drain();
        Require(menu.applied == candidate && menu.writes == 0 && menu.draft.Dirty(), "on waits for close");
        menu.Close();
        menu.Drain();
        Require(menu.onDisk == candidate && menu.writes == 1 && !menu.draft.Dirty(), "save both changes on close");
    });

    test("a reverted edit and missing startup INI leave a clean close", [] {
        Settings initial;
        SettingsDraftStore draft(initial, false);
        Require(!draft.Persisted() && !draft.Dirty(), "startup fallback is clean without a verified INI");
        auto other = initial;
        other.hudScale = 111;
        draft.Accept(other, false);
        Require(draft.Dirty(), "editing the fallback makes it dirty");
        draft.Accept(initial, false);
        Require(!draft.Dirty() && !draft.ShouldSave(initial, SettingsAction::saveOnClose),
            "returning to the startup value avoids an auto-save");
        Require(draft.ShouldSave(initial, SettingsAction::saveManually), "manual Save can create the missing INI");
    });

    test("runtime setting changes distinguish display refresh from motion and screen reconfiguration", [] {
        const Settings base;
        const auto displayOnly = [&](auto field, auto value, bool language = false) {
            auto edited = base;
            edited.*field = value;
            const auto changes = CompareRuntimeSettings(base, edited);
            Require(changes.display && changes.language == language && !changes.scale && !changes.backend
                && !changes.repeat && !changes.step && !changes.routing && !changes.shortcuts && !changes.dynamicScreen,
                "display changes only refresh the snapshot and the selected language");
        };
        displayOnly(&Settings::language, std::string("zh-CN"), true);
        displayOnly(&Settings::lengthUnit, LengthUnit::imperial);
        displayOnly(&Settings::timeFormat, TimeFormat::twentyFourHour);
        displayOnly(&Settings::hudScale, 125);
        displayOnly(&Settings::hudCorner, 2);
        displayOnly(&Settings::marginX, 19);
        displayOnly(&Settings::marginY, 20);
        displayOnly(&Settings::playerComparison, true);

        auto edited = base;
        edited.autoSave = !base.autoSave;
        Require(CompareRuntimeSettings(base, edited) == RuntimeSettingsChanges{}, "auto-save has no runtime side effects");
        edited = base;
        edited.dynamicScreen = !base.dynamicScreen;
        Require(CompareRuntimeSettings(base, edited) == RuntimeSettingsChanges{.dynamicScreen = true}, "screen toggle reconfigures the screen alone");
        edited = base;
        edited.dynamicScreenMaxHz = 30;
        Require(CompareRuntimeSettings(base, edited) == RuntimeSettingsChanges{.dynamicScreen = true}, "refresh rate reconfigures the screen alone");
        edited = base;
        edited.maximum = 10;
        Require(CompareRuntimeSettings(base, edited) == RuntimeSettingsChanges{.scale = true}, "a changed scale bound reconfigures motion");
        edited = base;
        edited.forceNative = !base.forceNative;
        Require(CompareRuntimeSettings(base, edited) == RuntimeSettingsChanges{.backend = true}, "backend override reselects backend");
    });

    test("10,000 confirmed native writes keep one baseline record and reset removes it", [] {
        ScaleControl control;
        Immediate(control);
        auto sample = Sample(100);
        Require(control.Bind(sample, true), "bind test actor");
        OriginalTable records;
        const OriginalRecord original{sample.actor.id, 0x456, 0x789, 100};
        for (int i = 0; i < 10000; ++i) {
            const int direction = i == 0 || i % 2 != 0 ? 1 : -1;
            Require(control.Nudge(sample, direction, true), "queue independent write");
            const auto next = control.Advance(sample, .01, true);
            Require(next && control.Confirm(*next), "confirm independent write");
            sample.scale.actual = *next;
            UpdateOriginal(records, original, *next);
            Require(records.size() == 1, "single actor cannot accumulate history");
        }
        BindingStream stream;
        Require(SaveOriginals(stream, records) && stream.records.size() == 1
                && stream.records.front().size == 16, "one 16-byte baseline payload");
        Require(control.Reset(sample, true), "natural reset");
        Tick(control, sample);
        UpdateOriginal(records, original, sample.scale.actual);
        Require(sample.scale.actual == 100 && records.empty(), "confirmed reset clears baseline entry");
    });

    test("idle phone and main menu do not keep the timer alive", [] {
        Require(!NeedsPhoneTimer(true, false, false, false, false), "idle with production defaults");
        Require(NeedsPhoneTimer(true, false, true, false, false, false), "active HUD keeps the timer alive even without an equipped handset");
        Require(NeedsPhoneTimer(true, false, false, true, false), "menu diagnostics");
        Require(NeedsPhoneTimer(true, false, false, false, true), "configured key keeps its fallback in temporary menus");
        Require(!NeedsPhoneTimer(true, true, true, true, true), "loading or main menu");
    });

    test("shortcut picker offers mappable keyboard bindings and excludes system keys", [] {
        for (const unsigned key : {39U, 44U, 64U, 87U, 200U, 208U}) {
            Require(ShortcutKeyChoice(key), "documented keys are selectable");
        }
        for (const unsigned key : {1U, 15U, 28U, 29U, 41U, 42U, 56U, 72U, 219U, 254U}) {
            Require(!ShortcutKeyChoice(key), "reserved, modifier or unsupported key");
        }
        Require(WindowsScanCode(64) == 0x40 && WindowsScanCode(200) == 0xE048, "extended arrows use the same mapping in the picker and timer");
        Require(ShortcutArrow(200).y == -1 && ShortcutArrow(208).y == 1
            && ShortcutArrow(203).x == -1 && ShortcutArrow(205).x == 1, "each arrow uses the correct direction");
        Require(ShortcutNumpadDigit(72) == 8 && ShortcutNumpadDigit(80) == 2
            && ShortcutNumpadDigit(75) == 4 && ShortcutNumpadDigit(77) == 6
            && ShortcutArrow(72).y == 0 && ShortcutNumpadDigit(200) == -1, "keypad and navigation are distinct");
        for (unsigned key = 0; key < 256; ++key) {
            Require(std::ranges::count(shortcutPickerOrder, key) == int(ShortcutKeyChoice(key)),
                "sort the full existing picker whitelist with no new or duplicate keys");
        }
    });

    test("scale numeric edits use hundredths without rounding the loaded configuration", [] {
        Settings value;
        value.rate = 0.1234;
        value.minimum = 0.015625;
        Require(scaleSettingStep == 0.01 && RoundScaleEdit(0.1234) == 0.12
            && RoundScaleEdit(1.016) == 1.02 && RoundScaleEdit(0.0) == 0.0, "two-decimal menu edits");
        Require(ValidateSettings(value) == SettingsError::none && value.Scale().minimum == 0.015625
            && value.Scale().unitsPerSecond == 0.1234, "configuration and backend retain stored precision");
    });

    test("clean new game and clean old save await equip without granting power", [] {
        BindingStream oldSave;
        for (auto state : {GrantState{}, LoadBinding(oldSave).grant}) {
            state.ReconcileLoaded(ReadHandsetEquipment(false, false), false);
            state.TryGrantPower([] { return false; }, [] { Require(false, "clean save cannot add power"); });
            Require(state.powerState == PowerState::awaitingEquip, "clean save still awaits a handset equip");
        }
    });

    test("handset pickup and a failed equip event leave the power unavailable", [] {
        GrantState state;
        bool hasPower = false;
        const auto tryGrant = [&] {
            state.TryGrantPower([&] { return hasPower; }, [&] { hasPower = true; });
        };
        tryGrant(); // The inventory transfer supplies no hand-slot evidence.
        Require(!hasPower, "pickup cannot add power");

        const auto emptySlots = ReadHandsetEquipment(false, false);
        Require(!state.ObserveEquipped(emptySlots), "equip notification with unchanged slots is ineligible");
        Require(!state.ObserveEquipped(emptySlots), "follow-up readback still has no handset");
        tryGrant();
        Require(!hasPower && state.powerState == PowerState::awaitingEquip, "a failed equip cannot add power");
    });

    test("first verified left or right equip grants power even sheathed or with inventory open", [] {
        for (const bool left : {false, true}) {
            for (const bool drawn : {false, true}) {
                GrantState state;
                const auto slots = ReadHandsetEquipment(left, !left);
                // A paused inventory menu supplies slot data without a gameplay/HUD permit.
                Require(!HandsetScreenEligible(slots, drawn, false), "screen-ineligible equip sample");
                Require(!state.ObserveEquipped(ReadHandsetEquipment(false, false)), "event can precede slot finalization");
                Require(state.ObserveEquipped(slots), "follow-up sees the live equipped handset");
                bool hasPower = false;
                int addCalls = 0;
                state.TryGrantPower([&] { return hasPower; }, [&] { ++addCalls; hasPower = true; });
                Require(hasPower && addCalls == 1 && state.powerState == PowerState::complete, "first equip grants once");
            }
        }
    });

    test("dual handset slots must resolve to one hand before power is eligible", [] {
        GrantState state;
        const auto dual = ReadHandsetEquipment(true, true);
        Require(!state.ObserveEquipped(dual), "dual equip event is ineligible");
        state.ReconcileLoaded(dual, false);
        state.TryGrantPower([] { return false; }, [] { Require(false, "dual equip cannot add a spell"); });
        EquipGrantCheck check;
        const auto now = EquipGrantCheck::Clock::now();
        const auto sequence = check.OnEquipEvent(state, true, false, now);
        Require(sequence && !check.Poll(state, dual, now, *sequence), "follow-up remains ineligible while both hands are equipped");
        check.OnEquipEvent(state, false, true, now);
        Require(check.Poll(state, ReadHandsetEquipment(false, true), now, *sequence),
            "a single live slot is eligible after resolution");
    });

    test("a slow first-equip frame verifies the last handset event before granting once", [] {
        GrantState state;
        EquipGrantCheck check;
        const auto start = EquipGrantCheck::Clock::now();
        const auto empty = ReadHandsetEquipment(false, false);
        const auto equipped = ReadHandsetEquipment(false, true);
        using namespace std::chrono_literals;

        check.Request(start);
        Require(!check.Poll(state, empty, start + 1ms, check.Sequence()) && check.Pending(), "early empty slot keeps the check alive");
        Require(check.Poll(state, equipped, start + 20ms, check.Sequence()) && !check.Pending(), "later real slot authorizes the grant");
        Require(state.powerState == PowerState::grantPending, "slot verification latches the grant");

        state = {};
        const auto sequence = check.OnEquipEvent(state, true, false, start);
        Require(sequence && !state.ObserveEquipped(empty), "the equip callback preceded slot finalization");
        Require(check.Poll(state, equipped, start + 200ms, *sequence) && !check.Pending(), "slow frame verifies the equipped handset");
        int adds = 0;
        state.TryGrantPower([&] { return adds != 0; }, [&] { ++adds; });
        state.TryGrantPower([&] { return adds != 0; }, [&] { ++adds; });
        Require(adds == 1 && state.powerState == PowerState::complete, "confirmed equip grants once");
    });

    test("an empty final slot check expires the equip event before an unrelated slot appears", [] {
        using namespace std::chrono_literals;
        GrantState state;
        EquipGrantCheck check;
        const auto start = EquipGrantCheck::Clock::now();
        const auto empty = ReadHandsetEquipment(false, false);
        const auto equipped = ReadHandsetEquipment(false, true);
        constexpr FormID handset = 0x800;
        for (const auto [base, isPlayer] : {std::pair{handset, false}, std::pair{FormID{0x801}, true}}) {
            if (IsHandsetEquipEvent(base, handset, [=] { return isPlayer; })) check.OnEquipEvent(state, true, false, start);
            Require(!check.Poll(state, equipped, start, check.Sequence()), "another actor or item cannot qualify the slot");
        }
        check.Request(start);
        const auto sequence = check.Sequence();
        Require(!check.Poll(state, empty, start + 5ms, sequence) && check.Pending(), "early readback can still be empty");
        Require(!check.Poll(state, empty, start + 200ms, sequence) && !check.Pending(), "empty final readback retires the request");
        Require(!check.Poll(state, equipped, start + 1s, sequence), "a later slot cannot use the retired event");
    });

    test("unequip, hand change and save load fence older equip readbacks", [] {
        using namespace std::chrono_literals;
        const auto start = EquipGrantCheck::Clock::now();
        const auto left = ReadHandsetEquipment(true, false);
        const auto right = ReadHandsetEquipment(false, true);
        EquipGrantCheck check;
        GrantState state;
        check.OnEquipEvent(state, true, false, start);
        auto old = check.Sequence();
        check.OnEquipEvent(state, false, false, start + 10ms);
        Require(!check.Poll(state, left, start + 200ms, old) && !check.Pending(), "unequip cancels old slot evidence");

        check.Request(start);
        old = check.Sequence();
        check.OnEquipEvent(state, true, false, start + 10ms);
        Require(!check.Poll(state, left, start + 200ms, old) && check.Pending(), "hand change rejects the old hand sample");
        Require(check.Poll(state, right, start + 200ms, check.Sequence()), "the new hand can qualify independently");

        state = {};
        check.Request(start);
        old = check.Sequence();
        check.Clear(); // A save generation starts with no outstanding event.
        check.Request(start + 10ms);
        Require(!check.Poll(state, left, start + 200ms, old) && state.powerState == PowerState::awaitingEquip,
            "an old save's readback cannot qualify a new save's request");
    });

    test("permanent initialization failure cancels a pending grant timer and blocks save-load retries", [] {
        GrantRetryTimer timer;
        unsigned pending = 0;
        unsigned starts = 0;
        const auto start = [&] { ++pending; return ++starts; };
        const auto cancel = [&](std::uintptr_t) { --pending; };
        Require(timer.Schedule(GrantRuntimeState::awaitingDataLoaded, 1, start, cancel) && pending == 1, "startup timer pending");
        timer.Cancel(cancel); // Initialization failed before publishing readiness.
        for (const unsigned generation : {2U, 3U}) {
            Require(timer.Schedule(GrantRuntimeState::terminated, generation, start, cancel), "a terminal save load requires no timer");
            Require(pending == 0 && starts == 1, "save load cannot recreate the timer");
        }
        Require(!timer.Take(1, cancel), "the cancelled timer callback cannot process a grant");
    });

    test("a pre-DataLoaded grant retry stays scheduled and resumes for its save", [] {
        GrantRetryTimer timer;
        unsigned pending = 0;
        unsigned starts = 0;
        const auto start = [&] { ++pending; return ++starts; };
        const auto cancel = [&](std::uintptr_t) { --pending; };
        Require(timer.Schedule(GrantRuntimeState::awaitingDataLoaded, 2, start, cancel)
            && timer.Schedule(GrantRuntimeState::awaitingDataLoaded, 2, start, cancel) && pending == 1 && starts == 1,
            "pre-DataLoaded requests share one timer for the same save");
        Require(timer.Take(1, cancel) == 2 && pending == 0, "the first callback still awaits DataLoaded");
        Require(timer.Schedule(GrantRuntimeState::awaitingDataLoaded, 2, start, cancel) && pending == 1, "retry while initializing");
        GrantState state;
        bool hasPower = false;
        if (timer.Take(2, cancel) == 2) {
            state.ReconcileLoaded(ReadHandsetEquipment(false, true), hasPower);
            state.TryGrantPower([&] { return hasPower; }, [&] { hasPower = true; });
        }
        Require(hasPower && state.powerState == PowerState::complete && pending == 0, "post-DataLoaded retry completes the grant");
    });

    test("completed grant survives unequip, hand swap, drop and reacquisition", [] {
        GrantState state;
        bool hasPower = false;
        int addCalls = 0;
        const auto tryGrant = [&] {
            state.TryGrantPower([&] { return hasPower; }, [&] { ++addCalls; hasPower = true; });
        };
        const auto left = ReadHandsetEquipment(true, false);
        const auto right = ReadHandsetEquipment(false, true);
        const auto empty = ReadHandsetEquipment(false, false);
        Require(state.ObserveEquipped(left), "initial equip");
        tryGrant();

        for (const auto slots : {left, empty, right, empty, right}) {
            // Repeat, unequip, swap, drop and re-equip after acquiring the handset again.
            Require(!state.ObserveEquipped(slots), "completion is terminal");
            tryGrant();
            Require(hasPower && addCalls == 1, "equipment changes leave the existing power alone");
        }
        hasPower = false; // Simulate an external removal after completion.
        Require(!state.ObserveEquipped(left), "removed spell does not reopen the grant");
        tryGrant();
        Require(!hasPower && addCalls == 1, "completed grant is never repeated");
    });

    test("legacy GRNT v1 marker and v2 acquisition states require slot evidence on load", [] {
        BindingStream legacy;
        Require(legacy.WriteRecord(grantTag, 1, BindingRecord{1, 0}), "store v1 starter marker");
        for (const std::uint8_t itemGranted : {0, 1}) {
            for (const std::uint8_t storedPower : {0, 1}) {
                Require(legacy.WriteRecord(grantTag, 2, AcquisitionGrantRecord{itemGranted, storedPower}),
                    "store v2 acquisition history");
            }
        }
        for (const auto& record : legacy.records) {
            BindingStream stream;
            stream.missing = 1;
            Require(SaveBinding(stream, {1, 2}), "store a target that cannot be remapped");
            stream.records.push_back(record);
            const auto loaded = LoadBinding(stream);
            Require(!loaded.target && loaded.grant.powerState == PowerState::awaitingEquip,
                "legacy acquisition cannot decode as verified pending");

            auto state = loaded.grant;
            state.ReconcileLoaded(ReadHandsetEquipment(false, false), false);
            state.TryGrantPower([] { return false; }, [] { Require(false, "inventory-only save cannot add power"); });
            Require(state.powerState == PowerState::awaitingEquip, "inventory-only save waits for a later equip");
            Require(state.ObserveEquipped(ReadHandsetEquipment(true, false)), "a later real equip starts the grant");

            state = loaded.grant;
            state.ReconcileLoaded(ReadHandsetEquipment(false, true), false);
            bool hasPower = false;
            int addCalls = 0;
            const auto tryGrant = [&] {
                state.TryGrantPower([&] { return hasPower; }, [&] { ++addCalls; hasPower = true; });
            };
            tryGrant();
            tryGrant();
            Require(hasPower && addCalls == 1 && state.powerState == PowerState::complete,
                "a legally equipped legacy save grants once on reconciliation");

            state = loaded.grant;
            state.ReconcileLoaded(ReadHandsetEquipment(false, false), true);
            state.TryGrantPower([] { return true; }, [] { Require(false, "existing power cannot be added again"); });
            Require(state.powerState == PowerState::complete, "existing spell completes legacy reconciliation");
        }
    });

    test("GRNT v2 completion remains terminal even if the spell is absent", [] {
        for (const std::uint8_t itemGranted : {0, 1}) {
            BindingStream stream;
            Require(stream.WriteRecord(grantTag, 2, AcquisitionGrantRecord{itemGranted, 2}), "store v2 completion");
            auto state = LoadBinding(stream).grant;
            Require(state.powerState == PowerState::complete, "decode v2 completion");
            state.ReconcileLoaded(ReadHandsetEquipment(true, false), false);
            state.TryGrantPower([] { return false; }, [] { Require(false, "completed v2 save cannot add a spell"); });
            Require(state.powerState == PowerState::complete, "reconciliation leaves v2 completion intact");
        }
    });

    test("GRNT v3 round-trips all states independently of target and original records", [] {
        for (const auto power : {PowerState::awaitingEquip, PowerState::grantPending, PowerState::complete}) {
            BindingStream stream;
            Require(SaveBinding(stream, {1, 2}), "store binding");
            Require(stream.WriteRecord(originalTag, bindingVersion, OriginalRecord{3, 4, 5, 100}), "store original");
            Require(SaveGrant(stream, GrantState{power}), "write GRNT v3");
            Require(stream.records.back().type == grantTag && stream.records.back().version == 3
                && stream.records.back().size == 1, "one-byte v3 payload");
            const auto loaded = LoadBinding(stream);
            Require(loaded.target.reference == 0x01000001 && loaded.originals.contains(0x01000003)
                && loaded.grant.powerState == power, "valid records load together");

            for (const bool validTarget : {true, false}) {
                for (const bool validOriginal : {true, false}) {
                    for (const bool validGrant : {true, false}) {
                        auto combination = stream;
                        combination.next = 0;
                        if (!validTarget) combination.missing = 1;
                        if (!validOriginal) combination.records[1].size = 0;
                        if (!validGrant) combination.records[2].powerState = 255;
                        const auto result = LoadBinding(combination);
                        Require(result.target.reference == (validTarget ? 0x01000001 : 0)
                            && result.target.base == (validTarget ? 0x01000002 : 0), "TARG depends only on its own validity");
                        Require(result.originals.size() == (validOriginal ? 1u : 0u)
                            && result.originals.contains(0x01000003) == validOriginal, "ORIG depends only on its own validity");
                        Require(result.grant.powerState == (validGrant ? power : PowerState::awaitingEquip),
                            "GRNT depends only on its own validity");
                    }
                }
            }
        }

        BindingStream stream;
        Require(SaveBinding(stream, {1, 2}), "store binding");
        Require(stream.WriteRecord(originalTag, bindingVersion, OriginalRecord{3, 4, 5, 100}), "store original");
        Require(stream.WriteRecord(grantTag, 2, AcquisitionGrantRecord{2, 2}), "store invalid v2 flag");
        Require(stream.WriteRecord(grantTag, 2, AcquisitionGrantRecord{1, 255}), "store invalid v2 state");
        Require(stream.WriteRecord(grantTag, 3, std::uint8_t{255}), "store invalid v3 state");
        Require(stream.WriteRecord(grantTag, 4, std::uint8_t{2}), "store unknown version");
        const auto invalid = LoadBinding(stream);
        Require(invalid.target && invalid.originals.contains(0x01000003) && invalid.grant.powerState == PowerState::awaitingEquip,
            "invalid or unknown grant records cannot claim completion or invalidate TARG or ORIG");
    });

    test("co-save skips invalid ORIG entries and keeps valid entries on both sides", [] {
        BindingStream stream;
        Require(SaveBinding(stream, {1, 2}) && SaveGrant(stream, GrantState{PowerState::complete}), "store TARG and GRNT");
        const auto write = [&](OriginalRecord record) -> BindingStream::Record& {
            Require(stream.WriteRecord(originalTag, bindingVersion, record), "store ORIG");
            return stream.records.back();
        };
        write({3, 4, 5, 91});
        write({6, 4, 5, 92}).version = bindingVersion + 1;
        write({7, 4, 5, 93}).size = 0;
        write({8, 4, 5, 94}).shortRead = true;
        write({9, 4, 5, 95, 1});
        write({10, 4, 5, 0});
        write({11, 4, 5, 1001});
        write({12, 0, 5, 96});
        write({13, 4, 5, 97});
        write({3, 4, 5, 98}); // A duplicate cannot replace an already accepted baseline.
        write({14, 4, 5, 99});

        stream.missing = 13;
        const auto loaded = LoadBinding(stream);
        Require(loaded.target.reference == 0x01000001 && loaded.grant.powerState == PowerState::complete,
            "invalid originals leave TARG and GRNT intact");
        Require(loaded.originals.size() == 2 && loaded.originals.at(0x01000003).raw == 91
            && loaded.originals.at(0x0100000E).raw == 99, "keep only both valid baselines");
    });

    test("co-save load save load preserves remapped ORIG and GRNT after bad TARG", [] {
        for (const auto missing : {FormID{1}, FormID{2}}) {
            BindingStream stream;
            Require(SaveBinding(stream, {1, 2}), "store TARG");
            Require(stream.WriteRecord(originalTag, bindingVersion, OriginalRecord{3, 4, 5, 96}), "store ORIG");
            Require(SaveGrant(stream, GrantState{PowerState::complete}), "store GRNT");
            stream.missing = missing;

            const auto loaded = LoadBinding(stream);
            Require(!loaded.target && loaded.originals.size() == 1 && loaded.grant.powerState == PowerState::complete,
                "only the unremappable TARG is cleared");
            const auto& entry = loaded.originals.at(0x01000003);
            Require(entry.base == 0x01000004 && entry.race == 0x01000005 && entry.raw == 96, "first load remaps every ORIG identity");

            BindingStream nextSave;
            Require(SaveGrant(nextSave, loaded.grant) && SaveBinding(nextSave, loaded.target)
                && SaveOriginals(nextSave, loaded.originals) && nextSave.records.size() == 2, "re-save GRNT and ORIG with no TARG");
            const auto reloaded = LoadBinding(nextSave);
            Require(!reloaded.target && reloaded.originals.size() == 1 && reloaded.grant.powerState == PowerState::complete,
                "second load has the same surviving records");
            const auto& remapped = reloaded.originals.at(0x02000003);
            Require(remapped.reference == 0x02000003 && remapped.base == 0x02000004 && remapped.race == 0x02000005
                && remapped.raw == 96 && remapped.reserved == 0, "second load preserves the baseline through another remap");
        }
    });

    test("verified pending grant survives reload and retries until spell readback succeeds", [] {
        GrantState state;
        Require(state.ObserveEquipped(ReadHandsetEquipment(true, false)), "first equip latches grant");
        BindingStream stream;
        Require(SaveGrant(stream, state), "save verified pending grant");
        state = LoadBinding(stream).grant;
        state.ReconcileLoaded(ReadHandsetEquipment(false, false), false);
        bool hasPower = false;
        int addCalls = 0;
        int readCalls = 0;
        const auto tryGrant = [&] {
            state.TryGrantPower([&] { ++readCalls; return hasPower; }, [&] { hasPower = ++addCalls == 2; });
        };
        tryGrant();
        Require(addCalls == 1 && readCalls == 2 && state.powerState == PowerState::grantPending,
            "failed spell readback stays pending even after an unequipped reload");
        tryGrant();
        Require(hasPower && addCalls == 2 && readCalls == 4 && state.powerState == PowerState::complete,
            "successful readback completes the grant");
        auto otherSave = GrantState{};
        otherSave.TryGrantPower([] { return false; }, [] { Require(false, "different save cannot inherit pending grant"); });
        Require(otherSave.powerState == PowerState::awaitingEquip, "a new save starts with its own grant state");
    });

    test("an existing spell completes a verified pending grant without another add", [] {
        GrantState state;
        Require(state.ObserveEquipped(ReadHandsetEquipment(false, true)), "equip prepares grant");
        state.TryGrantPower([] { return true; }, [] { Require(false, "a known spell must not be added again"); });
        Require(state.powerState == PowerState::complete, "HasSpell alone confirms an existing power");
    });

    test("placed actor index reads XSCL and rejects unsupported and malformed records", [] {
        std::vector<std::uint8_t> bytes(24);
        std::memcpy(bytes.data(), "TES4", 4);
        const auto add = [&](FormID id, std::uint32_t flags, std::optional<float> scale) {
            const auto start = bytes.size();
            const std::uint32_t size = scale ? 10 : 0;
            bytes.resize(start + 24 + size);
            auto* record = bytes.data() + start;
            std::memcpy(record, "ACHR", 4);
            std::memcpy(record + 4, &size, 4);
            std::memcpy(record + 8, &flags, 4);
            std::memcpy(record + 12, &id, 4);
            if (scale) {
                std::memcpy(record + 24, "XSCL", 4);
                record[28] = 4;
                std::memcpy(record + 30, &*scale, 4);
            }
        };
        add(0x101, 0, .96F);
        add(0x102, 0, {});
        add(0x103, 0x40000, {});
        add(0x104, 0x20, {});
        add(0x105, 0, 20.F);
        const auto index = IndexPlacedScales(bytes);
        Require(index && index->at(0x101) == 96 && index->at(0x102) == 100, "observed placement/default");
        Require(index->at(0x103) == 0 && index->at(0x104) == 0 && index->at(0x105) == 0, "unsafe records have no baseline");
        bytes.pop_back();
        Require(!IndexPlacedScales(bytes), "truncated plugin cannot be trusted");
    });

    test("placed actor index validates compressed ACHR framing and XSCL", [] {
        const std::vector<std::uint8_t> payload{
            0x0a, 0, 0, 0, 0x78, 0x9c, 0x8b, 0x08, 0x76, 0xf6, 0x61, 0x61, 0xe8, 0x3f, 0x54, 0x6a, 0x0f, 0, 0x10, 0x54, 0x03, 0x44
        };
        const auto parse = [](const std::vector<std::uint8_t>& record, std::uint32_t flags = 0x40000) {
            std::vector<std::uint8_t> bytes(48);
            std::memcpy(bytes.data(), "TES4", 4);
            std::memcpy(bytes.data() + 24, "ACHR", 4);
            const auto size = static_cast<std::uint32_t>(record.size());
            const FormID id = 0x101;
            std::memcpy(bytes.data() + 28, &size, 4);
            std::memcpy(bytes.data() + 32, &flags, 4);
            std::memcpy(bytes.data() + 36, &id, 4);
            bytes.insert(bytes.end(), record.begin(), record.end());
            const auto index = IndexPlacedScales(bytes);
            Require(index && index->contains(id), "record remains indexed");
            return index->at(id);
        };
        Require(parse(payload) == 96, "compressed authored XSCL");
        Require(parse(payload, 0x40020) == 0, "deleted override shadows the baseline");
        auto damaged = payload;
        damaged.back() ^= 1;
        Require(parse(damaged) == 0, "checksum corruption");
        damaged = payload;
        damaged[0] = 11;
        Require(parse(damaged) == 0, "unexpected decoded length");
        damaged[3] = 0x10;
        Require(parse(damaged) == 0, "oversized decoded payload");
        damaged = payload;
        damaged.push_back(0);
        Require(parse(damaged) == 0, "trailing bytes");
    });

    test("authored baseline records survive co-save with reference, base and race remapping", [] {
        BindingStream stream;
        OriginalTable table;
        const OriginalRecord original{0x123, 0x456, 0x789, 96};
        for (int i = 0; i < 10000; ++i) UpdateOriginal(table, original, 130);
        Require(SaveBinding(stream, {0x123, 0x456}) && SaveOriginals(stream, table) && stream.records.size() == 2,
                "one co-save entry for one changed actor");
        const auto read = LoadBinding(stream);
        const auto entry = read.originals.at(0x01000123);
        Require(entry.base == 0x01000456 && entry.race == 0x01000789 && entry.raw == 96, "trusted baseline round trip");
        stream.next = 0;
        Require(stream.WriteRecord(originalTag, bindingVersion, OriginalRecord{0xAAA, 0xBBB, 0xCCC, 110}), "store unaffected entry");
        for (const auto missing : {FormID{0x123}, FormID{0x456}, FormID{0x789}}) {
            stream.next = 0;
            stream.missing = missing;
            const auto partial = LoadBinding(stream);
            Require(static_cast<bool>(partial.target) == (missing == 0x789), "shared IDs only invalidate the records that use them");
            Require(partial.originals.size() == 1 && partial.originals.contains(0x01000AAA), "an unrelated baseline survives remap failure");
        }
        stream.next = 0;
        stream.missing = 0;
        stream.records.push_back(stream.records[1]);
        Require(LoadBinding(stream).originals.size() == 2, "duplicate original ID preserves accepted entries");
        UpdateOriginal(table, original, 96);
        Require(table.empty(), "confirmed reset removes original from later saves");
    });

    test("a finished native or GTS request clears its target", [] {
        ScaleControl control;
        Immediate(control);
        auto sample = Sample(100);
        Require(control.Bind(sample, true) && control.Nudge(sample, 1, true), "native write requested");
        Tick(control, sample);
        Require(sample.scale.actual == 110 && !control.Requested(), "confirmed native request cleared");
        Require(control.Nudge(sample, 1, true) && control.Requested().value() > 1.19, "new input comes from live scale");
        GtsScaleSample gts{1,1,4,1,1,{}};
        GtsMotion motion;
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        Require(motion.Configure(options,{}) && motion.Nudge(gts, 1, .10, true), "GTS write requested");
        const auto command = motion.Advance(gts, .01, true);
        Require(command && motion.Confirm(*command) && !motion.Requested(), "confirmed GTS request cleared");
    });

    test("without a writable target the wheel passes through and both arrow actions queue", [] {
        const auto now = ScaleInputBridge::Clock::time_point{};
        ScaleInputBridge bridge;
        WheelPoll wheel;
        bridge.Refresh(now, false);
        const auto permit = bridge.Current(now);
        Require(permit.id && !permit.canNudge, "active HUD with writes unavailable");
        wheel.Begin(120);
        Require(!RouteScaleWheel(bridge, permit, now, wheel, true, 1, true, true), "wheel press reaches Skyrim");
        Require(!RouteScaleWheel(bridge, permit, now, wheel, false, 1, false, false), "wheel release reaches Skyrim");
        Require(!bridge.Submit(permit, now, ScaleInput{ScaleInputKind::wheel, 1}), "targetless write never enters queue");
        Require(bridge.Submit(permit, now, ScaleInput{ScaleInputKind::step, 1}), "right arrow stays available");
        Require(bridge.Submit(permit, now, ScaleInput{ScaleInputKind::unbind, 0}), "left arrow stays available");
        const auto batch = bridge.Refresh(now, false);
        Require(batch.size == 2 && batch.events[0].kind == ScaleInputKind::step
            && batch.events[1].kind == ScaleInputKind::unbind, "only the arrow actions were queued");
        bridge.Revoke();
        Require(!bridge.Submit(permit, now, {}), "closed HUD no longer intercepts");
    });

    test("Native and GTS zero-direction targets forward wheel while scale keys, step and unbind stay available", [] {
        using namespace std::chrono_literals;
        for (const bool useGts : {false, true}) {
            const auto now = ScaleInputBridge::Clock::time_point{};
            ScaleInputBridge bridge;
            ScaleControl control;
            GtsMotion motion;
            auto sample = Sample(100);
            sample.actor.sex = Sex::male;
            ScaleOptions options;
            options.minimum = 1.0;
            options.onlyFemaleGrowth = true;
            Require(control.Configure(options) && motion.Configure(options, {}) && control.Bind(sample, true), "bind male actor at minimum");
            std::optional<GtsScaleSample> gts;
            if (useGts) gts = GtsScaleSample{1, 1, 5, 1, 1, {}};
            const auto directions = [&] { return NudgeDirections(control, motion, sample, gts, false); };
            Require(control.CanWrite(sample, true) && directions() == ScaleDirections{}, "writable actor has no HUD direction");
            bridge.Refresh(now, true, directions());
            const auto blocked = bridge.Current(now);
            Require(blocked.id && blocked.canHold && !blocked.canNudge, "only wheel capture becomes unavailable");
            struct Event { Event* next; int direction; bool pressed; };
            Event release{nullptr, -1, false}, down{&release, -1, true}, up{&down, 1, true};
            Event* events = &up;
            WheelPoll wheel;
            const auto dispatch = [&](ScaleInputBridge::Permit permit, ScaleInputBridge::Clock::time_point at, bool pass) {
                wheel.Begin(-120);
                DispatchInput(&events, [&](const Event& event) {
                    return RouteScaleWheel(bridge, permit, at, wheel, true, event.direction, event.pressed, event.pressed);
                }, [&](Event** vanilla) {
                    Require(pass ? (*vanilla == &up && up.next == &down && down.next == &release) : !*vanilla,
                        "vanilla receives all wheel events only when scaling has no direction");
                });
                wheel.End();
            };
            dispatch(blocked, now, true);
            Require(bridge.Submit(blocked, now, ScaleInput{ScaleInputKind::press, -1})
                && bridge.Submit(blocked, now, ScaleInput{ScaleInputKind::step, 1})
                && bridge.Submit(blocked, now, ScaleInput{ScaleInputKind::unbind, 0}), "non-wheel actions can still queue");
            const auto keys = bridge.Refresh(now + 1ms, true, directions());
            Require(keys.size == 3 && keys.events[0].kind == ScaleInputKind::press
                && keys.events[1].kind == ScaleInputKind::step && keys.events[2].kind == ScaleInputKind::unbind,
                "scale key, step and unbind keep their dispatch order");
            Require(control.CycleStep(keys.events[1].direction, true), "step still changes");

            sample.scale.actual = 200;
            if (gts) gts->visual = gts->target = 2;
            Require(directions() == ScaleDirections{false, true}, "shrink becomes possible above the minimum");
            bridge.Refresh(now + 2ms, true, directions());
            dispatch(bridge.Current(now + 2ms), now + 2ms, false);
            const auto wheelBatch = bridge.Refresh(now + 3ms, true, directions());
            Require(wheelBatch.size == 1 && wheelBatch.events[0].kind == ScaleInputKind::wheel
                && wheelBatch.events[0].direction == -1, "normal wheel routing queues scaling");
            Require(gts ? motion.Nudge(*gts, wheelBatch.events[0].direction, control.Step(), false)
                        : control.Nudge(sample, wheelBatch.events[0].direction, true), "queued wheel scales the actor");
            if (keys.events[2].kind == ScaleInputKind::unbind) control.Forget();
            Require(!control.Target(), "unbind still clears the target");
        }
    });

    test("losing wheel directions revokes stale wheel input and preserves queued hold release", [] {
        using namespace std::chrono_literals;
        const auto now = ScaleInputBridge::Clock::time_point{};
        ScaleInputBridge bridge;
        bridge.Refresh(now, true, {false, true});
        const auto old = bridge.Current(now);
        Require(bridge.Submit(old, now, ScaleInput{ScaleInputKind::wheel, -1})
            && bridge.Submit(old, now, ScaleInput{ScaleInputKind::release, -1}), "queue inputs under the same writable target");
        const auto batch = bridge.Refresh(now + 1ms, true, {});
        Require(!batch.restarted && batch.size == 1 && batch.events[0].kind == ScaleInputKind::release,
            "wheel input is stale and the existing key hold can still release");
        WheelPoll wheel;
        wheel.Begin(-120);
        Require(!RouteScaleWheel(bridge, old, now + 1ms, wheel, true, -1, true, true), "an in-flight old permit cannot eat the wheel event");
    });

    test("a writable target consumes the wheel and can be unbound during scale motion", [] {
        const auto now = ScaleInputBridge::Clock::time_point{};
        ScaleInputBridge bridge;
        WheelPoll wheel;
        ScaleControl control;
        auto sample = Sample();
        Require(control.Bind(sample, true), "bind the test target");
        struct Reference { FormID id; FormID GetFormID() const { return id; } };
        auto handle = std::make_unique<Reference>(sample.actor.id);
        std::atomic<BindingRecord> saved{BindingRecord{sample.actor.id, 0x456}};
        bridge.Refresh(now, true);
        const auto permit = bridge.Current(now);
        wheel.Begin(-240);
        Require(RouteScaleWheel(bridge, permit, now, wheel, true, -1, true, true), "consume wheel press");
        Require(RouteScaleWheel(bridge, permit, now, wheel, false, -1, false, false), "consume wheel release");
        Require(bridge.Submit(permit, now, ScaleInput{ScaleInputKind::unbind, 0}), "queue unbind");
        const auto batch = bridge.Refresh(now, true);
        Require(batch.size == 2 && batch.events[0].kind == ScaleInputKind::wheel
            && batch.events[0].direction == -2 && batch.events[1].kind == ScaleInputKind::unbind,
            "queue two detents and one unbind in order");
        Require(control.Nudge(sample, batch.events[0].direction, true) && control.Requested(), "wheel starts motion");
        Require(ClearBinding(control, handle, saved) == sample.actor.id && !control.Target() && !control.Requested()
            && !handle && !saved.load(), "unbind clears live and saved binding and pending motion");
        Require(!ClearBinding(control, handle, saved), "repeated unbind is a no-op");
        saved.store({sample.actor.id, 0x456});
        Require(ClearBinding(control, handle, saved) == sample.actor.id && !saved.load(), "unbind clears a remembered unloaded target");
        handle = std::make_unique<Reference>(sample.actor.id);
        Require(ClearBinding(control, handle, saved) == sample.actor.id && !handle, "unbind clears a handle-only target");
    });

    test("write availability changes discard queued nudges and retain arrow actions", [] {
        const auto now = ScaleInputBridge::Clock::time_point{};
        ScaleInputBridge bridge;
        bridge.Refresh(now, true);
        const auto permit = bridge.Current(now);
        Require(bridge.Submit(permit, now, ScaleInput{ScaleInputKind::wheel, 1})
            && bridge.Submit(permit, now, ScaleInput{ScaleInputKind::unbind, 0})
            && bridge.Submit(permit, now, ScaleInput{ScaleInputKind::step, 1}), "queue actions while writable");
        const auto batch = bridge.Refresh(now, false);
        Require(batch.restarted && batch.size == 2 && batch.events[0].kind == ScaleInputKind::unbind
            && batch.events[1].kind == ScaleInputKind::step, "discard writes and keep arrow actions in order");
        Require(!bridge.Submit(permit, now, {}), "old wheel permit is revoked");
    });

    test("temporary actor unload preserves the binding and write eligibility returns with the actor", [] {
        auto sample = Sample();
        sample.actor.id = 0xFF001234;
        ScaleControl control;
        Require(control.Bind(sample, true), "bind a dynamic actor");
        auto handle = std::make_unique<int>(1);
        const BindingRecord record{sample.actor.id, 0x804};
        std::atomic<BindingRecord> remembered{record};
        sample.actor.scene.loaded = false;
        Require(!InvalidBinding(record, std::nullopt, false), "missing handle and form lookup are inconclusive");
        Require(!ClearInvalidBinding(control, handle, remembered, record, 0) && !control.CanWrite(sample, true), "unload pauses writes");
        Require(control.Target() == record.reference && remembered.load().reference == record.reference
            && BoundTarget(control, remembered.load()) == record.reference, "both binding records survive unload");
        sample.actor.scene.loaded = true;
        Require(!InvalidBinding(record, record.base, false) && control.CanWrite(sample, true), "same actor returning restores scaling");
    });

    test("confirmed deletion clears live and staged bindings and the diagnostic target", [] {
        auto sample = Sample();
        sample.actor.id = 0xFF001234;
        const BindingRecord record{sample.actor.id, 0x804};
        for (const bool active : {false, true}) {
            ScaleControl control;
            std::unique_ptr<int> handle;
            std::atomic<BindingRecord> remembered{record};
            if (active) {
                Require(control.Bind(sample, true), "bind the actor before it disappears");
                Require(control.Nudge(sample, -1, true), "queue motion before deletion");
            }
            Require(!ClearInvalidBinding(control, handle, remembered, record, record.reference + 1), "another form's deletion has no effect");
            Require(BoundTarget(control, remembered.load()) == record.reference, "diagnostic reports the binding before deletion");
            Require(InvalidBinding(record, std::nullopt, true), "deletion notification is evidence even with a missing handle");
            Require(ClearInvalidBinding(control, handle, remembered, record, record.reference) == record.reference, "discard the invalid binding");
            Require(!control.Target() && !control.Requested() && !remembered.load() && !BoundTarget(control, remembered.load()),
                "clear active target, pending motion, saved binding and diagnostic target");
        }
        Require(InvalidBinding(record, record.base + 1, false), "a recycled form with a different base is invalid evidence");
    });

    test("right arrow cycles 0.10 to 1.00 to 0.01 to 0.10", [] {
        const auto now = ScaleInputBridge::Clock::time_point{};
        ScaleInputBridge bridge;
        ScaleControl control;
        bridge.Refresh(now, false);
        Near(control.Step(), 0.10);
        for (const double expected : {1.00, 0.01, 0.10}) {
            Require(bridge.Submit(bridge.Current(now), now, ScaleInput{ScaleInputKind::step, 1}), "queue right arrow");
            const auto batch = bridge.Refresh(now, false);
            Require(batch.size == 1 && batch.events[0].kind == ScaleInputKind::step
                && control.CycleStep(batch.events[0].direction, true), "apply one cycle");
            Near(control.Step(), expected);
        }
    });

    test("promptless crosshair selection covers small and tall actors", [] {
        const InteractionView view{{0, 0, 100}, {2, 0, 0}};
        const CrosshairActor wolf{{{{200, 0, 0}, {200, 0, 30}, {200, 0, 50}, {200, 0, 60}}}};
        const CrosshairActor mammoth{{{{1650, 0, 0}, {1650, 0, 150}, {1650, 0, 300}, {1650, 0, 100}}}};
        const CrosshairActor offCone{{{{200, 100, 0}, {200, 100, 30}, {200, 100, 100}, {200, 100, 60}}}};
        Require(SelectCrosshairActor(view, std::array{offCone, wolf}) == 1, "nearby wolf is within the aim cone");
        Require(SelectCrosshairActor(view, std::array{wolf, mammoth}) == 1, "better alignment selects the distant mammoth");

        auto closer = mammoth;
        for (auto& point : closer.points) point.x = 400;
        Require(SelectCrosshairActor(view, std::array{mammoth, closer}) == 1, "equal alignment selects the closer actor");

        auto outOfRange = mammoth;
        for (auto& point : outOfRange.points) point.x = 2000;
        bool boundPlayer = false;
        Require(BindPreferredTarget(true,
            [&] { return SelectCrosshairActor(view, std::array{offCone, outOfRange}).has_value(); },
            [] { return false; },
            [&] { return boundPlayer = true; }) && boundPlayer, "off-cone or distant actors leave the player fallback available");
        Require(!SelectCrosshairActor({view.eye, {}}, std::array{wolf}), "degenerate aim ray rejects candidates");
    });

    test("loaded humanoid skeletons retain GTS and quadrupeds use verified native routing", [] {
        Settings config;
        auto npc = Sample(100);
        npc.actor.humanoidSkeleton = ClassifyHumanoidSkeleton({true, true, true, true, true, true});
        auto giant = npc;
        giant.actor.human = false;
        giant.actor.giant = true;
        giant.actor.humanoidSkeleton = ClassifyHumanoidSkeleton({true, true, true, true, false, true});
        auto bear = giant;
        bear.actor.id = 0x1234;
        bear.actor.giant = false;
        bear.actor.sex = Sex::male;
        bear.actor.humanoidSkeleton = ClassifyHumanoidSkeleton({true, true, true, true, false, false},
            R"(Actors\Bear\Skeleton.nif)");
        Require(npc.actor.humanoidSkeleton == true && giant.actor.humanoidSkeleton == true
            && bear.actor.humanoidSkeleton == false, "humanoid bones classify independently of creature race flags");
        Require(ClassifyHumanoidSkeleton({}, "Meshes/Actors/Character/Character Assets Female/Skeleton_Female.nif"),
            "standard humanoid model path provides the loaded skeleton fallback");
        const auto select = [&](const Observation& sample, bool verified = true) {
            return ChooseBackend(GtsAvailability::compatible, config.forceNative, verified, sample.actor.humanoidSkeleton);
        };
        Require(select(npc).backend == ScaleBackend::gts, "ordinary NPC uses GTS");
        const auto native = select(bear);
        Require(native.backend == ScaleBackend::native && native.status == BackendStatus::creatureVanilla,
            "quadruped uses native while GTS is available");
        Require(select(bear, false).backend == ScaleBackend::blocked, "creature cannot fall through to GTS");
        Require(select(giant).backend == ScaleBackend::gts && !config.forceNative, "beautified giant resumes GTS");

        ScaleControl control;
        Require(control.Bind(bear, true) && !control.CanGrow(bear.actor) && !control.Nudge(bear, 1, true),
            "native routing cannot grant growth to a male creature");
        bear.actor.sex = Sex::female;
        Require(control.CanGrow(bear.actor) && control.Nudge(bear, 1, true) && control.Advance(bear, 0.1, true) == 110,
            "a female creature grows through the verified native route");
    });

    test("backend policy prefers compatible GTS but selects verified vanilla for force and fallback", [] {
        const auto automatic = ChooseBackend(GtsAvailability::compatible, false, false);
        Require(automatic.backend == ScaleBackend::gts && automatic.status == BackendStatus::gtsV1, "verified GTS does not need vanilla writer");
        const auto forced = ChooseBackend(GtsAvailability::compatible, true, true);
        Require(forced.backend == ScaleBackend::native && forced.status == BackendStatus::forcedVanilla, "force uses native exclusively");
        const auto fallback = ChooseBackend(GtsAvailability::incompatible, false, true);
        Require(fallback.backend == ScaleBackend::native && fallback.status == BackendStatus::fallbackVanilla, "automatic fallback is explicit");
        Require(ChooseBackend(GtsAvailability::absent, false, true).status == BackendStatus::vanilla, "standalone default");
        Require(ChooseBackend(GtsAvailability::incompatible, false, false).backend == ScaleBackend::blocked, "unverified native address stops writes");
        Require(ChooseBackend(GtsAvailability::compatible, true, false).backend == ScaleBackend::blocked, "force cannot switch to another writer silently");
    });

    test("original reference and root readback conflicts suspend only the affected actor", [] {
        NativeWriteGuard watch;
        watch.Record(0x14, 125, ModelScale{1, 1.25F});
        watch.Record(0x20, 111, ModelScale{2, 1.11F});
        Require(!watch.Observe(0x14, 125, ModelScale{1, 1.25001F}), "tiny float rounding is ignored");
        Require(watch.Observe(0x14, 125, ModelScale{1, 1.0F}), "same node can be overridden while reference remains fixed");
        Require(watch.Blocked(0x14) && !watch.Blocked(0x20), "unrelated actor remains writable");
        Require(!watch.Observe(0x14, 100, ModelScale{1, 1.0F}), "no repeated conflict notifications");
        Require(!watch.Observe(0x20, 111, {}), "unloaded model does not invent a conflict");
        Require(!watch.Observe(0x20, 111, ModelScale{3, 1.0F}), "a newly loaded node establishes a new baseline");
        Require(watch.Observe(0x20, 100, ModelScale{3, 1.0F}), "changed reference detected after replacement");
        watch.Record(0x22, 155, {});
        watch.ClearObservations();
        Require(watch.Blocked(0x14) && !watch.Observe(0x22, 100, {}), "backend transition drops pending observations only");
        watch.ClearSession();
        Require(!watch.Blocked(0x14) && !watch.Blocked(0x20), "new save session resets suspensions");
    });

    test("a recycled dynamic FormID cannot inherit another actor's native write conflicts or observations", [] {
        NativeWriteGuard watch;
        constexpr FormID dynamic = 0xFF001234;
        constexpr std::uint32_t original = 0x00100100, replacement = 0x00200100;
        watch.Record(dynamic, 100, ModelScale{1, 1.0F}, original);
        Require(!watch.Observe(dynamic, 120, ModelScale{2, 1.2F}, replacement), "replacement has no prior readback");
        Require(watch.Observe(dynamic, 90, {}, original) && watch.Blocked(dynamic, original), "original instance remains blocked");
        Require(!watch.Blocked(dynamic, replacement), "same dynamic FormID with a new handle is writable");
        watch.Record(dynamic, 110, {}, replacement);
        Require(watch.Observe(dynamic, 120, {}, replacement) && watch.Blocked(dynamic, replacement), "replacement has its own guard");
        Require(watch.Block(0x1234, original) && watch.Blocked(0x1234, replacement), "placed actors keep protection across handle changes");
    });

    test("a compatible personal limit also caps native writes when supplied", [] {
        ScaleControl control;
        Immediate(control);
        auto sample = Sample(100);
        sample.scale.personalLimit = 1.20;
        Require(control.Bind(sample, true) && control.Nudge(sample, 20, true), "native growth request");
        Tick(control, sample);
        Require(sample.scale.actual == 120, "forced native growth respects a known personal cap");
        GtsMotion motion;
        const GtsScaleSample gts{1, 1, 1.20F, 1, 1, {}};
        Require(motion.Configure({}, {}) && motion.Nudge(gts, 20, .10, true), "same request on GTS backend");
        Near(*motion.Requested(), 1.20);
    });

    test("menu actions require a live handset session and the exact confirmed identity", [] {
        TargetSelection live{15, 0x100, 0x14, 0x200, true};
        const TargetRequest console{TargetAction::bindConsole, 15, 0x100, 0x200};
        Require(CheckTargetRequest(console, live) == TargetActionResult::ready, "exact selection can be confirmed");
        live.available = false;
        Require(CheckTargetRequest(console, live) == TargetActionResult::unavailable, "closed HUD or invalid hold blocks confirmed action");
        live.available = true;
        live.console = 0;
        Require(CheckTargetRequest(console, live) == TargetActionResult::changed, "no fallback for a cleared console selection");
        live.console = 0x300;
        Require(CheckTargetRequest(console, live) == TargetActionResult::changed, "different console target needs new confirmation");
        live.console = 0x200;
        ++live.epoch;
        Require(CheckTargetRequest(console, live) == TargetActionResult::changed, "reopening or loading invalidates old confirmation");
        const TargetRequest unbind{TargetAction::unbind, live.epoch, 0x100, 0x100};
        Require(CheckTargetRequest(unbind, live) == TargetActionResult::ready, "unbind accepts current or remembered identity");
        live.bound = 0x300;
        Require(CheckTargetRequest(unbind, live) == TargetActionResult::changed, "cannot silently clear a replacement binding");
        const TargetRequest player{TargetAction::bindPlayer, live.epoch, 0x300, 0x14};
        Require(CheckTargetRequest(player, live) == TargetActionResult::ready, "explicit player action");
        live.player = 0;
        Require(CheckTargetRequest(player, live) == TargetActionResult::changed, "ineligible player cannot be bound");
    });

    test("read-only diagnostics use the same quantized range and natural reset value", [] {
        ScaleControl control;
        auto sample = Sample(100, 1.05);
        ScaleOptions options;
        options.minimum = .02;
        options.maximum = 2;
        Require(control.Configure(options) && control.Bind(sample, true), "valid independent target");
        const auto lower = control.EffectiveMinimum(sample);
        const auto upper = control.EffectiveMaximum(sample);
        Require(lower && upper, "supported range is available");
        Near(*lower, .021);
        Near(*upper, 1.995);
        Require(!control.Requested(), "range inspection schedules no writes");
        GtsScaleSample gts{1.2F, 1.2F, 10.0F, 1.05F, 1.20F, {}};
        GtsMotion motion;
        Require(motion.Configure(options, {}), "configure GTS motion");
        Require(!motion.Reset(gts), "the live reference cannot supply a natural baseline");
        Require(!gts.NaturalResetScale(), "diagnostics have no natural scale without trusted evidence");
        gts.baseline = {NaturalSource::authored, 90};
        Near(gts.NaturalResetScale().value_or(0), .945);
        Require(motion.Reset(gts), "natural reset accepted");
        Near(*motion.Requested(), .945);
    });

    test("dynamic screen defaults and refresh rate bounds", [] {
        Settings config;
        Require(config.dynamicScreen && config.dynamicScreenMaxHz == 15, "dynamic screen is on at 15 Hz by default");
        for (const int hz : {0, 1, 60, 61}) {
            config.dynamicScreenMaxHz = hz;
            const auto expected = hz >= 1 && hz <= 60 ? SettingsError::none : SettingsError::display;
            Require(ValidateSettings(config) == expected, "validate dynamic screen refresh rate");
        }
    });

    test("settings validate key routing, step, bounds and layout before application", [] {
        Settings config;
        Require(ValidateSettings(config) == SettingsError::none && config.Routing().grow == 200
            && config.reset == 40 && config.autoSave, "default reset key and autosave");
        config.bind = config.grow;
        Require(ValidateSettings(config) == SettingsError::keys, "commands cannot shadow enabled scale keys");
        config.arrows = false;
        Require(ValidateSettings(config) == SettingsError::none, "disabled arrow route cannot conflict");
        config.grow = -1;
        Require(ValidateSettings(config) == SettingsError::keys, "invalid inactive key cannot truncate in transit");
        config = {};
        config.defaultStep = 0.15;
        Require(ValidateSettings(config) == SettingsError::step, "reject a fourth preset");
        config.defaultStep = 1.0;
        config.marginY = 21;
        Require(ValidateSettings(config) == SettingsError::display, "reject offscreen margin");
        config.marginY = 10;
        config.rate = std::numeric_limits<double>::infinity();
        Require(ValidateSettings(config) == SettingsError::scale, "infinite rate is rejected");
        ScaleControl control;
        Require(control.SetStep(config.defaultStep) && control.Step() == 1.0, "shared default-step selector");
    });

    test("unequipped sessions opt into a dedicated default shortcut", [] {
        Settings config;
        Require(config.ToggleKey() == 0 && !config.allowUnequippedHUD, "preserve the legacy power-only default");
        config.allowUnequippedHUD = true;
        Require(config.ToggleKey() == 64 && ValidateSettings(config) == SettingsError::none, "F6 fallback");
        config.bind = 64;
        Require(ValidateSettings(config) == SettingsError::keys, "the effective hotkey participates in collision checks");
        config.toggle = 63;
        Require(config.ToggleKey() == 63 && ValidateSettings(config) == SettingsError::none, "configured shortcut takes priority");
        Require(PhoneSessionAllowed(PhoneAccess::unequipped, PhoneHand::none, {}, false, false, true),
                "the opt-in works with empty hands and no drawn pose");
        Require(!PhoneSessionAllowed(PhoneAccess::unequipped, PhoneHand::none, {}, false, true, false),
                "option disabled ends virtual session");
        Require(!PhoneSessionAllowed(PhoneAccess::equipped, PhoneHand::left, ReadHandsetEquipment(false, true), false, true, true),
                "physical session still checks its hand");
    });

    test("a dual equip cannot enter or keep an opt-in unequipped session", [] {
        const auto dual = ReadHandsetEquipment(true, true);
        Require(dual.bothEquipped && dual.equipped == PhoneHand::none, "track dual equipment separately");
        Require(!PhoneSessionAllowed(PhoneAccess::unequipped, PhoneHand::none, dual, true, true, true),
                "dual equip blocks the opt-in HUD route and invalidates an open virtual session");
        for (const auto access : {PhoneAccess::held, PhoneAccess::equipped}) {
            for (const auto hand : {PhoneHand::left, PhoneHand::right}) {
                Require(!PhoneSessionAllowed(access, hand, dual, true, true, true),
                        "dual equip invalidates a physical session from either hand");
            }
        }
        Require(!PhoneSessionAllowed(PhoneAccess::unequipped, PhoneHand::none, ReadHandsetEquipment(true, false),
                                     true, true, true), "equipping a handset invalidates the empty-handed session");
    });

    test("reset and scale input require a fresh authorized session", [] {
        const auto allowed = [](HandsetEquipment equipment, bool equipPending) {
            const bool active = PhoneSessionAllowed(PhoneAccess::unequipped, PhoneHand::none, equipment, true, true, true);
            return PhoneControlsAllowed(active, equipPending);
        };
        Require(allowed(ReadHandsetEquipment(false, false), false), "empty-handed opt-in permits control");
        Require(!allowed(ReadHandsetEquipment(true, true), false), "dual equip forbids reset even after processing events");
        Require(!allowed(ReadHandsetEquipment(true, false), false), "opening equipment changed before the reset");
        Require(!allowed(ReadHandsetEquipment(false, false), true), "pending equip churn invalidates the old input");
        Require(!PhoneControlsAllowed(false, false), "a closed or invalidated session forbids reset");
    });

    test("live and paused screen eligibility requires a single drawn handset", [] {
        const auto left = ReadHandsetEquipment(true, false);
        Require(!HandsetScreenEligible(ReadHandsetEquipment(true, true), true, true), "dual equip has no screen source");
        Require(!HandsetScreenEligible({}, true, true), "virtual HUD has no physical screen");
        Require(!HandsetScreenEligible(left, false, true), "sheathed handset cannot hold a frame");
        Require(!HandsetScreenEligible(left, true, false), "unusable pose cannot hold a frame");
        Require(HandsetScreenEligible(left, true, true), "single drawn left handset");
        Require(HandsetScreenEligible(ReadHandsetEquipment(false, true), true, true), "single drawn right handset");
    });

    test("handset equip event revokes buffered input before the next update", [] {
        using namespace std::chrono_literals;
        ScaleInputBridge bridge;
        HandsetEquipChange equipChange;
        const auto t = ScaleInputBridge::Clock::time_point{};
        bridge.Refresh(t, true);
        const auto lease = bridge.Current(t);
        Require(bridge.Submit(lease, t, ScaleInput{ScaleInputKind::wheel, 1}), "wheel buffered under old lease");
        std::thread event([&] { equipChange.Mark(bridge); });
        event.join();
        Require(equipChange.Pending() && !bridge.Current(t + 1ms).id, "event revokes a fresh permit immediately");
        WheelPoll wheel;
        wheel.Begin(120);
        Require(!RouteScaleWheel(bridge, lease, t + 1ms, wheel, true, 1, true, true),
                "a racing dispatch leaves the stale wheel event unconsumed");
        Require(!bridge.Submit(lease, t + 1ms, ScaleInput{ScaleInputKind::step, 1}), "stale key is unconsumed");
        Require(equipChange.Consume() && !equipChange.Pending(), "main update consumes the equipment change");
        const auto batch = bridge.Refresh(t + 2ms, true);
        Require(batch.restarted && batch.size == 0, "queued work from the old lease was discarded");
    });

    test("deferred scale waits through repeated input and the final release", [] {
        using namespace std::chrono_literals;
        DeferredScale delay;
        const auto start = DeferredScale::Clock::time_point{};
        Require(!delay.Waiting(start, false), "no pending adjustment");
        delay.Adjusted(start);
        Require(delay.Waiting(start + 349ms, false) && !delay.Waiting(start + 350ms, false), "350 ms wheel quiet period");
        delay.Adjusted(start + 200ms);
        Require(delay.Waiting(start + 350ms, false) && delay.Waiting(start + 600ms, true), "new input or a held key blocks writes");
        delay.Adjusted(start + 600ms);
        Require(delay.Waiting(start + 949ms, false) && !delay.Waiting(start + 950ms, false), "quiet period starts after release");
        delay.Cancel();
        Require(!delay.Waiting(start + 601ms, false), "cancellation drops the pending deadline");
    });

    test("game clock reports whole in-game minutes and wraps at midnight", [] {
        Require(GameClockMinutes(11.25) == 675 && GameClockMinutes(23.999) == 1439, "hours include fractional minutes");
        Require(GameClockMinutes(24.0) == 0 && GameClockMinutes(0.0) == 0, "midnight");
        Require(!GameClockMinutes(-0.1) && !GameClockMinutes(24.1)
                && !GameClockMinutes(std::numeric_limits<double>::quiet_NaN()), "invalid game clock data");
    });

#if defined(SCALER_TEST_SETTINGS_FILE)
    test("shipped Scale Settings copy and concise feedback match both languages", [] {
        const LanguageCatalog catalog(SCALER_TEST_LANGUAGES);
        const auto& english = catalog.Find("en");
        const auto& chinese = catalog.Find("zh-CN");
        Require(chinese.Id() == "zh-CN", "the shipped Chinese catalog loads");
        struct Copy {
            TextKey key;
            std::string_view en;
            std::string_view zh;
        };
        Require(Settings{}.reset == 40, "the reset key caption must not change the physical scan code");
        constexpr Copy expected[]{
            {TextKey::menu_hotkey_quote, "/", "/"},
            {TextKey::menu_input_heading, "Input Settings", "输入设置"},
            {TextKey::menu_backend_override_heading, "Scale Settings", "缩放设置"},
            {TextKey::menu_force_vanilla, "Use Native SetScale", "缩放采用原生 SetScale"},
            {TextKey::menu_force_vanilla_checked, "[x] Use Native SetScale", "[x] 缩放采用原生 SetScale"},
            {TextKey::menu_hotkey_conflict, "Key already in use. Choose another.", "按键已被占用，请另选。"},
            {TextKey::menu_invalid_backend, "Invalid setting", "修改违规"},
            {TextKey::menu_invalid_bounds, "Minimum size cannot exceed maximum size.", "体型下限不能高于上限。"},
            {TextKey::menu_invalid_display, "Invalid change", "修改无效"},
            {TextKey::menu_invalid_hotkey, "Invalid change", "修改无效"},
            {TextKey::menu_invalid_mode, "Invalid setting", "修改违规"},
            {TextKey::menu_invalid_repeat, "Invalid change", "修改无效"},
            {TextKey::menu_invalid_scale, "Invalid change", "修改无效"},
            {TextKey::menu_invalid_step, "Invalid setting", "修改违规"},
            {TextKey::menu_maximum_scale, "Upper Size Limit", "手机缩放上限"},
            {TextKey::menu_maximum_scale_help, "Maximum size adjustable by the phone. 0 removes the limit. Resets are unaffected.", "手机可调整的体型上限，0 为不限，不影响重置。"},
            {TextKey::menu_minimum_scale, "Lower Size Limit", "手机缩放下限"},
            {TextKey::menu_minimum_scale_help, "Minimum size adjustable by the phone. 0 removes the limit. Resets are unaffected.", "手机可调整的体型下限，0 为不限，不影响重置。"},
            {TextKey::menu_only_female_growth, "Only Female Actors Can Grow", "仅女性角色可增大"},
            {TextKey::menu_reset_help, "Resets the bound actor using the mode selected under Scale Settings.", "按「缩放设置」中选择的方式重置当前目标。"},
            {TextKey::menu_targets_native_readback, "Native scaling paused due to an external scale conflict.", "检测到外部缩放冲突，已暂停原生缩放。"},
            {TextKey::notify_native_conflict, "Size Scaler: Native scaling paused due to an external scale conflict.", "Size Scaler：检测到外部缩放冲突，已暂停原生缩放。"},
            {TextKey::menu_reset_mode_help, "Reset to original size or base scale (1.00×).", "恢复初始体型或基准倍率（1.00×）。"},
            {TextKey::menu_reset_natural, "Natural initial size", "自然初始体型"},
            {TextKey::menu_reset_one, "Base 1.00×", "基准 1.00×"},
            {TextKey::menu_safety_heading, "Scale Parameters", "缩放参数"},
            {TextKey::menu_scale_rate, "Size Change Rate (×/s)", "体型变化速率（倍/秒）"},
            {TextKey::menu_scaling, "Scale Settings", "缩放设置"},
            {TextKey::menu_settings_write_failed, "Save failed. Changes remain active. Try again.", "保存失败，修改仍然有效，请重试。"},
            {TextKey::menu_step_large, "1.00×", "1.00×"},
            {TextKey::notify_reset_baseline_pending, "Size Scaler: Waiting for initial size data. Try resetting again shortly.",
                "Size Scaler：正在读取初始体型数据，请稍后再试。"},
            {TextKey::notify_settings_write_failed, "Save failed. Changes remain active. Reopen Settings to retry.", "保存失败，修改仍然有效，请打开设置重试。"},
            {TextKey::menu_dynamic_screen_help, "Updates the handset screen in real time.", "实时更新实体手机屏幕。"},
            {TextKey::menu_auto_save_help, "Saves changes when closing the menu. Otherwise, changes last until you quit unless saved manually.", "关闭菜单时自动保存修改。关闭此选项后，未手动保存的修改仅在本次运行中有效。"},
            {TextKey::menu_save_settings_help, "Saves current settings to ScalerPhone.ini at any time.", "随时将当前设置保存至 ScalerPhone.ini。"},
            {TextKey::menu_settings_saved, "Settings saved", "设置已保存"},
            {TextKey::menu_format_heading, "Language & Formats", "语言与格式"},
            {TextKey::menu_comparison_mode, "Compare To", "对比基准"},
            {TextKey::menu_scale_bounds_help, "Limits size adjustments through the phone. Set either limit to 0 to disable it. Resets are unaffected.", "仅限制手机可调整的体型范围，任一限值设为 0 即取消对应限制，不影响重置。"},
        };
        for (const auto& [key, en, zh] : expected) {
            Require(english.Text(key) == en && chinese.Text(key) == zh, TextKeyName(key).data());
            Require(Language::BuiltInEnglish().Text(key) == en, TextKeyName(key).data());
        }
    });

    test("language discovery, Unicode INI parsing, duplicates and layered fallbacks", [&] {
        const auto directory = std::filesystem::temp_directory_path() /
            ("scalerphone-catalog-" + std::to_string(GetCurrentProcessId()));
        Require(std::filesystem::create_directory(directory), "make a fresh language sandbox");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(directory, error); }
        } cleanup{directory};

        const auto file = [&](const char* name, std::string_view bytes) {
            std::ofstream output(directory / name, std::ios::binary);
            Require(static_cast<bool>(output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))), "write language fixture");
        };
        file("en.ini", "[Language]\r\nName=English\r\n\r\n[Strings]\r\nhud_unbound=English from disk\r\n"
            "menu_step_large=Large step from English\r\n");
        file("ja-JP.ini", "\xef\xbb\xbf[Language]\nName=日本語 🐉\n\n[Strings]\n ; full-line comment\n\t# also a comment\n"
            "hud_paused=<img src=x onerror=alert(1)>\nhud_resume_hint=再開してください\nhud_grow=拡大\nhud_target=目標=値\nhud_target=second\nhud_step=\n"
            "hud_player={1}/{0}/{0} {bad}\n");
        file("broken.ini", "[Language]\nName=Broken\n[Strings]\nhud_unbound=\xc0\xaf");
        file("truncated.ini", "[Language]\nName=Truncated\n[Strings]\nhud_target=\xf0\x9f");
        file("surrogate.ini", "[Language]\nName=Surrogate\n[Strings]\nhud_target=\xed\xa0\x80");
        file("malformed.ini", "[Language]\nName=Malformed\n[Strings]\nmissing equals\n");
        file("missing.ini", "[Strings]\nhud_target=Ignored\n");
        file("nameless.ini", "[Language]\nName= \t\n[Strings]\nhud_target=Ignored\n");
        file("missing-strings.ini", "[Language]\nName=Missing Strings\n");
        file("ignored.txt", "[Language]\nName=Ignored\n[Strings]\n");
        Require(std::filesystem::create_directory(directory / "folder.ini"), "ignore a directory with the INI extension");

        int warnings = 0;
        const LanguageCatalog catalog(directory, [&](const auto&, std::size_t, const char*) { ++warnings; });
        const auto choices = catalog.Choices();
        Require(choices.size() == 2 && choices[0].Id() == "en" && choices[1].Id() == "ja-JP"
            && choices[1].Name() == "日本語 🐉" && warnings == 8, "menu lists valid discovered headers in stable order");
        const auto& japanese = catalog.Find("JA-jp");
        Require(&japanese == &choices[1] && japanese.Text(TextKey::hud_target) == "目標=値", "case-insensitive ID; keep first key and embedded equals");
        Require(japanese.Text(TextKey::hud_step).empty(), "present empty value overrides the fallback");
        Require(japanese.Text(TextKey::hud_unbound) == "English from disk"
            && japanese.Text(TextKey::hud_shrink) == "SHRINK", "missing keys use English then compiled defaults");
        Require(japanese.Text(TextKey::menu_step_large) == "Large step from English",
            "older translations inherit the large step from the installed English catalog");
        Require(japanese.Format(TextKey::hud_player, {"1.00×"}) == "{1}/1.00×/1.00× {bad}", "missing and malformed fields stay literal");
        Require(&catalog.Find("broken") == &choices[0], "corrupt third-party file falls back safely");
        HudSnapshot sample;
        sample.name = "法劳达";
        Settings selected;
        selected.language = japanese.Id();
        selected.lengthUnit = LengthUnit::imperial;
        selected.timeFormat = TimeFormat::twentyFourHour;
        const auto user = directory / "user" / "ScalerPhone.ini";
        Require(SaveSettingsFile(user, selected) && ReadSettingsFile(user) == selected, "save and reload language and unit for HUD");
        const auto reloaded = ReadSettingsFile(user);
        sample.paused = true;
        sample.canGrow = {true, false};
        sample.english = catalog.Find(reloaded.language);
        sample.estimatedHeightMeters.unit = reloaded.lengthUnit;
        sample.gameMinutes = 925;
        sample.timeFormat = reloaded.timeFormat;
        Require(reloaded.timeFormat == TimeFormat::twentyFourHour, "time format persisted");
        sample.estimatedHeightMeters = 1.82;
        const auto packet = BuildHudPacket(sample, 1);
        Require(packet.find("\"language\":\"ja-JP\"") != std::string::npos && packet.find("法劳达") != std::string::npos
            && packet.find("\"estimatedHeightMeters\":1.82,\"lengthUnit\":1") != std::string::npos
            && packet.find("\"hud_target\":\"目標=値\"") != std::string::npos && packet.find("<img") == std::string::npos
            && packet.find("\\u003cimg src=x onerror=alert(1)\\u003e") != std::string::npos,
            "real HUD packet carries translated Unicode and escaped markup");
        if (argc == 2) {
            std::ofstream fixture(argv[1], std::ios::binary);
            Require(static_cast<bool>(fixture << packet), "publish the packet for the JavaScript integration test");
        }

        file("en.ini", "[Language]\nName=English\n[Strings]\ninvalid");
        const LanguageCatalog corruptEnglish(directory);
        Require(corruptEnglish.Find("ja-JP").Text(TextKey::menu_step_large) == "1.00×",
            "the compiled fallback supplies the large step when English cannot load");
        Require(corruptEnglish.Find("ja-JP").Text(TextKey::hud_unbound) == Language::BuiltInEnglish().Text(TextKey::hud_unbound)
            && corruptEnglish.Choices().front().Id() == "en", "corrupt English uses the compiled fallback");
        Require(std::filesystem::remove(directory / "en.ini"), "remove test English file");
        Require(LanguageCatalog(directory).Find("en").Text(TextKey::menu_language) == "Language", "missing English uses compiled fallback");

        const std::array candidates{directory / "missing", directory};
        Require(ResolveLanguageDirectory(candidates) == directory, "choose installed fallback if the primary path is missing");
        Require(std::filesystem::create_directory(candidates[0]) && ResolveLanguageDirectory(candidates) == candidates[0],
            "prefer the game Data path when both directories exist");
    });

    test("language IDs migrate and persist through the settings draft", [] {
        const auto directory = std::filesystem::temp_directory_path() /
            ("scalerphone-language-settings-" + std::to_string(GetCurrentProcessId()));
        Require(std::filesystem::create_directory(directory), "make a fresh settings sandbox");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(directory, error); }
        } cleanup{directory};

        std::ofstream(directory / "ja-JP.ini", std::ios::binary) << "[Language]\nName=日本語\n[Strings]\nhud_grow=拡大\n";
        std::ofstream(directory / L"Українська.ini", std::ios::binary) << "[Language]\nName=Українська\n[Strings]\nhud_grow=Збільшити\n";
        const LanguageCatalog catalog(directory);
        const auto user = directory / "ScalerPhone.ini";
        const auto load = [&](const wchar_t* key, const wchar_t* value, const char* expected) {
            Require(WritePrivateProfileStringW(L"Display", key, value, user.c_str()), "write legacy setting");
            Require(ReadSettingsFile(user).language == expected, "migrate legacy setting");
        };
        load(L"English", L"0", "zh-CN");
        load(L"English", L"1", "en");
        load(L"Language", L"0", "zh-CN");
        load(L"Language", L"1", "en");
        SettingsDraftStore draft(ReadSettingsFile(user));
        const auto commit = [&](const Settings& config) { return SaveSettingsFile(user, config); };
        for (const auto* id : {"ja-JP", "Українська"}) {
            auto selected = draft.Draft();
            selected.language = catalog.Find(id).Id();
            Require(selected.language == id, "choose the discovered ID");
            Require(draft.Accept(selected, true).error == SettingsError::none
                && draft.ShouldSave(selected, SettingsAction::saveOnClose)
                && draft.CompleteSave(selected, commit(selected)) == MenuResult::saved, "save the selected catalog entry");
            const auto restored = ReadOrCreateSettings({user, {}, {}});
            Require(restored.language == id && &catalog.Find(restored.language) == &catalog.Find(id), "restore custom selection on reload");
            wchar_t raw[64]{};
            GetPrivateProfileStringW(L"Display", L"Language", L"", raw, 64, user.c_str());
            Require(WideToUtf8(raw) == id, "the config persists the filename stem");
        }
        auto unknown = draft.Draft();
        unknown.language = "ru-RU";
        Require(SaveSettingsFile(user, unknown) && ReadSettingsFile(user).language == "ru-RU"
            && catalog.Find("ru-RU").Id() == "en", "preserve a valid absent ID while displaying English");
    });

    test("the shipped INI supplies the built-in settings to Restore Defaults", [] {
        const std::filesystem::path file = SCALER_TEST_DEFAULTS_INI;
        Require(std::filesystem::is_regular_file(file), "the shipped defaults INI is available");
        const SettingsPaths paths{{}, {}, {file}};
        Require(ReadSettingsFile(file) == Settings{}, "the shipped INI matches every built-in setting");
        Settings draft;
        draft.language = "zh-CN";
        draft.lengthUnit = LengthUnit::imperial;
        draft.mode = ScaleMode::smooth;
        draft.minimum = 0.05;
        const auto restored = DefaultsForDraft(ReadDefaultSettings(paths), draft, false);
        Require(restored.language == "en" && restored.mode == ScaleMode::delayed
            && restored.minimum == 0.10 && restored.maximum == 100.00, "Restore Defaults resets both bounds");
        Require(restored.lengthUnit == LengthUnit::metric, "Restore Defaults selects Metric");
    });

    test("length units default to Metric, round-trip in Display, and repair invalid values", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-length-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        std::ofstream(file) << "[Config]\nVersion=2\n[Display]\nHUDScale=110\n[Scale]\nUnitsPerSecond=2.5\nDefaultStep=0.01\n";
        auto config = ReadSettingsFile(file);
        Require(Settings{}.lengthUnit == LengthUnit::metric && config.lengthUnit == LengthUnit::metric
            && config.hudScale == 110, "older INIs use Metric and preserve existing settings");
        Require(GetPrivateProfileIntW(L"Display", L"LengthUnit", 9, file.c_str()) == 9, "reads leave the old INI intact");
        Require(config.timeFormat == TimeFormat::twelveHour, "legacy missing clock format defaults to 12-hour");
        for (const auto unit : {LengthUnit::imperial, LengthUnit::metric}) {
            config.lengthUnit = unit;
            Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config, "length unit round-trip");
            Require(GetPrivateProfileIntW(L"Display", L"LengthUnit", 9, file.c_str()) == static_cast<int>(unit),
                "length unit persisted as a numeric Display enum");
            Require(config.Scale().unitsPerSecond == 2.5 && config.defaultStep == 0.01, "length units do not affect rate or step");
        }
        for (const int invalid : {-1, 2, 256}) {
            config.lengthUnit = static_cast<LengthUnit>(invalid);
            Require(CheckSettings(config).error == SettingsError::display && !SaveSettingsFile(file, config),
                "invalid length enum is rejected");
            Require(RepairSettings(config).lengthUnit == LengthUnit::metric, "repair replaces the invalid enum");
        }
        for (const auto* invalid : {L"-1", L"2", L"256", L"unknown"}) {
            Require(WritePrivateProfileStringW(L"Display", L"LengthUnit", invalid, file.c_str()), "write invalid INI enum");
            const auto repaired = ReadSettingsFile(file);
            Require(repaired.lengthUnit == LengthUnit::metric && repaired.hudScale == 110 && repaired.rate == 2.5,
                "repair restores Metric and preserves unrelated settings");
        }
    });

    test("player comparison round-trips in Display and defaults off for legacy INIs", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-comparison-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        std::ofstream(file) << "[Config]\nVersion=2\n[Display]\nHUDScale=110\n";
        auto config = ReadSettingsFile(file);
        Require(!config.playerComparison && config.hudScale == 110, "missing player comparison inherits the neutral reference");
        for (const auto enabled : {true, false}) {
            config.playerComparison = enabled;
            config.hudScale = enabled ? 200 : 50;
            Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config, "persist the player comparison and HUD scale");
            wchar_t raw[16]{};
            GetPrivateProfileStringW(L"Display", L"PlayerComparisonSilhouette", L"", raw, 16, file.c_str());
            Require(std::wstring_view(raw) == (enabled ? L"true" : L"false"), "persist the named Display key");
        }
        for (const auto* invalid : {L"49", L"201"}) {
            Require(WritePrivateProfileStringW(L"Display", L"HUDScale", invalid, file.c_str()), "write invalid HUD scale");
            Require(ReadSettingsFile(file).hudScale == 100, "repair invalid INI HUD scale to 100");
        }
    });

    test("autosave round-trips in Diagnostics and legacy GTS caps are ignored", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-autosave-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        std::ofstream(file) << "[Config]\nVersion=2\n[Scale]\nMinimum=0.02\nGTSMaximum=0.001\nfGtsMaximum=invalid\n";
        auto config = ReadSettingsFile(file);
        Require(config.autoSave && config.reset == 40 && config.minimum == 0.02, "inherit defaults and keep valid scale settings");
        Require(config.language == "en" && config.mode == ScaleMode::delayed, "missing language and mode use the new defaults");
        for (const bool enabled : {false, true}) {
            config.autoSave = enabled;
            Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config, "persist autosave preference");
            wchar_t raw[16]{};
            GetPrivateProfileStringW(L"Diagnostics", L"AutoSave", L"", raw, 16, file.c_str());
            Require(std::wstring_view(raw) == (enabled ? L"true" : L"false"), "persist the Diagnostics key");
        }
    });

    test("dynamic screen settings round-trip and repair in schema v2", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-screen-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        std::ofstream(file) << "[Config]\nVersion=2\n[Display]\nHUDScale=110\n";
        auto config = ReadSettingsFile(file);
        Require(config.dynamicScreen && config.dynamicScreenMaxHz == 15 && config.hudScale == 110,
            "existing v2 INI inherits the new defaults");
        config.dynamicScreen = false;
        config.dynamicScreenMaxHz = 60;
        Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config, "persist dynamic screen settings");
        Require(GetPrivateProfileIntW(L"Config", L"Version", 0, file.c_str()) == 2
            && GetPrivateProfileIntW(L"Display", L"DynamicScreen", 1, file.c_str()) == 0
            && GetPrivateProfileIntW(L"Display", L"DynamicScreenMaxHz", 0, file.c_str()) == 60,
            "save the display keys in schema v2");
        Require(WritePrivateProfileStringW(L"Display", L"DynamicScreenMaxHz", L"61", file.c_str()), "write invalid rate");
        const auto repaired = ReadSettingsFile(file);
        Require(repaired.dynamicScreenMaxHz == 15 && !repaired.dynamicScreen, "repair the rate and keep the toggle");
    });

    test("round-trip a UTF-8 BOM configuration without a profile API cache", [] {
        const auto path = std::filesystem::temp_directory_path() / ("ScalerPhone-raw-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini");
        struct Cleanup { std::filesystem::path file; ~Cleanup() { std::error_code ec; std::filesystem::remove(file, ec); } } cleanup{path};
        std::ofstream(path, std::ios::binary) << "\xef\xbb\xbf" "[Display]\r\nHUDScale=117\r\n; preserved\r\n";
        auto cfg = ReadSettingsFile(path);
        Require(cfg.hudScale == 117, "read first section after UTF-8 BOM from disk");
        cfg.timeFormat = TimeFormat::twentyFourHour;
        Require(SaveSettingsFile(path, cfg) && ReadSettingsFile(path) == cfg, "disk-backed save and reopen");
        std::ifstream input(path, std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(input), {}};
        Require(bytes.starts_with("\xef\xbb\xbf") && bytes.find("; preserved") != bytes.npos, "keep encoding and comments");
    });

    test("INI migration preserves unknown data and reloads persisted settings", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-config-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        Require(ReadSettingsFile(file).bind == 39, "missing INI uses legacy default");
        std::ofstream(file) << "[Input]\nBindKey=65\nWheel=broken\n[Scale]\nMinimum=0.75\nMaximum=0.5\n[Display]\nEnglish=1\n[Personal]\nKeep=Custom\n";
        auto config = ReadSettingsFile(file);
        Require(config.bind == 65 && config.wheel && config.minimum == 0.10 && config.maximum == .50, "repair only invalid settings");
        Require(!config.allowUnequippedHUD && config.mode == ScaleMode::smooth, "legacy English flag preserves the old default mode");
        Require(config.language == "en", "legacy English flag migrates");
        config.language = "zh-CN";
        config.hudCorner = 3;
        config.hudScale = 115;
        config.onlyFemaleGrowth = false;
        config.forceNative = true;
        config.allowUnequippedHUD = true;
        config.mode = ScaleMode::delayed;
        config.rate = 2.75;
        Require(SaveSettingsFile(file, config), "persist and migrate");
        const auto after = ReadSettingsFile(file);
        Require(after.hudCorner == 3 && after.hudScale == 115 && after.bind == 65 && !after.onlyFemaleGrowth && after.forceNative
                && after.rate == 2.75 && after.allowUnequippedHUD && after.mode == ScaleMode::delayed && after.ToggleKey() == 64
                && after.language == "zh-CN",
                "reloaded INI reflects the saved menu values");
        const auto contents = [&] {
            std::ifstream stream(file, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        };
        const auto saved = contents();
        Require(saved.find("Keep=Custom") != std::string::npos && saved.find("Version=2") != std::string::npos,
                "retain unknown keys and write a version");
        Require(saved.find("Mode=1") != std::string::npos, "persist a single selected mode");
        bool verifiedAtStartup{};
        const auto initial = ReadOrCreateSettings({file, {}, {}}, &verifiedAtStartup);
        Require(verifiedAtStartup && initial == after, "seed the persisted snapshot from a valid user INI");
        SettingsDraftStore menu(initial, verifiedAtStartup);
        config.hudScale = 116;
        Require(menu.Accept(config, false).error == SettingsError::none && menu.Dirty() && contents() == saved,
            "applying an edit leaves the user INI unchanged");
        const auto pending = menu.TakePending();
        Require(pending.size() == 1 && std::holds_alternative<Settings>(pending.front()), "publish an apply command only");
        const auto applied = std::get<Settings>(pending.front());
        const HANDLE reader = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(reader != INVALID_HANDLE_VALUE, "hold INI open without delete sharing");
        const bool verified = SaveSettingsFile(file, applied);
        CloseHandle(reader);
        Require(menu.CompleteSave(applied, verified) == MenuResult::writeFailed && menu.Dirty()
            && menu.Draft() == applied && *menu.Persisted() == after && contents() == saved,
            "a real locked destination preserves the INI, applied settings and dirty state");
        config.maximum = -1;
        Require(!SaveSettingsFile(file, config) && contents() == saved, "invalid draft does not replace a valid file");
        Require(menu.CompleteSave(applied, SaveSettingsFile(file, applied)) == MenuResult::saved && !menu.Dirty()
            && ReadSettingsFile(file) == applied, "retry writes the same applied snapshot after the lock is released");
        std::ofstream(file) << "[Config]\nVersion=4\n[Input]\nBindKey=65\n";
        Require(ReadOrCreateSettings({file, {}, {}}, &verifiedAtStartup).bind == 39 && !verifiedAtStartup,
            "an unsupported schema uses defaults without marking them persisted");
        config.maximum = 10;
        const auto future = contents();
        Require(!SaveSettingsFile(file, config) && contents() == future, "future schema cannot be replaced");
        for (const auto* version : {"broken", "-2"}) {
            std::ofstream(file) << "[Config]\nVersion=" << version << "\n[Input]\nBindKey=65\n[Personal]\nKeep=Custom\n";
            auto repaired = ReadSettingsFile(file);
            Require(repaired.bind == 65, "known settings survive a corrupt version");
            repaired.bind = 66;
            Require(SaveSettingsFile(file, repaired), "save replaces a corrupt version");
            Require(ReadSettingsFile(file).bind == 66 && contents().find("Version=2") != std::string::npos
                && contents().find("Keep=Custom") != std::string::npos, "recover without deleting unknown settings");
        }
        Require(!SaveSettingsFile(file / "ScalerPhone.ini", config), "write failure is reported");
        std::ofstream(file) << "[Scale]\nImmediate=0\nDeferredScale=0\n";
        Require(ReadSettingsFile(file).mode == ScaleMode::smooth, "migrate explicit legacy Smooth flags");
        std::ofstream(file) << "[Scale]\nImmediate=1\n";
        Require(ReadSettingsFile(file).mode == ScaleMode::immediate, "migrate legacy immediate");
        std::ofstream(file) << "[Scale]\nImmediate=1\nDeferredScale=1\n";
        Require(ReadSettingsFile(file).mode == ScaleMode::delayed, "migrate delay to delayed smooth");
        std::ofstream(file) << "[Scale]\nImmediate=1\nDeferredScale=1\nMode=0\n";
        Require(ReadSettingsFile(file).mode == ScaleMode::smooth, "new selection takes precedence");
    });

    test("INI persists OnlyFemaleGrowth and migrates legacy AllowAllGrowth", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-growth-test-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};

        Require(ReadSettingsFile(file).onlyFemaleGrowth, "a missing INI restricts growth to female actors");
        for (const bool onlyFemale : {false, true}) {
            Require(WritePrivateProfileStringW(L"Scale", L"AllowAllGrowth", onlyFemale ? L"0" : L"1", file.c_str())
                && WritePrivateProfileStringW(L"Scale", L"OnlyFemaleGrowth", nullptr, file.c_str()),
                "write legacy growth setting");
            auto config = ReadSettingsFile(file);
            Require(config.onlyFemaleGrowth == onlyFemale, "legacy value is inverted");

            config.onlyFemaleGrowth = !onlyFemale;
            Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config,
                "saved growth setting takes precedence over conflicting legacy value");
            wchar_t raw[16]{};
            GetPrivateProfileStringW(L"Scale", L"OnlyFemaleGrowth", L"", raw, static_cast<DWORD>(std::size(raw)), file.c_str());
            Require(std::wstring_view(raw) == (config.onlyFemaleGrowth ? L"true" : L"false"),
                "new growth setting is written as a text boolean");
        }
        Require(WritePrivateProfileStringW(L"Scale", L"OnlyFemaleGrowth", L"invalid", file.c_str())
            && WritePrivateProfileStringW(L"Scale", L"AllowAllGrowth", L"1", file.c_str())
            && ReadSettingsFile(file).onlyFemaleGrowth, "a present invalid new key uses the default");
    });

    test("first local startup migrates legacy settings and later startups keep local values", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto directory = std::filesystem::current_path() / ("ScalerPhone-local-test-" + std::to_string(nonce));
        const auto legacy = directory / "legacy.ini";
        const auto local = directory / "user" / "ScalerPhone.ini";
        struct Cleanup
        {
            std::filesystem::path legacy, local;
            ~Cleanup()
            {
                std::error_code error;
                std::filesystem::remove(local, error);
                std::filesystem::remove(local.parent_path(), error);
                std::filesystem::remove(legacy, error);
                std::filesystem::remove(legacy.parent_path(), error);
            }
        } cleanup{legacy, local};
        std::filesystem::create_directory(directory);
        const auto bytes = [](const std::filesystem::path& path) {
            std::ifstream stream(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream), {});
        };
        const auto* preferences = "[Input]\nResetKey=88\n[Display]\nLanguage=0\n[Scale]\nMode=0\nMinimum=0.05\n";
        std::ofstream(legacy) << preferences;
        const auto legacyBefore = bytes(legacy);
        const SettingsPaths paths{local, {legacy}, {}};
        const auto migrated = ReadOrCreateSettings(paths);
        Require(migrated.language == "zh-CN" && migrated.mode == ScaleMode::smooth && migrated.minimum == 0.05
                && migrated.reset == 88, "migration preserves Chinese, Smooth and the custom minimum");
        Require(std::filesystem::is_regular_file(local) && ReadSettingsFile(local) == migrated,
                "first launch persists the migrated preferences");
        Require(bytes(legacy) == legacyBefore, "migration leaves the legacy INI untouched");

        std::ofstream(local) << "[Config]\nVersion=2\n" << preferences;
        const auto localBefore = bytes(local);
        Require(ReadOrCreateSettings(paths) == migrated, "startup preserves existing saved preferences");
        Require(bytes(local) == localBefore, "startup leaves the user INI untouched");
    });

    test("partial legacy INIs retain missing scale defaults and inherit Metric", [] {
        const auto root = std::filesystem::current_path() /
            ("ScalerPhone-legacy-defaults-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        struct Cleanup {
            std::filesystem::path root;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(root, error); }
        } cleanup{root};
        const auto paths = MakeSettingsPaths(root, {}, {});
        const auto legacy = paths.legacy[0];
        std::filesystem::create_directories(legacy.parent_path());
        std::ofstream(legacy) << "[Config]\nVersion=2\n[Display]\nHUDScale=112\n[Scale]\nMaximum=0.05\n";
        auto migrated = ReadOrCreateSettings(paths);
        Require(migrated.lengthUnit == LengthUnit::metric && migrated.minimum == 0.01
            && migrated.maximum == 0.05 && migrated.mode == ScaleMode::smooth && migrated.hudScale == 112,
            "omitted legacy settings keep the old defaults and a maximum below the new minimum");
        Require(ReadSettingsFile(paths.user) == migrated, "the migrated INI preserves the effective legacy values");

        for (const int language : {0, 1}) {
            std::ofstream(paths.user) << "[Config]\nVersion=2\n[Display]\nLanguage=" << language << "\n";
            migrated = ReadOrCreateSettings(paths);
            Require(migrated.language == (language ? "en" : "zh-CN") && migrated.lengthUnit == LengthUnit::metric
                && migrated.minimum == 0.01 && migrated.mode == ScaleMode::smooth,
                "numeric language identifies a legacy INI even in the current location");
        }

        std::ofstream(paths.user) << "[Config]\nVersion=1\n[Display]\nHUDScale=112\n";
        migrated = ReadOrCreateSettings(paths);
        Require(migrated.minimum == 0.01 && migrated.mode == ScaleMode::smooth, "honor a legacy schema in the current location");
        std::ofstream(paths.user) << "[Config]\nVersion=2\n[Display]\nLanguage=en\nHUDScale=112\n";
        const auto current = ReadOrCreateSettings(paths);
        Require(current.minimum == 0.10 && current.mode == ScaleMode::delayed && current.lengthUnit == LengthUnit::metric,
            "partial current INIs inherit the v0.6.10 defaults");
    });

    test("INI round trips disabled bounds and preserves stored ceilings on upgrade", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto directory = std::filesystem::current_path() / ("ScalerPhone-phase-b-" + std::to_string(nonce));
        std::filesystem::create_directory(directory);
        const auto file = directory / "ScalerPhone.ini";
        const auto legacy = directory / "legacy.ini";
        for (const auto& [minimum, maximum] : {std::pair{0.0, 100.0}, std::pair{.1, 0.0},
                 std::pair{0.0, 0.0}, std::pair{.000001, 3.0e38}}) {
            Settings config;
            config.minimum = minimum;
            config.maximum = maximum;
            Require(SaveSettingsFile(file, config) && ReadSettingsFile(file) == config, "round-trip saved bound pair");
        }
        const SettingsPaths paths{file, {legacy}};
        for (const auto& [maximum, inheritedMin] : {std::pair{10.0, .01}, std::pair{.05, .01},
                 std::pair{0.0, .01}, std::pair{.005, 0.0}}) {
            std::filesystem::remove(file);
            std::ofstream(legacy) << "[Config]\nVersion=1\n[Scale]\nMaximum=" << maximum << '\n';
            const auto config = ReadOrCreateSettings(paths);
            Require(config.minimum == inheritedMin && config.maximum == maximum && ReadSettingsFile(file) == config,
                "keep the explicit legacy ceiling and any compatible inherited minimum");
        }
        std::ofstream(file) << "[Config]\nVersion=2\n[Scale]\nMaximum=0.05\n";
        const auto inherited = ReadSettingsFile(file);
        Require(inherited.minimum == 0.0 && inherited.maximum == .05, "repair an inherited minimum, preserving the ceiling");
        for (const auto* bad : {"-1", "nan", "inf", "not-a-number", "1e999"}) {
            std::ofstream(file) << "[Scale]\nMinimum=0\nMaximum=" << bad << '\n';
            const auto config = ReadSettingsFile(file);
            Require(config.minimum == 0 && config.maximum == 100.0, "replace invalid INI value with its default");
        }
        std::filesystem::remove(file);
        std::filesystem::remove(legacy);
        std::filesystem::remove(directory);
    });

    test("new user INI wins over legacy regardless of schema version", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto directory = std::filesystem::current_path() / ("ScalerPhone-config-priority-" + std::to_string(nonce));
        struct Cleanup
        {
            std::filesystem::path directory;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(directory, error); }
        } cleanup{directory};
        const auto local = directory / "Data/SKSE/Plugins/ScalerPhone/ScalerPhone.ini";
        const auto defaults = directory / "Data/ScalerPhone.defaults.ini";
        const auto legacy = directory / "Documents.ini";
        std::filesystem::create_directories(local.parent_path());
        std::ofstream(defaults) << "[Display]\nHUDScale=112\n";
        std::ofstream(legacy) << "[Display]\nHUDScale=107\n";
        std::ofstream(local) << "[Config]\nVersion=1\n[Display]\nHUDScale=117\n";
        Require(ReadOrCreateSettings(SettingsPaths{local, {legacy}, {defaults}}).hudScale == 117, "new path takes precedence even with a version-1 file");
    });

    test("INI repair retains unrelated valid fields and the first explicit binding", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto file = std::filesystem::current_path() / ("ScalerPhone-repair-" + std::to_string(nonce) + ".ini");
        struct Cleanup
        {
            std::filesystem::path file;
            ~Cleanup() { std::error_code error; std::filesystem::remove(file, error); }
        } cleanup{file};
        std::ofstream(file) << "[Input]\nBindKey=65\nResetKey=65\nRepeatDelay=inf\nRepeatInterval=0.5\n"
            "[Scale]\nMinimum=nan\nMaximum=8\nMode=99\nUnitsPerSecond=2.75\n"
            "[Display]\nLanguage=99\nHUDScale=116\nMarginX=-1\n";
        const auto config = ReadSettingsFile(file);
        Require(ValidateSettings(config) == SettingsError::none, "repair all malformed values and collisions");
        Require(config.bind == 65 && config.reset == 40 && config.interval == 0.5, "retain valid input preferences");
        Require(config.maximum == 8 && config.rate == 2.75 && config.hudScale == 116, "retain unrelated scale and display preferences");
        std::ofstream(file) << "[Input]\nBindKey=64\n[Display]\nAllowUnequippedHUD=true\n";
        const auto collision = ReadSettingsFile(file);
        Require(collision.bind == 64 && !collision.allowUnequippedHUD, "repair implicit F6 collision without losing the explicit binding");
        std::ofstream(file) << "[Input]\nBindKey=64\nToggleKey=65\n[Display]\nAllowUnequippedHUD=true\n";
        Require(ReadSettingsFile(file).allowUnequippedHUD, "accept text true when the effective toggle does not collide");
    });
    test("runtime paths, migration priority and Restore Defaults keep templates read-only", [] {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto root = std::filesystem::current_path() / ("ScalerPhone-paths-" + std::to_string(nonce));
        struct Cleanup
        {
            std::filesystem::path root;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(root, error); }
        } cleanup{root};
        const auto paths = MakeSettingsPaths(root / "Game", root / "Mod/SKSE/Plugins", root / "Documents/ScalerPhone.ini");
        Require(paths.user == root / "Game/Data/SKSE/Plugins/ScalerPhone/ScalerPhone.ini", "user file belongs to the virtual Data tree");
        Require(paths.legacy[0] == root / "Game/Data/SKSE/Plugins/ScalerPhone.ini"
            && paths.legacy[1] == root / "Mod/SKSE/Plugins/ScalerPhone.ini", "both legacy plugin locations are checked");
        Require(paths.defaults[0] == root / "Game/Data/ScalerPhone.defaults.ini"
            && paths.defaults[1] == root / "Mod/ScalerPhone.defaults.ini", "templates belong to Data or the mod root");
        for (const auto& path : paths.legacy) std::filesystem::create_directories(path.parent_path());
        std::ofstream(paths.defaults[0]) << "[Display]\nHUDScale=115\n[Scale]\nForceNativeSetScale=0\n";
        std::ofstream(paths.defaults[1]) << "[Display]\nHUDScale=110\n";
        std::ofstream(paths.legacy[0]) << "[Display]\nHUDScale=130\n[Scale]\nMinimum=nan\nMaximum=7\n";
        std::ofstream(paths.legacy[1]) << "[Display]\nHUDScale=140\n";
        std::ofstream(paths.legacy[2]) << "[Display]\nHUDScale=150\n[Target]\nRef=00000014\n";
        const auto bytes = [](const auto& file) {
            std::ifstream stream(file, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>{stream}, {});
        };
        const auto originalTemplate = bytes(paths.defaults[0]);
        const auto originalLegacy = bytes(paths.legacy[0]);
        auto config = ReadOrCreateSettings(paths);
        Require(config.hudScale == 130 && config.minimum == 0.10 && config.maximum == 7
            && ReadSettingsFile(paths.user) == config, "validate and migrate the old virtual INI");
        Require(bytes(paths.legacy[0]) == originalLegacy, "migration keeps the old user INI intact");
        std::filesystem::remove(paths.legacy[0]);
        Require(ReadOrCreateSettings(paths) == config, "new user INI wins over every fallback");
        std::filesystem::remove(paths.user);
        Require(ReadOrCreateSettings(paths).hudScale == 140, "migrate DLL-adjacent physical legacy");
        std::filesystem::remove(paths.user);
        std::filesystem::remove(paths.legacy[1]);
        Require(ReadOrCreateSettings(paths).hudScale == 150 && bytes(paths.user).find("[Target]") == std::string::npos,
            "migrate global Documents options only");
        std::filesystem::remove(paths.user);
        std::filesystem::remove(paths.legacy[2]);
        Require(ReadOrCreateSettings(paths).hudScale == 115, "use the root template after legacy sources");

        for (const bool autoSave : {true, false}) {
            config.autoSave = autoSave;
            config.forceNative = true;
            Require(SaveSettingsFile(paths.user, config), "save current user settings");
            SettingsDraftStore store(config);
            Require(store.RequestDefaults() && !store.RequestDefaults(), "queue one fresh read of the default template");
            store.RequestSave(SettingsAction::saveOnClose);
            const auto actions = store.TakePending();
            Require(actions.size() == 2 && std::get<SettingsAction>(actions[0]) == SettingsAction::restoreDefaults,
                "restore is ordered before a rapid close");
            Require(store.ApplyDefaults(ReadDefaultSettings(paths), true).error == SettingsError::none
                && store.Draft().hudScale == 115 && store.Draft().autoSave == autoSave && store.Draft().forceNative
                && store.Dirty() && ReadSettingsFile(paths.user) == config, "apply the template without writing and keep mode and backend");
            const auto restore = store.Draft();
            Require(!store.HasPending(), "defaults apply in the restore command, ahead of the queued close");
            Require(store.ShouldSave(restore, std::get<SettingsAction>(actions[1])) == autoSave, "restore observes auto-save on close");
            const auto save = autoSave ? SettingsAction::saveOnClose : SettingsAction::saveManually;
            Require(store.ShouldSave(restore, save)
                && store.CompleteSave(restore, SaveSettingsFile(paths.user, restore)) == MenuResult::saved && !store.Dirty(),
                "persist restored settings using the appropriate save action");
            Require(ReadSettingsFile(paths.user) == restore, "restored settings are in the user INI");
        }
        Require(!SaveSettingsFile(paths.defaults[0], config) && bytes(paths.defaults[0]) == originalTemplate,
            "template bytes are unchanged by migration, restore and a direct save attempt");
        std::filesystem::remove(paths.user);
        std::filesystem::remove(paths.defaults[0]);
        Require(ReadOrCreateSettings(paths).hudScale == 110, "use DLL-relative root fallback");
        std::filesystem::remove(paths.user);
        std::ofstream(paths.defaults[1]) << "[Display]\nHUDScale=123\n[Scale]\nMaximum=inf\n";
        Require(ReadDefaultSettings(paths) == Settings{} && ReadOrCreateSettings(paths) == Settings{},
            "invalid template falls back to built-in defaults as a unit");
        std::filesystem::remove(paths.user);
        std::filesystem::remove(paths.defaults[1]);
        Require(ReadOrCreateSettings(paths) == Settings{}, "missing template uses built-in defaults");
    });

    if (const auto* virtualData = _wgetenv(L"SCALERPHONE_TEST_VIRTUAL_DATA")) {
        test("isolated USVFS initializes and reopens the user INI through virtual Data", [=] {
            static const int addressInModule = 0;
            const auto paths = ResolveSettingsPaths(&addressInModule, {});
            Require(paths.user == std::filesystem::path(virtualData) / "SKSE/Plugins/ScalerPhone/ScalerPhone.ini",
                "executable directory determines virtual Data even when the working directory differs");
            auto config = ReadOrCreateSettings(paths);
            if (_wgetenv(L"SCALERPHONE_TEST_REOPEN_INI")) {
                Require(config.hudScale == 117 && config.bind == 65 && !config.onlyFemaleGrowth && config.rate == 2.75 && config.timeFormat == TimeFormat::twentyFourHour, "a fresh process reads the persisted user INI");
            } else {
                Require(config.hudScale == (_wgetenv(L"SCALERPHONE_TEST_EMPTY_INI") ? 100 : 112) && ReadSettingsFile(paths.user) == config, "startup reads the virtual template and creates a user INI");
                config.hudScale = 117; config.bind = 65; config.onlyFemaleGrowth = false; config.rate = 2.75; config.timeFormat = TimeFormat::twentyFourHour;
                Require(SaveSettingsFile(paths.user, config), "update the user INI through virtual Data");
                Require(ReadSettingsFile(paths.user) == config, "updated values are visible through USVFS");
                const auto reader = CreateFileW(paths.user.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                Require(reader != INVALID_HANDLE_VALUE, "lock the virtual INI against replacement");
                auto changed = config;
                changed.hudScale = 118;
                const bool refused = !SaveSettingsFile(paths.user, changed);
                CloseHandle(reader);
                Require(refused && ReadSettingsFile(paths.user) == config, "rename failure preserves previous Overwrite settings");
            }
        });
    }

#endif

    test("10,000 target changes still save a single versioned 8-byte identity", [] {
        BindingRecord target;
        for (FormID id = 1; id <= 10000; ++id) {
            target = { id, 0x7 };
        }
        BindingStream stream;
        Require(SaveBinding(stream, target) && stream.records.size() == 1, "one record");
        Require(stream.records[0].type == bindingTag && stream.records[0].version == bindingVersion
                && stream.records[0].size == 8, "fixed format");
        const auto loaded = LoadBinding(stream).target;
        Require(loaded.reference == 10000u + 0x01000000 && loaded.base == 0x01000007, "remap both identities");
        BindingStream other;
        Require(SaveBinding(other, {}) && other.records.empty() && !LoadBinding(other).target, "old save or no binding is empty");
        Require(SaveBinding(other, { 0x14, 0x8 }), "second save");
        Require(LoadBinding(other).target.reference == 0x01000014, "the second save only contains its binding");
    });

    test("co-save binding reader rejects malformed, duplicated and unresolved records", [] {
        BindingStream original;
        Require(SaveBinding(original, {0x1234, 0x5678})
            && original.WriteRecord(originalTag, bindingVersion, OriginalRecord{3, 4, 5, 96})
            && SaveGrant(original, GrantState{PowerState::complete}), "store TARG, ORIG and GRNT");
        const auto check = [](BindingStream& stream, const char* reason) {
            const auto loaded = LoadBinding(stream);
            Require(!loaded.target, reason);
            Require(loaded.originals.contains(0x01000003) && loaded.grant.powerState == PowerState::complete,
                "malformed TARG cannot invalidate ORIG or GRNT");
        };
        auto stream = original;
        stream.records[0].version++;
        check(stream, "unknown version");
        stream = original;
        stream.records[0].size--;
        check(stream, "wrong record size");
        stream = original;
        stream.records[0].shortRead = true;
        check(stream, "short read");
        stream = original;
        stream.records[0].value.reference = 0;
        check(stream, "empty ID");
        stream = original;
        stream.missing = 0x1234;
        check(stream, "missing reference plugin");
        stream = original;
        stream.missing = 0x5678;
        check(stream, "missing actor base plugin");
        stream = original;
        stream.records.push_back(stream.records.front());
        check(stream, "duplicate target record");
        stream = original;
        stream.records.insert(stream.records.begin(), { 0x9999, 0, 0, {} });
        Require(LoadBinding(stream).target.reference == 0x01001234, "skip unrelated record");
    });

    test("HUD requires a fresh rendered frame and expires without acknowledgements", [] {
        HudAck hud;
        using namespace std::chrono_literals;
        const auto now = HudAck::Clock::time_point{};
        hud.Begin(now);
        const auto first = hud.Next();
        hud.Observe(first + 1, now);
        Require(!hud.Ready(now), "unsent sequence accepted");
        hud.Observe(first, now);
        Require(hud.Ready(now), "render acknowledgement rejected");
        hud.Observe(first, now + 1500ms);
        Require(!hud.Ready(now + 2s) && hud.Expired(now + 2s), "duplicate acknowledgement extended timeout");
        hud.Close();
        hud.Begin(now + 3s);
        const auto second = hud.Next();
        hud.Observe(first, now + 3s);
        Require(!hud.Ready(now + 3s), "old session acknowledgement accepted");
        hud.Observe(second, now + 3s);
        Require(hud.Ready(now + 3s), "new session must accept its own acknowledgement");
        hud.Close();
        Require(!hud.Ready(now + 3s), "closed HUD left controls active");
    });

    test("toggle fires on a fresh press and ignores holds across focus changes", [] {
        PressEdge edge;
        Require(!edge.Update(false, false) && !edge.Update(true, true), "held on focus must not toggle");
        Require(!edge.Update(true, false) && edge.Update(true, true), "fresh press toggles");
        Require(!edge.Update(true, true) && !edge.Update(false, true) && !edge.Update(true, true), "no repeat on hold or refocus");
        Require(!edge.Update(true, false) && edge.Update(true, true), "release rearms toggle");
    });

    test("startup uses the standard SKSE log directory without an environment override", [] {
        const auto existing = std::filesystem::current_path();
        const auto standard = existing / "default-skse-logs";
        Require(SelectStartupLogDirectory({}, standard) == standard, "ordinary MO2 launch must use the standard log directory");
        Require(SelectStartupLogDirectory(".", standard) == standard, "relative override must fall back");
        Require(SelectStartupLogDirectory(existing, standard) == existing, "existing absolute override must win");
        Require(SelectStartupLogDirectory({}, {}).empty(), "absence of all paths uses debugger logging");
    });

    test("step cycling yields 0.01, 0.1 and 1.0 absolute changes", [] {
        ScaleControl control;
        auto sample = Sample();
        Immediate(control);
        Require(control.Bind(sample, true), "bind");
        Near(control.Step(), 0.10);
        Require(control.CycleStep(-1, true), "cycle left");
        Require(control.Nudge(sample, 1, true), "0.01 step");
        Tick(control, sample, 0.0);
        Require(sample.scale.actual == 201, "2.00 should reach 2.01");
        Require(control.CycleStep(1, true), "cycle right");
        Require(control.Nudge(sample, -1, true), "0.10 step");
        Tick(control, sample);
        Require(sample.scale.actual == 191, "2.01 should reach 1.91");
        Require(control.CycleStep(1, true), "cycle right");
        Require(control.Nudge(sample, 1, true), "1.00 step");
        Tick(control, sample);
        Require(sample.scale.actual == 291, "1.91 should reach 2.91");
        Require(control.CycleStep(1, true), "wrap right");
        Near(control.Step(), 0.01);
        Require(control.CycleStep(-1, true), "wrap left");
        Near(control.Step(), 1.0);
    });

    test("rapid input accumulates against the accepted goal", [] {
        ScaleControl control;
        auto sample = Sample();
        Require(control.Bind(sample, true), "bind");
        Require(control.Nudge(sample, 12, true) && control.Nudge(sample, -3, true), "queue input");
        Near(control.Requested().value(), 2.90);
        Tick(control, sample);
        Require(sample.scale.actual == 202, "first smooth tick should reach 2.02");
        Require(control.Nudge(sample, 1, true), "one more input");
        Near(control.Requested().value(), 3.0);
    });

    test("four linear rates keep their separate absolute time bases", [] {
        const double rates[] = { 0.01, 0.1, 1.0, 10.0 };
        const int frames[] = { 10000, 1000, 100, 10 };
        for (int index = 0; index < 4; ++index) {
            ScaleControl control;
            ScaleOptions options;
            options.unitsPerSecond = rates[index];
            Require(control.Configure(options), "rate range");
            auto sample = Sample(100);
            Require(control.Bind(sample, true) && control.Nudge(sample, 20, true), "1.00 to 3.00");
            for (int frame = 0; frame < frames[index] / 2; ++frame) {
                Tick(control, sample);
            }
            Require(sample.scale.actual == 200, "half time must reach 2.00");
            for (int frame = frames[index] / 2; frame < frames[index]; ++frame) {
                Tick(control, sample);
            }
            Require(sample.scale.actual == 300, "full time must reach 3.00");
        }
    });

    test("pause clears queued work and a long frame has no catch-up", [] {
        ScaleControl control;
        auto sample = Sample(100);
        Require(control.Bind(sample, true) && control.Nudge(sample, 20, true), "queue movement");
        Tick(control, sample, 0.12);
        Require(sample.scale.actual == 110, "120 ms frame advances only 0.10");
        Tick(control, sample, 4.0);
        Require(sample.scale.actual == 120, "large elapsed value cannot cause catch-up");
        Require(!control.Advance(sample, 0.02, false), "closed gate must not write");
        Require(!control.Advance(sample, 0.02, true), "stale command replayed");
        Require(control.Target() == sample.actor.id && !control.Requested(), "cancel should retain only the binding");
        Require(!control.CycleStep(1, false) && !control.Reset(sample, false), "closed controls changed state");
        Near(control.Step(), 0.1);
    });

    test("mode switch can finish an already accepted goal immediately", [] {
        ScaleControl control;
        auto sample = Sample(100);
        Require(control.Bind(sample, true) && control.Nudge(sample, 10, true), "queue movement");
        Tick(control, sample);
        Immediate(control);
        Tick(control, sample, 0.0);
        Require(sample.scale.actual == 200, "switch should apply accepted goal");
    });

    test("instant writes the complete current goal at zero elapsed time and without a scale rate", [] {
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        options.unitsPerSecond = 0.0;
        ScaleControl native;
        auto sample = Sample(100);
        Require(native.Configure(options) && native.Bind(sample, true) && native.Nudge(sample, 40, true), "accept native goal");
        Require(native.Advance(sample, 0.0, true) == 500, "native write skips the timed trajectory");
        GtsMotion gts;
        GtsScaleSample gtsSample{1.0F, 1.0F, 10.0F, 1.0F, 1.0F, {}};
        Require(gts.Configure(options, {}) && gts.Nudge(gtsSample, 40, 0.1, true), "accept GTS goal");
        Require(gts.Advance(gtsSample, 0.0, true) == 5.0F, "GTS target write skips the timed trajectory");
        options.mode = ScaleMode::delayed;
        Require(!native.Configure(options) && !gts.Configure(options, {}), "delayed smooth mode requires a valid rate");
    });

    test("direction reversal cannot quantize to a step in the old direction", [] {
        ScaleControl control;
        auto sample = Sample(100);
        Require(control.Bind(sample, true) && control.Nudge(sample, 1, true), "queue growth");
        Tick(control, sample, 0.008);
        Require(sample.scale.actual == 100, "sub-quantum progress should wait");
        Require(control.Nudge(sample, -3, true), "reverse");
        Tick(control, sample, 0.001);
        Require(sample.scale.actual == 100, "reverse must not cause growth");
        Tick(control, sample, 0.03);
        Require(sample.scale.actual < 100, "shrink did not resume");
    });

    test("natural reset uses authored scale and 1.00 reset uses overall coordinates", [] {
        ScaleControl control;
        auto sample = Sample(370, 1.08);
        sample.scale.baseline = {NaturalSource::authored, 120};
        Immediate(control);
        Require(control.Bind(sample, true) && control.Reset(sample, true), "natural reset");
        Near(control.Requested().value(), 1.296);
        Tick(control, sample);
        Require(sample.scale.actual == 120, "restore authored 1.20");
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        options.reset = ResetMode::overallOne;
        Require(control.Configure(options) && control.Reset(sample, true), "1.00 reset");
        Near(control.Requested().value(), 1.0);
        Tick(control, sample);
        Require(sample.scale.actual == 93, "closest native value for overall 1.00 is reference 0.93");
    });

    test("session baseline restores a non-unit native actor and independent of growth permission", [] {
        ScaleControl control;
        Immediate(control);
        auto sample = Sample(65, 1.08);
        sample.actor.id = 0x12345;
        sample.scale.baseline = {NaturalSource::savedAuthored, 90};
        Require(control.Bind(sample, true) && control.Reset(sample, true), "restore captured reference");
        Tick(control, sample);
        Require(sample.scale.actual == 90, "restore natural reference rather than overall 1.00");
        Near(sample.scale.actual * sample.scale.overallPerReference / 100.0, 0.972);
        sample.scale.actual = 65;
        sample.actor.human = false;
        sample.actor.sex = Sex::male;
        Require(control.Reset(sample, true) && control.Resume(sample, true), "creature can resume its natural reset");
        Tick(control, sample);
        Require(sample.scale.actual == 90 && !control.Nudge(sample, 1, true), "only reset may grow");
    });

    test("unknown authored scale is not replaced with the current or unit value", [] {
        ScaleControl control;
        auto sample = Sample(280, 1.08);
        sample.scale.baseline = {};
        Require(control.Bind(sample, true), "unknown original should still allow binding");
        Require(!control.Reset(sample, true), "natural reset without evidence");
        Require(!control.Advance(sample, 0.02, true), "rejected reset should not write");
    });

    test("placed ACHR readiness keeps external SetScale out of natural reset on both backends", [] {
        constexpr FormID diskID = 0x101;
        const std::optional<PlacedScaleIndex> ready{PlacedScaleIndex{{diskID, 96}}};
        const std::optional<PlacedScaleIndex> failed;
        const std::optional<PlacedScaleIndex> missing{PlacedScaleIndex{}};
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        const auto check = [&](const std::optional<PlacedScaleIndex>* file, ReferenceScale live, NaturalSource expected) {
            auto sample = Sample(live, 1.25);
            sample.scale.baseline = SelectNaturalBaseline(sample.actor.id, {}, true, [&] {
                return IndexedBaseline(file, diskID);
            });
            Require(sample.scale.baseline.source == expected, "baseline origin follows the ACHR cache state");
            const bool trusted = expected == NaturalSource::authored;
            const auto actual = static_cast<float>(sample.scale.overallPerReference * live / 100);
            const GtsScaleSample gts{actual, actual, 4.0F, 1.25F, live / 100.0F, sample.scale.baseline};
            ScaleControl native;
            GtsMotion motion;
            Require(native.Configure(options) && native.Bind(sample, true) && motion.Configure(options, {}),
                "bind the same placed actor for either backend");
            Require(native.Reset(sample, true) == trusted && motion.Reset(gts) == trusted,
                "only a verified ACHR reference enables the natural reset");
            if (trusted) {
                Require(native.Advance(sample, 0, true) == 96 && native.AllowsPendingWrite(sample, 96)
                    && native.Confirm(96), "native restores the authored raw reference");
                GtsSetterFixture setter(gts.cap, gts.CurrentNatural(), gts.personalLimit, gts.target);
                const auto result = ApplyGtsReset(gts, motion, 0, [&] { return std::optional(gts); },
                    [&](float command) { return setter.Submit(command); });
                Require(result.target && motion.Confirm(*result.target), "GTS confirms the authored reset");
                Near(setter.ReadTarget(), 1.20);
            } else {
                Require(!native.IsMoving() && !motion.IsMoving() && !gts.NaturalResetScale(),
                    "a failed natural reset queues no writes");
                auto explicitOptions = options;
                explicitOptions.reset = ResetMode::overallOne;
                Require(native.Configure(explicitOptions) && native.Reset(sample, true)
                    && native.Advance(sample, 0, true) == 80 && native.Confirm(80), "native still resets to 1x");
                Require(motion.Configure(explicitOptions, {}) && motion.Reset(gts), "GTS still queues 1x");
                GtsSetterFixture setter(gts.cap, gts.CurrentNatural(), gts.personalLimit, gts.target);
                const auto result = ApplyGtsReset(gts, motion, 0, [&] { return std::optional(gts); },
                    [&](float command) { return setter.Submit(command); });
                Require(result.target && motion.Confirm(*result.target), "GTS confirms 1x despite unavailable index");
                Near(setter.ReadTarget(), 1.0);
            }
        };
        check(nullptr, 100, NaturalSource::indexPending);
        check(nullptr, 160, NaturalSource::indexPending); // SetScale while the worker is still running.
        check(&failed, 160, NaturalSource::unknown);
        check(&missing, 160, NaturalSource::unknown);
        check(&ready, 160, NaturalSource::authored);
        check(&ready, 180, NaturalSource::authored); // SetScale after the authored value became available.
    });

    test("Native to GTS switch resolves dynamic baseline only from identity-matched ORIG", [] {
        constexpr OriginalRecord original{0xFF00218C, 0x456, 0x789, 90};
        OriginalTable saved;
        UpdateOriginal(saved, original, 150);
        UpdateOriginal(saved, original, 90);
        BindingStream stream;
        Require(SaveOriginals(stream, saved), "returning to the original scale retains a dynamic actor's only baseline");
        const auto restored = LoadBinding(stream);
        Require(restored.originals.contains(original.reference), "dynamic ORIG survives co-save");
        constexpr FormID base = original.base + 0x01000000;
        constexpr FormID race = original.race + 0x01000000;
        Require(!SavedBaseline(restored.originals, original.reference, base + 1, race).TrustedReference(),
            "a recycled reference with a different base cannot inherit the original");
        Require(!SavedBaseline(restored.originals, original.reference, base, race + 1).TrustedReference(),
            "a different race cannot inherit the original");

        const auto readPlaced = []() -> NaturalBaseline {
            throw std::runtime_error("dynamic references do not have an ACHR on disk");
        };
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        for (const bool trusted : {false, true}) {
            auto sample = Sample(150, 1.25);
            sample.actor.id = original.reference;
            const auto savedBaseline = SavedBaseline(restored.originals, sample.actor.id, base, trusted ? race : race + 1);
            sample.scale.baseline = SelectNaturalBaseline(sample.actor.id, savedBaseline, true, readPlaced);
            Require(sample.scale.baseline.source == (trusted ? NaturalSource::savedAuthored : NaturalSource::dynamicWithoutBaseline),
                "distinguish saved and unresolved dynamic baselines");
            ScaleControl native;
            Require(ChooseBackend(GtsAvailability::compatible, true, true, true).backend == ScaleBackend::native
                && native.Configure(options) && native.Bind(sample, true), "bind the summon on forced Native");
            Require(native.Reset(sample, true) == trusted, "only the verified summon can reset naturally on Native");
            if (trusted) {
                Require(native.Advance(sample, 0, true) == 90 && native.Confirm(90), "Native restores saved raw baseline");
            }
            native.CancelMotion();
            sample.scale.actual = 165; // An external SetScale occurs before GTS takes over.
            Require(ChooseBackend(GtsAvailability::compatible, false, true, true).backend == ScaleBackend::gts,
                "switch the same actor to GTS");
            const GtsScaleSample gts{2.0625F, 2.0625F, 4.0F, 1.25F, sample.scale.actual / 100.0F, sample.scale.baseline};
            GtsMotion motion;
            Require(motion.Configure(options, {}) && motion.Reset(gts) == trusted,
                "the backend switch preserves provenance, even after SetScale");
            if (!trusted) {
                auto explicitOptions = options;
                explicitOptions.reset = ResetMode::overallOne;
                Require(native.Configure(explicitOptions) && native.Reset(sample, true)
                    && native.Advance(sample, 0, true) == 80 && native.Confirm(80), "Native 1x needs no dynamic ORIG");
                Require(motion.Configure(explicitOptions, {}) && motion.Reset(gts), "GTS 1x needs no dynamic ORIG");
            }
            GtsSetterFixture setter(gts.cap, gts.CurrentNatural(), gts.personalLimit, gts.target);
            const auto result = ApplyGtsReset(gts, motion, 0, [&] { return std::optional(gts); },
                [&](float command) { return setter.Submit(command); });
            Require(result.target && motion.Confirm(*result.target), "confirm the actual GTS target");
            Near(setter.ReadTarget(), trusted ? 1.125 : 1.0);
        }
    });

    test("Native natural reset rechecks baseline before resume, advance and write", [] {
        ScaleControl native;
        auto sample = Sample();
        auto pending = sample;
        pending.scale.baseline = {NaturalSource::indexPending, {}};
        Require(native.Bind(sample, true) && native.Reset(sample, true), "queue trusted natural reset");
        Require(!native.Resume(pending, true) && !native.IsMoving(), "deferred motion cannot resume without baseline");
        Require(native.Reset(sample, true), "queue again");
        Require(!native.Advance(pending, .1, true) && !native.IsMoving(), "smooth motion cannot advance without baseline");
        Require(native.Reset(sample, true), "queue another trusted reset for final write");
        const auto command = native.Advance(sample, .1, true);
        Require(command && native.AllowsPendingWrite(sample, *command)
            && !native.AllowsPendingWrite(pending, *command), "Native final write requires the planned baseline");
        auto changed = sample;
        changed.scale.baseline = {NaturalSource::authored, 110};
        Require(!native.AllowsPendingWrite(changed, *command), "a different trusted baseline also invalidates the write");
    });

    test("native resolution and user interval jointly cap write commands", [] {
        ScaleControl control;
        auto sample = Sample(200, 1.08);
        ScaleOptions range;
        range.maximum = 10;
        range.minimum = 0;
        range.mode = ScaleMode::immediate;
        Require(control.Configure(range), "configure a phone cap below the native ceiling");
        Require(control.Bind(sample, true) && control.Nudge(sample, 2000, true), "reach maximum");
        Tick(control, sample);
        Require(sample.scale.actual == 925, "9.99 is highest representable value below overall 10.00");
        Require(control.Nudge(sample, -2000, true), "reach minimum");
        Tick(control, sample);
        Require(sample.scale.actual == 1, "native minimum is reference 0.01");
        ScaleOptions invalid;
        invalid.unitsPerSecond = std::numeric_limits<double>::infinity();
        Require(!control.Configure(invalid), "invalid rate accepted");
        invalid.unitsPerSecond = 1.0;
        invalid.minimum = -1.0;
        Require(!control.Configure(invalid), "invalid bounds accepted");
    });

    test("static, dead or out-of-scene target cannot replace a valid reference", [] {
        ScaleControl control;
        auto first = Sample();
        Require(control.Bind(first, true), "bind female NPC");
        auto other = first;
        other.actor.id = 0x14;
        other.actor.alive = false;
        Require(!control.Bind(other, true), "dead actor binding");
        other.actor.alive = true;
        other.actor.isActor = false;
        Require(!control.Bind(other, true), "static object binding");
        other.actor.isActor = true;
        Require(!control.Bind(other, false), "closed gate binding");
        other.actor.scene.id = 0x124;
        Require(!control.Bind(other, true), "separate interior cell");
        other.actor.scene.id = first.actor.scene.id;
        other.actor.scene.interior = false;
        Require(!control.Bind(other, true), "interior and worldspace IDs must not alias");
        Require(control.Target() == first.actor.id, "failed bindings changed selected reference");
    });

    test("outdoor eligibility persists until the target unloads", [] {
        ScaleControl control;
        auto sample = Sample();
        sample.playerScene = { 0x52, false, true };
        sample.actor.scene = { 0x52, false, true };
        Require(control.Bind(sample, true) && control.Nudge(sample, 6, true), "same exterior worldspace");
        sample.actor.scene.loaded = false;
        Require(!control.Advance(sample, 0.02, true), "unload should stop writing");
        sample.actor.scene.loaded = true;
        Require(!control.Advance(sample, 0.02, true), "unload should not queue inputs");
        Require(control.Nudge(sample, 1, true), "same bound actor should resume on explicit input");
    });

    test("growth permission applies to humanoids and non-humanoid creatures", [] {
        Require(Settings{}.onlyFemaleGrowth && Settings{}.Scale().onlyFemaleGrowth && ScaleOptions{}.onlyFemaleGrowth,
            "default settings restrict growth to female actors");
        for (const bool onlyFemale : {true, false}) {
            ScaleControl control;
            ScaleOptions options;
            options.mode = ScaleMode::immediate;
            options.onlyFemaleGrowth = onlyFemale;
            Require(control.Configure(options), "growth permission setup");
            for (const bool humanoid : {true, false}) {
                for (const auto sex : {Sex::female, Sex::male, Sex::unknown}) {
                    auto sample = Sample();
                    sample.actor.human = humanoid;
                    sample.actor.humanoidSkeleton = humanoid;
                    sample.actor.sex = sex;
                    const bool canGrow = !onlyFemale || sex == Sex::female;
                    Require(control.Bind(sample, true), "eligible actor can bind");
                    Require(control.CanGrow(sample.actor) == canGrow && control.Nudge(sample, 1, true) == canGrow,
                        "regular growth depends on the setting and sex for either skeleton");
                    Tick(control, sample);
                    Require(sample.scale.actual == (canGrow ? 210 : 200), "native growth obeys permission");
                    Require(control.Nudge(sample, -1, true), "eligible actor can shrink");
                    Tick(control, sample);
                    Require(sample.scale.actual == (canGrow ? 200 : 190), "native shrink remains available");
                }
            }
        }
    });

    test("revoking global growth cancels existing growth without losing binding", [] {
        ScaleControl control;
        auto sample = Sample();
        sample.actor.human = false;
        sample.actor.sex = Sex::unknown;
        sample.actor.humanoidSkeleton = false;
        ScaleOptions options;
        options.onlyFemaleGrowth = false;
        Require(control.Configure(options) && control.Bind(sample, true) && control.Nudge(sample, 6, true),
                "enable creature growth");
        Tick(control, sample);
        Require(sample.scale.actual == 202, "allowed creature did not grow");
        Require(control.Configure(ScaleOptions{}), "disable global growth");
        Require(!control.Advance(sample, 0.02, true) && !control.Nudge(sample, 1, true), "pending growth should be canceled");
        Require(control.Nudge(sample, -1, true), "shrink should remain available");
        Require(control.Target() == sample.actor.id, "binding should persist");
    });

    test("native reset bypasses growth permission and keeps range checks", [] {
        ScaleControl control;
        auto sample = Sample(50);
        sample.actor.human = false;
        sample.actor.sex = Sex::male;
        Require(control.Bind(sample, true), "bind creature");
        Require(control.Reset(sample, true), "natural reset may grow");
        ScaleOptions options;
        options.minimum = 0.6;
        options.reset = ResetMode::overallOne;
        Require(control.Configure(options), "raised lower bound");
        Require(control.Reset(sample, true), "forced 1.00 may grow");
        Require(control.Advance(sample, 0.1, true).value_or(0) > 50, "smooth reset may write growth");
        Require(control.AllowsPendingGrowth(sample.actor), "native backend may commit the pending reset write");
        control.CancelMotion();
        Require(!control.AllowsPendingGrowth(sample.actor), "cancel clears the native write exception");
        options.maximum = 0.95;
        Require(control.Configure(options) && control.Reset(sample, true), "phone cap does not reject 1.00");
        control.CancelMotion();
        Require(!control.Nudge(sample, -1, true), "clamping shrink must never create growth");
        sample.scale.actual = 120;
        options.maximum = 10.0;
        Require(control.Configure(options) && control.Reset(sample, true), "reset that shrinks should pass");
    });

    test("failed readback and external scale changes stop motion", [] {
        ScaleControl control;
        auto sample = Sample(100);
        Require(control.Bind(sample, true) && control.Nudge(sample, 8, true), "queue");
        Require(control.Advance(sample, 0.02, true).value() == 102, "expected command");
        Require(!control.Confirm(100) && !control.Advance(sample, 0.02, true), "failed write repeated");
        Require(control.Nudge(sample, 8, true), "reissue explicitly");
        Tick(control, sample);
        sample.scale.actual = 107;
        Require(!control.Advance(sample, 0.02, true), "external state should stop pending trajectory");
    });

    test("a valid talk target wins without reading console or holder", [] {
        ScaleControl control;
        auto talk = Sample();
        const auto unexpected = []() -> bool { throw std::runtime_error("lower-priority candidate was read"); };
        Require(BindPreferredTarget(true, [&] { return control.Bind(talk, true); }, unexpected, unexpected), "talk bind");
        Require(control.Target() == talk.actor.id, "talk target must win");
    });

    test("invalid candidates fall through to console and then to the phone holder", [] {
        ScaleControl control;
        auto talk = Sample();
        auto console = Sample();
        auto holder = Sample();
        talk.actor.scene.loaded = false;
        console.actor.id = 0x200;
        holder.actor.id = 0x14;
        const auto bind = [&] {
            return BindPreferredTarget(true, [&] { return control.Bind(talk, true); },
                                       [&] { return control.Bind(console, true); }, [&] { return control.Bind(holder, true); });
        };
        Require(bind() && control.Target() == console.actor.id, "valid console target must precede holder");
        console.actor.isActor = false;
        Require(bind() && control.Target() == holder.actor.id, "console object must fall through to holder");
        console.actor.isActor = true;
        console.actor.alive = false;
        Require(bind() && control.Target() == holder.actor.id, "dead console target must fall through to holder");
        holder.actor.scene.loaded = false;
        Require(!bind() && control.Target() == holder.actor.id, "all invalid must preserve previous binding");
    });

    test("a closed phone never reads or binds any candidate", [] {
        ScaleControl control;
        auto actor = Sample();
        Require(control.Bind(actor, true), "precondition");
        const auto unexpected = []() -> bool { throw std::runtime_error("closed phone read a candidate"); };
        Require(!BindPreferredTarget(false, unexpected, unexpected, unexpected) && control.Target() == actor.actor.id,
                "closed phone must preserve binding");
    });

    test("GTS DIY setter guard follows the personal limit in both coordinates", [] {
        const GtsScaleSample sample{ 1.5F, 1.5F, 1.6F, 0.8F, 1.0F, {} };
        const auto limit = GtsEffectiveLimit(sample, {});
        Require(limit && *limit < 1.281F && *limit > 1.279F, "relative limit must cap overall requests");
        Require(!GtsWriteAllowed(sample, 1.4F, 0.01, {}, false), "1.4 would hit the 1.6 clamp and grow");
        Require(GtsWriteAllowed(sample, 1.2F, 0.01, {}, false), "safe shrink below both ceilings");
        auto other = sample;
        other.personalLimit = 20.0F;
        Require(GtsWriteAllowed(other, 12.0F, 0.01, {}, true), "GTS must not inherit the native tenfold cap");
        Require(!GtsWriteAllowed(other, 12.0F, 0.01, 10.0, true), "independent user GTS maximum");
    });

    test("GTS overall cap requires the exact 3.5.5.0 metadata and an audited DLL digest", [] {
        constexpr auto diy = "7fa86292cd8f1bbc59bc28c6caa222b6f0456eaac21782048b9e2ccbdf151762";
        constexpr auto diyCn = "da82733401ee068e6659248c70fb1379d1cfc9bfb8fa38330c5a8b3c8300116f";
        Require(GtsCapForBinary(true, diy) == GtsCapSemantics::overall
            && GtsCapForBinary(true, diyCn) == GtsCapSemantics::overall, "both audited binaries use the overall cap");
        for (const auto sha : {std::string_view{}, std::string_view{"unrecognized"}}) {
            const auto cap = GtsCapForBinary(true, sha);
            const GtsScaleSample sample{.5F, .5F, 1, .8F, 1, {}, cap};
            Require(cap == GtsCapSemantics::legacyConservative && !GtsWriteAllowed(sample, .9F, .01, {}, true),
                "an unreadable or unknown DIY binary keeps both legacy ceiling checks");
        }
        Require(GtsCapForBinary(false, diy) == GtsCapSemantics::legacyConservative,
            "a nonmatching version keeps legacy protection");
        const GtsScaleSample belowDenominator{.5F, .5F, 1, .005F, 1, {}, GtsCapSemantics::overall};
        Require(!GtsEffectiveLimit(belowDenominator, {}) && !GtsWriteAllowed(belowDenominator, .6F, .01, {}, true),
            "a 3.5.5.0 denominator clamp makes the normal write/read coordinate invalid");
    });

    test("GTS 3.5.2.5 and 3.5.5.0 growth, caps and 1x reset use independent target readback", [] {
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        for (const auto semantics : {GtsCapSemantics::legacyConservative, GtsCapSemantics::overall}) {
            const bool overall = semantics == GtsCapSemantics::overall;
            for (const auto factor : {.8F, 1.0F, 1.2F}) {
                GtsSetterFixture setter(semantics, factor, 1.0F, .5F);
                // Confirm the two emulated APIs actually disagree at the same input.
                if (factor == .8F) Near(setter.Submit(.9F).target.value_or(0), overall ? .9 : 1.0);
                if (factor == 1.2F) Near(setter.Submit(1.05F).target.value_or(0), overall ? 1.0 : 1.05);
                setter = GtsSetterFixture(semantics, factor, 1.0F, .5F);
                GtsScaleSample sample{.5F, setter.ReadTarget(), 1.0F, factor, 1.0F, {}, semantics};
                GtsMotion motion;
                const auto normalWrite = [&](int count, double step, double expected) {
                    Require(motion.Nudge(sample, count, step, true), "queue growth");
                    const auto command = motion.Advance(sample, 0, true);
                    Require(command && motion.CanWrite(sample, *command, true), "pre-write cap permits the command");
                    const auto result = setter.Submit(*command);
                    Require(result.submitted && result.target && motion.Confirm(*result.target), "confirm setter readback");
                    sample.target = setter.ReadTarget();
                    Near(sample.target, expected);
                    Near(sample.visual, .5);
                };
                const bool protectiveCap = !overall && factor == .8F;
                const auto expectedCap = protectiveCap ? .8 : 1.0;
                Require(motion.Configure(options, {}), "configure growth");
                Near(motion.Limit(sample).value_or(0), expectedCap);
                normalWrite(1, .1, .6);
                normalWrite(1, 1.0, expectedCap);
                Require(!motion.Directions(sample, .1, true).grow && !motion.Nudge(sample, 1, .1, true),
                    "personal ceiling stops a further nudge");
                Require(!GtsWriteAllowed(sample, 1.05F, .01, {}, true), "no backend writes above the overall personal cap");

                auto resetOptions = options;
                resetOptions.reset = ResetMode::overallOne;
                setter = GtsSetterFixture(semantics, factor, 1.0F, .5F);
                sample.target = setter.ReadTarget();
                Require(motion.Configure(resetOptions, .7), "explicit reset configured below 1x phone maximum");
                const bool accepted = motion.Reset(sample);
                Require(accepted != protectiveCap, "1x is accepted only if the backend ceiling permits it");
                const auto result = ApplyGtsReset(sample, motion, 0, [&] { return std::optional(sample); },
                    [&](float command) { return setter.Submit(command); });
                if (protectiveCap) {
                    Require(!result.submitted, "legacy factor .8 blocks the 1x clamp branch");
                    Near(setter.ReadTarget(), .5);
                } else {
                    Require(result.submitted && result.target && motion.Confirm(*result.target), "confirm explicit 1x");
                    Near(setter.ReadTarget(), 1.0);
                }
            }
        }
    });

    test("GTS writes the closest safe minimum after a lossy float round trip", [] {
        const auto floor = 0.01F;
        Require((floor / 0.5131F) * 0.5131F < floor, "fixture loses one ULP");
        for (const auto factor : {0.5131F, 0.95F, 0.98F, 1.0F, 1.03F, 1.08F}) {
            GtsMotion motion;
            ScaleOptions options;
            options.minimum = 0;
            options.mode = ScaleMode::immediate;
            Require(motion.Configure(options, 2.0), "valid motion with ceiling above the test sample");
            const GtsScaleSample sample{ 1.0F, 1.0F, 5.0F, factor, 1.0F, {} };
            Require(motion.Nudge(sample, -2, 1.0, false), "clamp and queue the floor");
            const auto goal = motion.Advance(sample, 0.01, false);
            Require(goal && *goal >= floor && *goal <= std::nextafter(floor, 1.0F), "within one ULP of configured minimum");
            Require((*goal / factor) * factor >= floor && motion.CanWrite(sample, *goal, false), "actual setter value respects the floor");
            Require(!motion.CanWrite(sample, std::nextafter(floor, 0.0F), false), "below-floor request remains blocked");
        }
    });

    test("GTS commands distinguish visual, requested and acknowledged target", [] {
        GtsMotion motion;
        ScaleOptions options;
        motion.Configure(options, {});
        GtsScaleSample sample{ 1.0F, 1.0F, 3.0F, 1.08F, 1.0F, {NaturalSource::authored, 96} };
        Require(motion.Nudge(sample, 3, 0.1, true), "queue three detents");
        Near(*motion.Requested(), 1.30);
        Near(*motion.Advance(sample, 0.05, true), 1.05);
        Require(motion.Confirm(1.05F), "confirm the target, not the current visual value");
        sample.target = 1.05F;
        Require(motion.Nudge(sample, 2, 0.1, true), "accumulate against uncompleted goal");
        Near(*motion.Requested(), 1.50);
        sample.personalLimit = 1.1F;
        Require(!motion.Advance(sample, 0.05, true) && !motion.IsMoving(), "tightening bounds discards an unsafe queued goal");
        sample.personalLimit = 3.0F;
        Require(motion.Reset(sample), "trusted natural reset");
        Near(*motion.Requested(), 1.0368);
        motion.Cancel();
        sample.baseline = {};
        sample.currentReference = 1.02F;
        Require(!motion.Reset(sample) && !motion.Requested(), "unlisted actor cannot reset to a live reference");
    });

    test("deferred GTS goal survives drift and reset uses the selected baseline", [] {
        GtsMotion motion;
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        Require(motion.Configure(options, {}), "configure immediate writes");
        GtsScaleSample sample{ 10.25F, 10.25F, 18.0F, 1.08F, 1.0F, {NaturalSource::authored, 96} };
        Require(motion.Nudge(sample, -2, 0.1, true), "begin a wheel gesture");
        sample.target = 10.19F;
        Require(motion.Nudge(sample, -3, 0.1, true, true), "drift cannot change the base of an active gesture");
        Near(*motion.Requested(), 9.75);
        sample.target = 10.17F;
        Require(motion.Resume(sample, true), "rebase only the write origin after the quiet period");
        Near(*motion.Advance(sample, 0.02, true), 9.75);
        Require(motion.Confirm(9.75F), "final goal confirmed");
        sample.target = 9.75F;
        Require(motion.Reset(sample), "natural reset");
        sample.target = 9.67F;
        Require(motion.Resume(sample, true), "natural reset remains pending through drift");
        Near(*motion.Advance(sample, 0.02, true), 1.0368);
        options.reset = ResetMode::overallOne;
        Require(motion.Configure(options, {}) && motion.Reset(sample), "overall reset");
        Near(*motion.Advance(sample, 0.02, true), 1.0);
    });

    test("GTS growing resets retain authorization through resume and final write", [] {
        for (const auto mode : {ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate}) {
            for (const auto reset : {ResetMode::natural, ResetMode::overallOne}) {
                GtsMotion motion;
                ScaleOptions options;
                options.mode = mode;
                options.reset = reset;
                GtsScaleSample sample{0.5F, 0.5F, 2.0F, 1.08F, 1.0F, {NaturalSource::authored, 100}};
                const float goal = reset == ResetMode::natural ? 1.08F : 1.0F;
                Require(motion.Configure(options, {}) && motion.Reset(sample), "reset may grow");
                Require(!motion.Nudge(sample, 1, 0.1, false), "normal growth remains locked during reset");
                Require(motion.Resume(sample, false), "delayed reset may resume");
                while (motion.IsMoving()) {
                    const auto command = motion.Advance(sample, 0.1, false);
                    Require(command && *command > sample.target
                        && motion.CanWrite(sample, *command, motion.IsResetting()), "final authorization and limits");
                    Require(motion.Confirm(*command), "confirm reset write");
                    sample.target = *command;
                }
                Near(sample.target, goal);
                Require(!motion.IsResetting(), "finished reset no longer authorizes growth");
                sample.personalLimit = 0.9F;
                Require(!motion.Reset(sample), "personal cap still blocks reset");
            }
        }
    });

    test("bound player and NPC GTS resets converge through target drift in all modes", [] {
        for (const FormID id : {0x14u, 0xA2C94u}) {
            auto actor = Sample();
            actor.actor.id = id;
            actor.actor.sex = id == 0x14 ? Sex::female : Sex::male;
            Require(ChooseBackend(GtsAvailability::compatible, false, true, true).backend == ScaleBackend::gts,
                    "humanoid routes to GTS");
            ScaleControl control;
            Require(control.Bind(actor, true) && control.Target() == id, "bind reset target");
            for (const auto mode : {ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate}) {
                for (const auto reset : {ResetMode::natural, ResetMode::overallOne}) {
                    GtsMotion motion;
                    ScaleOptions options;
                    options.mode = mode;
                    options.reset = reset;
                    options.unitsPerSecond = .8;
                    GtsScaleSample sample{2.0F, 2.0F, 4.0F, 1.25F, 1.1F, {NaturalSource::authored, 90}};
                    const float goal = reset == ResetMode::natural ? 1.125F : 1.0F;
                    const bool canGrow = control.CanGrow(actor.actor);
                    Require(motion.Configure(options, {}) && motion.Reset(sample), "queue explicit GTS reset");
                    sample.target += .025F;
                    if (mode == ScaleMode::delayed) {
                        using namespace std::chrono_literals;
                        DeferredScale delay;
                        const auto now = std::chrono::steady_clock::time_point{};
                        delay.Adjusted(now);
                        Require(delay.Waiting(now + 349ms, false) && !delay.Waiting(now + 350ms, false),
                                "wait the full quiet period before resume");
                        sample.personalLimit = 3.0F;
                        Require(motion.Resume(sample, canGrow), "resume from fresh delayed sample");
                    }
                    int writes = 0;
                    while (motion.IsMoving() && writes < 30) {
                        Near(motion.Requested().value_or(0.0), goal);
                        const auto result = ApplyGtsReset(sample, motion, .1, [&] { return std::optional(sample); },
                            [](float command) { return GtsWriteResult{command, command, true}; });
                        Require(result.submitted && result.target, "external target drift must not cancel reset");
                        Near(*result.target, mode == ScaleMode::immediate ? goal : std::max<double>(goal, sample.target - .08));
                        Require(motion.Confirm(*result.target), "acknowledge reset step");
                        ++writes;
                        sample.target = *result.target;
                        if (motion.IsMoving()) sample.target += .025F;
                    }
                    Near(sample.target, goal);
                    Require(mode != ScaleMode::immediate || writes == 1, "Instant submits one endpoint write");
                    Require(!motion.IsMoving() && !motion.IsResetting() && !motion.Requested(), "reset fully cleared");
                    Require(!motion.StopOwnedTransition(sample), "completed reset leaves no holdable target");
                    sample.target += .2F;
                    Require(!motion.Advance(sample, .1, canGrow), "later external growth is untouched");
                }
            }
        }
    });

    test("GTS reset uses one bounded pre-write re-read and submits from the freshest target", [] {
        for (const auto mode : {ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate}) {
            GtsMotion motion;
            ScaleOptions options;
            options.mode = mode;
            options.unitsPerSecond = .5;
            const GtsScaleSample before{2.0F, mode == ScaleMode::immediate ? 1.0F : 2.0F, 4.0F, 1.0F, 1.0F,
                {NaturalSource::authored, 100}};
            Require(motion.Configure(options, {}) && motion.Reset(before), "queue GTS reset");
            if (mode == ScaleMode::delayed) Require(motion.Resume(before, false), "resume delayed reset");
            int reads = 0;
            int writes = 0;
            const auto result = ApplyGtsReset(before, motion, .1, [&] {
                auto sample = before;
                sample.target = ++reads == 1 ? 2.2F : 2.3F;
                return std::optional(sample);
            }, [&](float command) {
                ++writes;
                return GtsWriteResult{command, command, true};
            });
            Require(reads == 2 && writes == 1 && result.submitted && result.target, "one retry, one submitted write");
            Near(*result.target, mode == ScaleMode::immediate ? 1.0 : 2.25);
            Require(motion.Confirm(*result.target), "fresh write confirms without suspending the target");
            Require(motion.IsMoving() == (mode != ScaleMode::immediate), "only timed resets need another tick");
        }
    });

    test("GTS reset stops before submission if a pre-write snapshot becomes unsafe", [] {
        const GtsScaleSample before{2.0F, 2.0F, 4.0F, 1.0F, 1.0F, {NaturalSource::authored, 100}};
        for (const auto badRead : {1, 2}) {
            for (const auto failure : {0, 1, 2, 3}) {
                GtsMotion motion;
                Require(motion.Configure({}, {}) && motion.Reset(before), "queue GTS reset");
                int reads = 0;
                const auto result = ApplyGtsReset(before, motion, .1, [&]() -> std::optional<GtsScaleSample> {
                    auto current = before;
                    current.target = 2.2F;
                    if (++reads == badRead) {
                        if (failure == 0) return {}; // Actor or 3D no longer readable.
                        if (failure == 1) current.currentReference = 1.2F;
                        if (failure == 2) current.personalLimit = .9F;
                        if (failure == 3) current.baseline = {NaturalSource::indexPending, {}};
                    }
                    return current;
                }, [](float) -> GtsWriteResult {
                    throw std::runtime_error("unsafe reset must not call the setter");
                });
                Require(reads == badRead && !result.command && !result.submitted && !motion.IsMoving() && !motion.Requested(),
                        "pre-write rejection clears without an unconfirmed write");
            }
        }
    });

    test("unconfirmed GTS reset readback clears the request immediately", [] {
        for (const auto semantics : {GtsCapSemantics::legacyConservative, GtsCapSemantics::overall}) {
            GtsMotion motion;
            const GtsScaleSample sample{.5F, .5F, 1.0F, 1.0F, 1.0F, {NaturalSource::authored, 100}, semantics};
            GtsSetterFixture setter(semantics, 1.0F, .9F, .5F);
            ScaleOptions options;
            options.mode = ScaleMode::immediate;
            Require(motion.Configure(options, {}) && motion.Reset(sample), "queue GTS reset");
            const auto result = ApplyGtsReset(sample, motion, 0, [&] { return std::optional(sample); },
                [&](float command) { return setter.Submit(command); });
            Near(result.target.value_or(0), .9); // The setter saw a cap change after the last sample.
            Require(result.submitted && result.target && !motion.Confirm(*result.target), "mismatched post-write target rejected");
            Require(!motion.IsMoving() && !motion.Requested() && !motion.ResetStalled(), "clear without retrying a failed write");
        }
    });

    test("GTS resets stop after four consecutive ticks without net progress", [] {
        GtsMotion motion;
        GtsScaleSample sample{1.25F, 1.25F, 4.0F, 1.0F, 1.0F, {NaturalSource::authored, 100}};
        Require(motion.Configure({}, {}) && motion.Reset(sample), "queue a reset to 1x");
        const auto first = motion.Advance(sample, .1, true);
        Require(first && motion.Confirm(*first), "write the first step");
        for (int tick = 1; tick <= 4; ++tick) {
            sample.target = tick % 2 == 0 ? 1.25F : .75F;
            const auto step = motion.Advance(sample, .1, true);
            if (tick < 4) {
                Require(step && motion.Confirm(*step), "allow a bounded period of interference");
            } else {
                Require(!step, "stop writing when the external target keeps oscillating");
            }
        }
        Require(!motion.IsMoving() && !motion.IsResetting() && !motion.Requested() && motion.ResetStalled(),
                "stalled reset cleared and surfaced to runtime");
        sample.target = 2.0F;
        Require(!motion.Advance(sample, .1, true) && !motion.StopOwnedTransition(sample), "external growth proceeds freely");
        Require(motion.Nudge(sample, -1, .2, true), "stagnation does not suspend the actor");
    });

    test("normal GTS Adjust still yields to external target drift", [] {
        GtsMotion motion;
        GtsScaleSample sample{1.0F, 1.0F, 4.0F, 1.0F, 1.0F, {}};
        Require(motion.Configure({}, {}) && motion.Nudge(sample, 1, .5, true), "queue scroll or arrow adjustment");
        const auto first = motion.Advance(sample, .1, true);
        Require(first && motion.Confirm(*first), "first adjustment confirmed");
        sample.target = *first + .005F;
        Require(!motion.Advance(sample, .1, true) && !motion.IsMoving() && !motion.Requested(),
                "target drift above the existing tolerance cancels Adjust");
    });

    test("GTS resets stop on natural coordinate or unsafe bound changes", [] {
        GtsMotion motion;
        const GtsScaleSample original{1.8F, 1.8F, 3.0F, 1.25F, 1.0F, {NaturalSource::authored, 90}};
        Require(motion.Configure({}, {}) && motion.Reset(original), "queue a natural reset");
        auto changed = original;
        changed.currentReference = 1.1F;
        Require(!motion.Advance(changed, .1, true) && !motion.IsMoving(), "new natural coordinate cancels Smooth");
        Require(motion.Reset(original), "queue a fresh reset");
        Require(!motion.Resume(changed, true) && !motion.IsMoving(), "new natural coordinate cancels Delayed resume");
        Require(motion.Reset(original), "queue again at the original coordinate");
        changed = original;
        changed.personalLimit = 1.2F;
        Require(!motion.Advance(changed, .1, true) && !motion.IsMoving(), "an out-of-bounds intermediate step cancels reset");
    });

    test("native reset still restores authored reference on standalone, forced, creature and fallback routes", [] {
        for (const auto status : {BackendStatus::vanilla, BackendStatus::forcedVanilla,
                                 BackendStatus::creatureVanilla, BackendStatus::fallbackVanilla}) {
            const auto availability = status == BackendStatus::vanilla ? GtsAvailability::absent
                : status == BackendStatus::fallbackVanilla ? GtsAvailability::incompatible : GtsAvailability::compatible;
            const auto route = ChooseBackend(availability, status == BackendStatus::forcedVanilla, true,
                                             status != BackendStatus::creatureVanilla);
            Require(route.backend == ScaleBackend::native && route.status == status, "native route selected");
            auto sample = Sample(155, 1.25);
            sample.scale.baseline = {NaturalSource::authored, 90};
            ScaleControl control;
            Immediate(control);
            Require(control.Bind(sample, true) && control.Reset(sample, route.backend == ScaleBackend::native),
                    "native authored reset accepted");
            Tick(control, sample);
            Require(sample.scale.actual == 90 && !control.IsMoving() && !control.Requested(), "native reset confirmed");
        }
    });

    test("both resets bypass phone bounds in all modes and preserve final write authorization", [] {
        for (const auto mode : {ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate}) {
            for (const auto reset : {ResetMode::natural, ResetMode::overallOne}) {
                for (const bool growing : {true, false}) {
                    ScaleOptions options;
                    options.mode = mode;
                    options.reset = reset;
                    options.minimum = growing ? 2.0 : .10;
                    options.maximum = growing ? 0.0 : .40;
                    const auto goal = reset == ResetMode::natural ? 1.125 : 1.0;
                    for (const bool forced : {true, false}) {
                        const auto route = ChooseBackend(forced ? GtsAvailability::compatible : GtsAvailability::absent,
                            forced, true, true);
                        ScaleControl native;
                        auto sample = Sample(growing ? 40 : 120, 1.25);
                        sample.scale.baseline = {NaturalSource::authored, 90};
                        if (forced) sample.scale.personalLimit = 3.0;
                        sample.actor.sex = Sex::male;
                        Require(route.backend == ScaleBackend::native && native.Configure(options) && native.Bind(sample, true),
                            "select native backend and bind the non-female target");
                        Require(native.Reset(sample, true), "native reset ignores phone bounds and growth permission");
                        if (mode == ScaleMode::delayed) Require(native.Resume(sample, true), "deferred native reset keeps intent");
                        for (int tick = 0; tick < 20 && native.IsMoving(); ++tick) {
                            const auto command = native.Advance(sample, .1, true);
                            Require(command && *command >= 1 && *command <= 1000
                                && native.AllowsPendingWrite(sample, *command), "native pre-write authorizes the reset");
                            sample.scale.actual = *command;
                            Require(native.Confirm(*command), "read back native reset");
                        }
                        Near(sample.scale.actual * .0125, goal);
                        Require(!native.IsMoving() && !native.Requested(), "native reset finishes");
                    }
                    GtsMotion motion;
                    const float actual = growing ? .50F : 1.50F;
                    GtsScaleSample sample{actual, actual, 3.0F, 1.25F, 1, {NaturalSource::authored, 90}};
                    Require(motion.Configure(options, options.maximum) && motion.Reset(sample), "GTS accepts reset beyond phone bounds");
                    if (mode == ScaleMode::delayed) Require(motion.Resume(sample, false), "deferred GTS reset keeps intent");
                    for (int tick = 0; tick < 20 && motion.IsMoving(); ++tick) {
                        const auto result = ApplyGtsReset(sample, motion, .1, [&] { return std::optional(sample); },
                            [&](float command) {
                                Require(command > 0 && command <= sample.personalLimit, "GTS reset stays safe");
                                sample.target = command;
                                return GtsWriteResult{command, command, true};
                            });
                        Require(result.submitted && result.target && motion.Confirm(*result.target), "write and confirm GTS reset");
                    }
                    Near(sample.target, goal);
                    Require(!motion.IsMoving() && !motion.Requested(), "GTS reset finishes");
                }
            }
        }
    });

    test("resets reject a hard limit or invalid target even with both phone limits disabled", [] {
        ScaleOptions options;
        options.minimum = options.maximum = 0;
        options.mode = ScaleMode::immediate;
        ScaleControl native;
        auto sample = Sample(100);
        Require(native.Configure(options) && native.Bind(sample, true), "bind native target");
        for (const ReferenceScale bad : {ReferenceScale{0}, ReferenceScale{1001}}) {
            sample.scale.baseline = {NaturalSource::authored, bad};
            Require(!native.Reset(sample, true) && !native.Advance(sample, 0, true), "reject unsafe raw reset");
        }
        options.reset = ResetMode::overallOne;
        sample.scale.overallPerReference = .05;
        Require(native.Configure(options) && !native.Reset(sample, true), "1.00 is outside converted native range");
        sample.scale.overallPerReference = 1.0;
        sample.scale.personalLimit = .95;
        Require(!native.Reset(sample, true), "forced native reset respects personal cap");
        sample.scale.personalLimit.reset();
        sample.actor.scene.loaded = false;
        Require(!native.Reset(sample, true) && !native.Reset(Sample(100), false), "reset requires an eligible writable target");

        GtsMotion motion;
        GtsScaleSample gts{.50F, .50F, .90F, 1, 1, {}};
        Require(motion.Configure(options, {}) && !motion.Reset(gts), "1.00 reset exceeds the GTS personal limit");
        options.reset = ResetMode::natural;
        Require(motion.Configure(options, {}), "configure natural reset");
        gts.personalLimit = 10;
        gts.naturalWithoutReference = .5F;
        for (const ReferenceScale bad : {0, 1}) {
            gts.baseline = {NaturalSource::authored, bad};
            Require(!motion.Reset(gts) && !motion.Advance(gts, 0, false), "natural reset cannot write zero or below hard floor");
        }
    });

    test("only a phone-acknowledged GTS target can be held at the visible scale", [] {
        GtsMotion motion;
        Require(motion.Configure({}, {}), "configure smooth writes");
        GtsScaleSample sample{ 1.0F, 1.2F, 3.0F, 1.0F, 1.0F, {} };
        Require(!motion.StopOwnedTransition(sample), "external transition before any phone write");
        Require(motion.Nudge(sample, 1, 0.5, true), "queue a new goal");
        const auto command = motion.Advance(sample, 0.05, true);
        Require(command && motion.Confirm(*command), "confirm a phone write");
        sample.target = *command;
        Require(motion.StopOwnedTransition(sample) == sample.visual, "freeze only at current visual scale");
        Require(!motion.StopOwnedTransition(sample), "one stop write per acknowledged command");
        const auto next = motion.Advance(sample, 0.05, true);
        Require(next && motion.Confirm(*next), "confirm another phone write");
        sample.target = *next + 0.001F;
        motion.ObserveTarget(sample);
        sample.target = *next;
        Require(!motion.StopOwnedTransition(sample), "observed changes lose ownership even if the target later matches");
    });

    test("delayed GTS: replay the SE hold without charging visual lag to the next step", [] {
        ScaleOptions options;
        options.mode = ScaleMode::delayed;
        GtsMotion motion;
        Require(motion.Configure(options, {}), "configure delayed mode");
        GtsScaleSample sample{ 1.0161195F, 1.0161195F, 1.44F, 1.0F, 1.0F, {} };
        Require(motion.Nudge(sample, 1, 0.10, true) && motion.Resume(sample, true), "first detent");
        for (int i = 0; i < 10 && motion.IsMoving(); ++i) {
            const auto write = motion.Advance(sample, 0.02, true);
            Require(write && motion.Confirm(*write), "acknowledge first trajectory");
            sample.target = *write;
        }
        Near(sample.target, 1.1161195);
        sample.visual = 1.0885555F;
        auto plan = motion;
        Require(plan.StopOwnedTransition(sample) == sample.visual
            && plan.NudgeWithVisualHold(sample, 1, 0.10, true), "plan hold for lagging model");
        Near(plan.Requested().value_or(0), 1.2161195);
    });

    test("delayed GTS reversal subtracts from the acknowledged goal, not the stopped pose", [] {
        GtsMotion motion;
        ScaleOptions options;
        options.mode = ScaleMode::delayed;
        Require(motion.Configure(options, {}), "configure delayed mode");
        GtsScaleSample sample{ 1.5F, 1.5F, 5.0F, 1.0F, 1.0F, {} };
        Require(motion.Nudge(sample, 1, 1.5, true), "command a growth to 3x");
        Require(motion.Resume(sample, true), "resume initial ramp");
        for (int i = 0; i < 100 && motion.IsMoving(); ++i) {
            const auto old = motion.Advance(sample, 0.02, true);
            Require(old && motion.Confirm(*old), "confirm old GTS target");
            sample.target = *old;
        }
        Near(sample.target, 3.0);
        auto planned = motion;
        Require(planned.StopOwnedTransition(sample) == sample.visual
            && planned.NudgeWithVisualHold(sample, -1, 0.1, true), "decrement from the 3x goal");
        Near(*planned.Requested(), 2.9);
        sample.target = sample.visual;
        Require(planned.Nudge(sample, -2, 0.1, true, true), "further detents accumulate");
        Near(*planned.Requested(), 2.7);
        Require(planned.Resume(sample, true), "commit after the quiet period");
        Near(*planned.Advance(sample, 0.02, true), 1.52);
    });

    test("wheel goals and backend confirmations agree across all three modes", [] {
        for (auto mode : { ScaleMode::immediate, ScaleMode::smooth, ScaleMode::delayed }) {
            ScaleOptions options;
            options.mode = mode;
            options.minimum = 0.5;
            options.maximum = 3.0;
            const bool delay = mode == ScaleMode::delayed;
            ScaleControl native;
            GtsMotion gts;
            auto actor = Sample(100);
            GtsScaleSample sample{ 1.F, 1.F, 4.F, 1.F, 1.F, {NaturalSource::authored, 100}, GtsCapSemantics::overall };
            GtsSetterFixture setter(sample.cap, 1.F, 4.F, 1.F);
            Require(native.Configure(options) && native.Bind(actor, true)
                && gts.Configure(options, options.maximum), "set up both backends");
            auto nudge = [&](int count, double expected) {
                Require(native.Nudge(actor, count, true, delay)
                    && gts.Nudge(sample, count, native.Step(), true, delay), "accept wheel input");
                Near(native.Requested().value_or(0), expected);
                Near(gts.Requested().value_or(0), expected);
            };
            auto advance = [&] {
                Tick(native, actor);
                if (const auto command = gts.Advance(sample, .02, true)) {
                    auto result = setter.Submit(*command);
                    Require(result.target && gts.Confirm(*result.target), "setter readback");
                    sample.target = setter.ReadTarget();
                    sample.visual = sample.target; // No visual lag for the cross-mode control.
                }
            };
            auto finish = [&](double expected) {
                if (delay) Require(native.Resume(actor, true) && gts.Resume(sample, true), "resume at deadline");
                for (int i = 0; i < 200 && (native.IsMoving() || gts.IsMoving()); ++i) advance();
                Require(!native.IsMoving() && !gts.IsMoving(), "both trajectories complete");
                Near(actor.scale.actual / 100.0, expected);
                Near(setter.ReadTarget(), expected);
            };
            nudge(1, 1.10);
            finish(1.10);
            nudge(-1, 1.00);
            finish(1.00);
            nudge(-1, 0.90);
            finish(0.90);
            nudge(1, 1.00);
            finish(1.00);
            for (int sign : { 1, -1 }) {
                const auto start = sign > 0 ? 1.0 : 2.0;
                for (int i = 1; i <= 10; ++i) nudge(sign, start + sign * i * .10);
                finish(start + sign);
            }
            for (int i = 0; i < 500; ++i) {
                nudge(1, 1.10);
                nudge(-1, 1.00);
            }
            finish(1.00);
            nudge(1, 1.10);
            Require(native.SetStep(.01), "change step during gesture");
            nudge(1, 1.11);
            finish(1.11);
            Require(native.SetStep(1.), "large step");
            nudge(3, 3.);
            finish(3.);
            nudge(-4, .5);
            finish(.5);
            nudge(1, 1.5);
            if (delay) Require(native.Resume(actor, true) && gts.Resume(sample, true), "start ramp");
            advance();
            nudge(1, 2.5);
            finish(2.5);
            Require(native.Reset(actor, true) && gts.Reset(sample), "reset after gestures");
            finish(1.);
            nudge(1, 2.);
            actor.actor.id += 1;
            Require(native.Bind(actor, true) && !native.Requested(), "new binding clears old goal");
            options.mode = mode == ScaleMode::smooth ? ScaleMode::delayed : ScaleMode::smooth;
            Require(gts.Configure(options, {}) && !gts.Requested(), "mode change clears old GTS goal");
        }
    });

    test("delayed GTS: interrupt a partial write, reverse, change step and resume from the held pose", [] {
        using namespace std::chrono_literals;
        ScaleOptions options;
        options.mode = ScaleMode::delayed;
        GtsMotion motion;
        Require(motion.Configure(options, {}), "configure");
        GtsScaleSample sample{ 1.F, 1.F, 5.F, 1.F, 1.F, {} };
        Require(motion.Nudge(sample, 5, .10, true) && motion.Resume(sample, true), "start toward 1.50");
        const auto first = motion.Advance(sample, .02, true);
        Require(first && motion.Confirm(*first), "confirm an intermediate write");
        sample.target = *first;
        sample.visual = 1.01F;
        auto plan = motion;
        Require(plan.StopOwnedTransition(sample) == sample.visual
            && plan.NudgeWithVisualHold(sample, -1, .10, true), "interrupt and reverse one notch");
        Near(plan.Requested().value_or(0), 1.40);
        sample.target = sample.visual;
        DeferredScale timer;
        const auto start = DeferredScale::Clock::time_point{};
        timer.Adjusted(start);
        Require(timer.Waiting(start + 300ms, false) && plan.Nudge(sample, 1, .01, true, true), "add before deadline");
        timer.Adjusted(start + 300ms);
        Near(plan.Requested().value_or(0), 1.41);
        Require(timer.Waiting(start + 649ms, false) && !timer.Waiting(start + 650ms, false)
            && plan.Resume(sample, true), "restart 350 ms quiet period");
        for (int i = 0; i < 50 && plan.IsMoving(); ++i) {
            const auto command = plan.Advance(sample, .02, true);
            Require(command && plan.Confirm(*command), "acknowledge trajectory");
            sample.target = *command;
            if (i == 0) Near(sample.target, 1.03); // Start at the hold, not the outstanding goal.
        }
        Near(sample.target, 1.41);
    });

    test("race keywords admit playable humanoids and follower races but exclude tagged monsters and children", [] {
        Require(IsHumanGrowthRace(true, false, false), "NPC keyword, including NPC plus undead for vampires");
        Require(!IsHumanGrowthRace(true, true, false), "an exclusion overrides NPC, including giant and daedra");
        Require(!IsHumanGrowthRace(false, true, false), "creature, dragon and animal");
        Require(!IsHumanGrowthRace(false, false, false), "unknown race");
        Require(!IsHumanGrowthRace(true, false, true), "child-race flag");
    });

    test("female Wood Elf can grow from the reported scale to the GTS cap", [] {
        ScaleControl control;
        auto player = Sample(80).actor;
        player.id = 0x14;
        player.human = IsHumanGrowthRace(true, false, false);
        Require(control.CanGrow(player), "female Wood Elf requires default growth permission");
        player.sex = Sex::male;
        Require(!control.CanGrow(player), "male Wood Elf still requires the opt-in");
        player.sex = Sex::female;

        GtsMotion motion;
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        Require(motion.Configure(options, {}), "valid defaults");
        GtsScaleSample sample{ 0.8F, 0.8F, 1.0F, 1.0F, 1.0F, {} };
        for (const double expected : { 0.9, 1.0 }) {
            Require(motion.Nudge(sample, 1, control.Step(), control.CanGrow(player)), "grow one detent");
            const auto command = motion.Advance(sample, 0.0, control.CanGrow(player));
            Require(command && motion.Confirm(*command), "confirm eligible command");
            Near(*command, expected);
            sample.visual = sample.target = *command;
        }
        Require(!motion.Nudge(sample, 1, control.Step(), control.CanGrow(player)), "respect the GTS cap");
    });

    test("GTS clamps 120 ms motion and accepts harmless readback rounding", [] {
        GtsMotion motion;
        Require(motion.Configure({}, {}), "valid defaults");
        GtsScaleSample sample{ 1.0F, 1.0F, 3.0F, 1.0F, 1.0F, {} };
        Require(motion.Nudge(sample, 1, 1.0, true), "start smoothing");
        const auto command = motion.Advance(sample, 0.12, true);
        Require(command.has_value(), "drop a frame without dropping the motion");
        Near(*command, 1.1);
        Require(motion.Confirm(*command + 0.00005F) && motion.IsMoving(), "tolerate ABI rounding");
    });

    test("all recognized females can grow without the global opt-in", [] {
        ScaleControl control;
        auto giant = Sample(65);
        giant.actor.human = false;
        giant.actor.giant = true;
        Require(control.Bind(giant, true) && control.Nudge(giant, 1, true), "female giant native growth");
        GtsMotion motion;
        Require(motion.Configure({}, {}), "configure GTS");
        GtsScaleSample measurement{ 0.65F, 0.65F, 0.70F, 1.0F, 1.0F, {} };
        Require(motion.Nudge(measurement, 1, 0.10, control.CanGrow(giant.actor)), "female giant GTS growth");
        Near(*motion.Requested(), 0.70);
        auto creature = giant.actor;
        creature.giant = false;
        Require(control.CanGrow(creature), "female creature growth");
        Require(!EstimateHeightMeters(creature, 1.0), "no standing height for unsupported creature");
        Require(!EstimateHeightMeters(giant.actor, 1.0), "giant standing height has no calibrated estimate");
        Near(*EstimateHeightMeters(Sample().actor, 2.0), 3.64);
        Require(!EstimateHeightMeters(giant.actor, 0.0), "ignore unavailable scale");
        giant.actor.sex = Sex::male;
        Require(!control.CanGrow(giant.actor), "male giant remains gated");
        giant.actor.sex = Sex::female;
        giant.actor.alive = false;
        Require(!control.CanGrow(giant.actor), "dead actor remains gated");
    });

    test("GTS shrink-only rejects growth and rechecks target readback", [] {
        GtsMotion motion;
        ScaleOptions options;
        options.mode = ScaleMode::immediate;
        motion.Configure(options, {});
        GtsScaleSample sample{ 1.0F, 1.6F, 3.0F, 1.0F, 1.0F, {NaturalSource::authored, 108} };
        Require(!motion.Nudge(sample, 1, 0.1, false) , "no growth above the visual scale");
        Require(motion.Nudge(sample, -1, 0.1, false), "shrink from the lesser of visual and target");
        Near(*motion.Advance(sample, 0.0, false), 0.90);
        Require(!motion.Confirm(1.0F) && !motion.IsMoving(), "kOk with stale target must halt motion");
        Require(motion.Nudge(sample, -1, 0.1, false), "fresh operation");
        sample.target = 1.5F;
        Require(!motion.Advance(sample, 0.0, false) && !motion.IsMoving(), "external target change must cancel existing motion");
    });

    test("GTS small live target drift preserves the full accumulated step", [] {
        GtsMotion motion;
        ScaleOptions options;
        Require(motion.Configure(options, {}), "valid defaults");
        GtsScaleSample caseSample{ 1.0260102F, 1.026F, 1.6489873F, 1.026F, 1.0F, {} };
        Require(motion.Nudge(caseSample, 1, 0.10, true), "first scroll");
        const auto command = motion.Advance(caseSample, 0.0169572, true);
        Require(command && motion.Confirm(*command), "initial GTS acknowledgement");
        caseSample.target = 1.0423187F; // Measured just before the following scroll in 0.4.3.
        Require(motion.Nudge(caseSample, 1, 0.10, true), "second scroll with a small backend adjustment");
        Near(*motion.Requested(), 1.226);
        const auto followup = motion.Advance(caseSample, 0.016, true);
        Require(followup && motion.Confirm(*followup), "continue safely from the refreshed backend value");
        Near(*followup, 1.0583187);
        caseSample.target = 1.0F;
        Require(!motion.Advance(caseSample, 0.016, true) && !motion.IsMoving(), "yield to a material external scale change");
    });

    test("GTS large steps clip once at real limits without rewriting the visual scale", [] {
        GtsMotion motion;
        ScaleOptions options;
        options.minimum = 0;
        Require(motion.Configure(options, {}), "valid defaults");
        GtsScaleSample caseSample{ 1.03F, 1.03F, 1.648F, 1.03F, 1.0F, {} };
        const auto limit = motion.Limit(caseSample);
        Require(limit && motion.Nudge(caseSample, 1, 1.0, true), "accept growth up to the one-sided cap");
        Near(*motion.Requested(), 1.648);
        Require(!motion.Nudge(caseSample, 1, 1.0, true) && motion.IsMoving(), "another upward scroll preserves the capped plan");
        motion.Cancel();
        caseSample.visual = caseSample.target = *limit;
        Require(motion.Nudge(caseSample, -1, 1.0, true), "first downward scroll");
        Near(*motion.Requested(), 0.648);
        Require(motion.Nudge(caseSample, -1, 1.0, true), "second downward scroll");
        Near(*motion.Requested(), 0.01);
        Near(*motion.Advance(caseSample, 0.016, true), 1.632);
    });

    test("hold delay, repeat and release do not double-trigger", [] {
        HoldRepeat repeat;
        Require(repeat.Press(1) && !repeat.Press(1), "first press only");
        for (int i = 0; i < 6; ++i) {
            Require(repeat.Advance(0.05) == 0, "repeat too early");
        }
        Require(repeat.Advance(0.05) == 1, "first repeat at 350 ms");
        Require(repeat.Advance(0.05) == 0 && repeat.Advance(0.05) == 1, "100 ms interval");
        repeat.Release(1);
        Require(repeat.Advance(0.1) == 0, "repeat after release");
        Require(repeat.Press(-1), "press down");
        repeat.Cancel();
        Require(repeat.Advance(0.05) == 0, "repeat after gate loss");
    });

    test("configured hold intervals preserve repeats during a slow input poll", [] {
        HoldRepeat repeat;
        Require(!repeat.Configure(0.0, 0.02) && !repeat.Configure(0.05, 0.0), "invalid interval accepted");
        Require(repeat.Configure(0.05, 0.02) && repeat.Press(-1), "configure repeat");
        Require(repeat.Advance(0.12) == -3 && repeat.Held(), "120 ms poll runs only 100 ms of repeats");
        Require(repeat.Advance(0.01) == -1, "keep the next repeat deadline");
        repeat.Release(-1);
        Require(repeat.Advance(0.10) == 0, "release clears the repeat deadline");
    });

    test("dispatch passes only retained events and restores engine-owned links", [] {
        struct Event { int id; Event* next; };
        Event tail{ 5, nullptr };
        Event beforeTail{ 4, &tail };
        Event middle{ 3, &beforeTail };
        Event kept{ 2, &middle };
        Event first{ 1, &kept };
        Event* head = &first;
        bool called = false;
        DispatchInput(&head, [](const Event& event) { return event.id % 2 != 0; }, [&](Event** visible) {
            called = true;
            Require(*visible == &kept && kept.next == &beforeTail && !beforeTail.next, "removed events still dispatched");
        });
        Require(called, "engine dispatch must run once");
        Require(head == &first && first.next == &kept && kept.next == &middle
                    && middle.next == &beforeTail && beforeTail.next == &tail, "source chain changed");
        DispatchInput(&head, [](const Event&) { return true; }, [](Event** visible) {
            Require(visible && !*visible, "engine tick must receive an empty event list");
        });
    });

    test("phone-hand attack filtering preserves every opposite-hand phase", [] {
        constexpr AttackUserEvents attacks{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        for (const auto phoneHand : {PhoneHand::left, PhoneHand::right}) {
            const auto phoneAttack = phoneHand == PhoneHand::left ? attacks.left : attacks.right;
            const auto otherAttack = phoneHand == PhoneHand::left ? attacks.right : attacks.left;
            struct Event { std::string_view action; bool down; Event* next{}; };
            Event events[]{{phoneAttack, true}, {otherAttack, true}, {phoneAttack, false}, {otherAttack, false},
                           {phoneAttack, false}, {otherAttack, false}, {attacks.dual, true}, {"Shout", true}};
            for (std::size_t i = 1; i < std::size(events); ++i) events[i - 1].next = &events[i];
            auto* head = events;
            int probes = 0;
            DispatchInput(&head, [&](const Event& event) {
                const auto route = RouteHandsetAttack({phoneHand, false}, true, phoneHand, event.action, attacks, event.down);
                probes += route.probe;
                return route.consume;
            }, [&](Event** visible) {
                Require(*visible == &events[1] && events[1].next == &events[3] && events[3].next == &events[5]
                    && events[5].next == &events[7], "only the other hand and unrelated events reach vanilla");
            });
            Require(probes == 1, "probe once on the phone-hand down edge, including when Dual Attack is present");
            Require(head == events && events[0].next == &events[1] && events[5].next == &events[6],
                "engine-owned input links must be restored");
        }
    });

    test("visible HUD chooses the current hand, then remembered hand, then right hand", [] {
        constexpr AttackUserEvents attacks{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        const auto verify = [&](PhoneHand equipped, PhoneHand last, PhoneHand expected) {
            HandsetAttackState state;
            state.equipment = {equipped, false};
            state.lastValidHand = last;
            state.hudActive = true;
            Require(state.ProbeHand() == expected, "resolve the hand even with a sheathed or absent handset");
            const auto action = expected == PhoneHand::left ? attacks.left : attacks.right;
            const auto opposite = expected == PhoneHand::left ? attacks.right : attacks.left;
            const auto press = RouteHandsetAttack(state.equipment, false, state.ProbeHand(), action, attacks, true);
            const auto hold = RouteHandsetAttack(state.equipment, false, state.ProbeHand(), action, attacks, false);
            const auto other = RouteHandsetAttack(state.equipment, false, state.ProbeHand(), opposite, attacks, true);
            Require(press.consume && press.probe && hold.consume && !hold.probe, "only the down edge requests a probe");
            Require(!other.consume && !other.probe, "opposite-hand attack phases pass through");
        };
        verify(PhoneHand::right, PhoneHand::left, PhoneHand::right);
        verify(PhoneHand::left, PhoneHand::right, PhoneHand::left);
        verify(PhoneHand::none, PhoneHand::left, PhoneHand::left);
        verify(PhoneHand::none, PhoneHand::none, PhoneHand::right);
    });

    test("closed HUD protects drawn handset attacks only", [] {
        constexpr AttackUserEvents attacks{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        HandsetAttackState state;
        state.equipment = {PhoneHand::left, false};
        state.lastValidHand = PhoneHand::left;
        Require(state.ProbeHand() == PhoneHand::none, "HUD closure clears the probe route");
        const auto drawn = RouteHandsetAttack(state.equipment, true, state.ProbeHand(), attacks.left, attacks, true);
        const auto other = RouteHandsetAttack(state.equipment, true, state.ProbeHand(), attacks.right, attacks, true);
        Require(drawn.consume && !drawn.probe && !other.consume && !other.probe, "protect only the drawn physical handset");
        for (const auto action : {attacks.left, attacks.right, attacks.dual}) {
            const auto sheathed = RouteHandsetAttack(state.equipment, false, state.ProbeHand(), action, attacks, true);
            const auto unequipped = RouteHandsetAttack({}, true, state.ProbeHand(), action, attacks, true);
            Require(!sheathed.consume && !sheathed.probe && !unequipped.consume && !unequipped.probe, "forward hands without a drawn handset");
        }
        for (const auto action : {attacks.left, attacks.right, attacks.dual}) {
            const auto duplicate = RouteHandsetAttack({PhoneHand::none, true}, true, state.ProbeHand(), action, attacks, true);
            Require(duplicate.consume && !duplicate.probe, "protect each physically drawn copy during duplicate correction");
        }
    });

    test("raw handset attack fallback uses the published gameplay remaps", [] {
        constexpr AttackUserEvents attacks{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        HandsetAttackKeys keys;
        keys.devices[0] = {42, 77, 0xFF};
        keys.devices[1] = {0, 1, 0xFF};
        keys.devices[2] = {0x4000, 0x8000, 0x1000};
        const auto resolve = [&](unsigned device, unsigned key) { return keys.Resolve(device, key, attacks); };
        Require(resolve(1, 0) == attacks.left && resolve(1, 1) == attacks.right, "honor swapped mouse buttons including ID zero");
        Require(resolve(0, 77) == attacks.right && resolve(2, 0x8000) == attacks.right, "honor remapped keyboard and gamepad codes");
        Require(resolve(0, 1).empty() && resolve(3, 1).empty(), "device codes are separate and unsupported devices pass through");
        Require(resolve(0, 0xFF).empty() && resolve(0, 0x1004D).empty(), "invalid and out-of-domain keys cannot match");
        Require(ResolveHandsetAction("Activate", resolve(1, 1), true) == "Activate", "engine action wins over a raw attack mapping");
        Require(ResolveHandsetAction({}, resolve(1, 1), false).empty(), "raw gameplay mappings do not apply in menus");
        Require(ResolveHandsetAction({}, resolve(1, 1), true) == attacks.right, "worker can resolve the event without reading ControlMap");
    });

    test("worker handset press uses one generation of published input state", [] {
        constexpr AttackUserEvents attacks{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        HandsetAttackState published;
        published.lastValidHand = PhoneHand::right;
        published.keys.devices[1].right = 0;
        published.generation = 42;
        published.gameplayMapping = true;
        published.hudActive = true;
        std::atomic<HandsetAttackState> snapshot{published};
        HandsetAttackRoute route;
        unsigned generation{};
        bool readyAtDispatch = true;
        std::thread worker([&] {
            const auto state = snapshot.load();
            generation = state.generation;
            readyAtDispatch = state.hudActive;
            const auto action = ResolveHandsetAction({}, state.keys.Resolve(1, 0, attacks), state.gameplayMapping);
            route = RouteHandsetAttack(state.equipment, state.drawn, state.ProbeHand(), action, attacks, true);
        });
        worker.join();
        Require(generation == 42 && readyAtDispatch && route.consume && route.probe,
            "an active HUD and cached remap are enough to consume and probe during an equipment readback gap");
    });

    test("worker probes drain on the main thread in FIFO order within the mailbox cap", [] {
        RemoteProbeMailbox mailbox;
        constexpr unsigned generation = 42;
        const auto epoch = mailbox.Epoch();
        const auto mainThread = std::this_thread::get_id();
        std::thread::id producerThread;
        std::array<RemoteProbeMailbox::SubmitResult, RemoteProbeMailbox::capacity + 1> results;
        std::thread worker([&] {
            producerThread = std::this_thread::get_id();
            for (std::size_t i = 0; i < results.size(); ++i) {
                results[i] = mailbox.Submit({PhoneHand::left, i == 2 ? generation - 1 : generation, i + 1}, epoch);
            }
        });
        worker.join();
        Require(producerThread != mainThread && std::this_thread::get_id() == mainThread, "worker submits and main thread drains");
        for (std::size_t i = 0; i < RemoteProbeMailbox::capacity; ++i) {
            Require(results[i] == RemoteProbeMailbox::SubmitResult::queued, "accept requests up to the fixed capacity");
        }
        Require(results.back() == RemoteProbeMailbox::SubmitResult::full, "overflow leaves earlier presses intact");
        const auto batch = mailbox.Drain(generation);
        Require(batch.size == 7 && batch.epoch == epoch, "drop the stale load-generation request");
        for (std::size_t i = 0; i < batch.size; ++i) {
            const auto& request = batch.entries[i];
            Require(request.hand == PhoneHand::left && request.generation == generation
                && request.trace == (i < 2 ? i + 1 : i + 2), "preserve hand and trace ID in FIFO order");
        }
        Require(mailbox.Drain(generation).size == 0, "draining a second time cannot repeat a probe");
    });

    test("clearing the probe mailbox also rejects a worker holding an old epoch", [] {
        RemoteProbeMailbox mailbox;
        const RemoteProbeRequest request{PhoneHand::right, 42, 1};
        const auto oldEpoch = mailbox.Epoch();
        Require(mailbox.Submit(request, oldEpoch) == RemoteProbeMailbox::SubmitResult::queued, "initial press queues");
        mailbox.Clear();
        Require(mailbox.Drain(42).size == 0, "session clear discards pending presses");
        Require(mailbox.Submit(request, oldEpoch) == RemoteProbeMailbox::SubmitResult::invalidated,
            "an input frame captured before the clear cannot queue after it");
        Require(mailbox.Submit(request, mailbox.Epoch()) == RemoteProbeMailbox::SubmitResult::queued,
            "the new epoch accepts fresh presses");
    });

    test("remote pick initializes both endpoint and A8 displacement", [] {
        struct Pick
        {
            struct Input { std::array<float, 4> from{}, to{}; bool enableShapeCollectionFilter{}; unsigned filterInfo{}; } rayInput;
            std::array<float, 4> ray{};
            void *rayHitCollectorA0{}, *rayHitCollectorA8{}, *rayHitCollectorB0{}, *rayHitCollectorB8{};
            bool unkC0{};
        } pick{};
        int collector{};
        const auto ray = RemoteRay::From({100, -20, 60}, {0, 4, 0});
        InitializeRemotePick(pick, &collector, *ray, 0.125F);
        Require(pick.rayInput.from == std::array{12.5F, -2.5F, 7.5F, 1.0F}
            && pick.rayInput.to == std::array{12.5F, 1021.5F, 7.5F, 1.0F}, "scale the origin and explicit endpoint into Havok units");
        Require(pick.ray == std::array{0.0F, 1024.0F, 0.0F, 0.0F}, "the optional ray field is a displacement");
        Require(pick.rayHitCollectorA8 == &collector && !pick.rayHitCollectorA0 && !pick.rayHitCollectorB0
            && !pick.rayHitCollectorB8, "use only the A8 closest-collector slot");
        Require(!pick.unkC0 && !pick.rayInput.enableShapeCollectionFilter && !pick.rayInput.filterInfo,
            "start a fresh, ungrouped query and let the collector classify the hits");
    });

    test("remote target selects the closest hit within finite reach", [] {
        RemoteTargetSelection selection;
        selection.ActorHit(0x404, remoteTargetRange + 1.0);
        Require(!selection.Target(), "actor beyond finite reach");
        selection.ActorHit(0x303, remoteTargetRange - 1.0);
        Require(selection.Target() == 0x303, "far actor within reach");
        selection.ActorHit(0x202, 2048.0);
        Require(selection.Target() == 0x202, "mid-range actor is closer");
        selection.ActorHit(0xFF000101, 80.0);
        Require(selection.Target() == 0xFF000101, "near dynamic actor is a valid target");
    });

    test("remote target passes through player self and stops at the first wall", [] {
        RemoteTargetSelection selection;
        selection.ActorHit(0x14, 75.0);
        selection.ActorHit(0x202, 250.0);
        selection.ObstacleHit(400.0);
        Require(selection.Target() == 0x202, "the player's collider does not occlude another actor");
        selection.ObstacleHit(250.0);
        selection.ObstacleHit(500.0);
        Require(!selection.Target(), "wall at actor distance occludes; farther obstacle cannot replace it");
        selection.ActorHit(0x303, 180.0);
        Require(selection.Target() == 0x303, "actor in front of the nearest wall remains eligible");
    });

    test("remote ray intersects small and giant visual envelopes", [] {
        const auto ray = RemoteRay::From({0, 0, 40}, {0, 4, 0});
        Require(ray.has_value() && !RemoteRay::From({}, {}), "normalize camera forward and reject zero direction");
        const auto tiny = ray->SphereEntry({0, 400, 40}, 16.0 * 0.25);
        const auto giant = ray->SphereEntry({30, 320, 40}, 16.0 * 5.0);
        Require(tiny && giant && *tiny == 396.0 && *giant < *tiny, "world-space scaled entry distances");
        Require(!ray->SphereEntry({5, 400, 40}, 16.0 * 0.25), "tiny envelope must actually intersect");
        Require(!ray->SphereEntry({0, -40, 40}, 16.0), "actor behind camera");
        Require(!ray->SphereEntry({0, remoteTargetRange + 17.0, 40}, 16.0), "visual bounds beyond reach");
        RemoteTargetSelection selection;
        selection.ActorHit(0x202, *tiny);
        selection.ActorHit(0x303, *giant);
        Require(selection.Target() == 0x303, "closer visual envelope supplements the physics hit");
        selection.ObstacleHit(*giant - 1.0);
        Require(!selection.Target(), "a visual envelope cannot override world occlusion");
        Require(!ray->SphereEntry({30, 320, 40}, 80.0, 300.0),
            "a giant envelope protruding through a wall does not expose the actor behind it");
        Require(ray->SphereEntry({30, 320, 40}, 80.0, 330.0).has_value(), "giant in front of the wall is eligible");
    });

    test("remote miss preserves the previous binding", [] {
        ScaleControl control;
        const auto before = Sample();
        Require(control.Bind(before, true), "initial target");
        RemoteTargetSelection selection;
        selection.ObstacleHit(110.0);
        selection.ActorHit(0xFF000101, 111.0);
        if (const auto target = selection.Target()) {
            auto candidate = before;
            candidate.actor.id = *target;
            control.Bind(candidate, true);
        }
        Require(!selection.Target() && control.Target() == before.actor.id, "a probe miss cannot clear or replace the target");
    });

    test("activation recognizes the currently visible actor across HUD layouts", [] {
        Require(InteractionLabelMatches(" 法劳达 ", "法劳达", ""), "single-line Norden or BTPS name");
        Require(InteractionLabelMatches("T\r\n 法劳达 ", "法劳达", ""), "icon and CRLF are optional");
        Require(InteractionLabelMatches("Speak to\rFaralda", "Faralda", ""), "localized or overridden action");
        Require(InteractionLabelMatches("Faralda\rTalk", "Faralda", ""), "name first layout");
        Require(InteractionLabelMatches("巡逻队长", "Guard", "交谈\r巡逻队长"), "same-reference activation alias");
        Require(!InteractionLabelMatches("巡逻队长", "Guard", ""), "an uncorroborated alias cannot authorize a bind");
        Require(!InteractionLabelMatches("Talk\nLydia", "Faralda", "Talk\nFaralda"), "old HUD name");
        Require(!InteractionLabelMatches("TalkFaralda", "Faralda", ""), "partial name is insufficient");
        Require(!InteractionLabelMatches("Talk", "Faralda", "Talk\n"), "action without name");
        Require(!InteractionLabelMatches("", "Faralda", "Talk\nFaralda"), "engine pick without a visible prompt");
    });

    test("summon prompts match the full owned actor name", [] {
        constexpr std::array<std::string_view, 9> giantessPrompts{
            "fire28's 巨大娘\r", "T\rfire28's 巨大娘\r", "fire28’s 巨大娘",
            "fire28'S 巨大娘", "fire28’S 巨大娘", "fire28的巨大娘",
            "fire28 的 巨大娘", "fire28の巨大娘", "fire28 の 巨大娘",
        };
        for (const auto prompt : giantessPrompts) {
            Require(InteractionLabelMatches(prompt, "巨大娘", {}), "possessive summon prompt");
            Require(!InteractionLabelMatches(prompt, "fire28", {}), "the owner must not match");
            Require(!InteractionLabelMatches(prompt, "大娘", {}), "a partial summon name must not match");
        }
        Require(InteractionLabelMatches("Chris' Flame Atronach", "Flame Atronach", {}), "trailing apostrophe");
        Require(InteractionLabelMatches("Chris’ Flame Atronach", "Flame Atronach", {}), "trailing curly apostrophe");
        Require(!InteractionLabelMatches("艾希的巨大娘", "艾希", {}), "a CJK owner must not match");
        Require(!InteractionLabelMatches("'s 巨大娘", "巨大娘", {}), "English possessive requires an owner");
        Require(!InteractionLabelMatches("的巨大娘", "巨大娘", {}), "CJK possessive requires an owner");
        Require(!InteractionLabelMatches("fire28's巨大娘", "巨大娘", {}), "English possessive requires a separator");
        Require(!InteractionLabelMatches("fire28's 巨大娘!", "巨大娘", {}), "target must end the line");
        Require(MatchInteractionLabel("巨大娘", "巨大娘", {}) == InteractionMatch::exact, "exact diagnostic");
        Require(MatchInteractionLabel("fire28's 巨大娘", "巨大娘", {}) == InteractionMatch::possessive, "possessive diagnostic");
        Require(MatchInteractionLabel("巨大娘", "Giantess", "Talk\r巨大娘") == InteractionMatch::alias, "alias diagnostic");
        Require(MatchInteractionLabel("fire28's 巨大娘", "fire28", {}) == InteractionMatch::mismatch, "mismatch diagnostic");
    });

    test("direct and nearby prompt selection bind the dynamic summon before the holder", [] {
        constexpr std::string_view prompt = "fire28's 巨大娘\r";
        const std::array<InteractionLabel, 2> direct{{{"fire28", {}, true}, {"巨大娘", {}, true}}};
        const InteractionView view{{0, 0, 500}, {0, 1, 0}};
        const std::array<NearbyInteraction, 2> nearby{{
            {"fire28", {{{0, 20, 500}, {0, 20, 530}, {0, 20, 550}}}},
            {"巨大娘", {{{0, 80, 0}, {0, 80, 500}, {0, 80, 1000}}}},
        }};
        const auto directMatch = SelectDirectInteraction(prompt, direct);
        Require(directMatch == 1, "direct picks must skip the owner");
        Require(SelectNearbyInteraction(prompt, view, nearby) == 1, "fallback must skip the closer owner");

        ScaleControl control;
        auto summon = Sample();
        summon.actor.id = 0xFF00218C;
        const auto unexpected = []() -> bool { throw std::runtime_error("binding fell through to console or holder"); };
        Require(BindPreferredTarget(true, [&] { return directMatch == 1 && control.Bind(summon, true); },
                    unexpected, unexpected) && control.Target() == summon.actor.id,
                "a loaded, living summon with a dynamic FormID can bind");
    });

    test("direct prompt candidates honor shown, target, then targetActor priority", [] {
        std::array<InteractionLabel, 3> direct{{
            {"Guard", "Talk\nGiantess", true},
            {"Giantess", {}, true},
            {"Giantess", {}, true},
        }};
        Require(SelectDirectInteraction("Giantess", direct) == 0, "shown reference wins using its own alias");
        direct[0].sameReferenceMessage = {};
        Require(SelectDirectInteraction("Giantess", direct) == 1, "skip the mismatched shown reference");
        direct[1].eligible = false;
        Require(SelectDirectInteraction("Giantess", direct) == 2, "skip an invalid matching target");
        direct[2].name = "Lydia";
        Require(!SelectDirectInteraction("Giantess", direct), "no direct match must trigger fallback");
        Require(!SelectDirectInteraction({}, direct), "picks alone cannot identify a visible prompt");
    });

    test("process-list selection ignores a closer follower and samples a giantess at body height", [] {
        const InteractionView view{{0, 0, 500}, {0, 2, 0}};
        const std::array<NearbyInteraction, 2> nearby{{
            {"Lydia", {{{0, 20, 500}, {0, 20, 530}, {0, 20, 550}}}},
            {"Giantess", {{{0, 80, 0}, {0, 80, 500}, {0, 80, 1000}}}},
        }};
        Require(SelectNearbyInteraction("Talk\nGiantess", view, nearby) == 1, "the matching giantess wins at her midpoint");
        Require(!SelectNearbyInteraction("Giantess", view, std::span{nearby}.first(1)),
                "a follower with a different label cannot win");
    });

    test("process-list selection prioritizes alignment then distance and rejects out-of-range actors", [] {
        const InteractionView view{{0, 0, 0}, {0, 1, 0}};
        const std::array<NearbyInteraction, 6> nearby{{
            {"Giantess", {{{0, -20, 0}, {0, -20, 50}, {0, -20, 100}}}},
            {"Giantess", {{{40, 10, 0}, {40, 10, 50}, {40, 10, 100}}}},
            {"Giantess", {{{0, 1201, 0}, {0, 1201, 50}, {0, 1201, 100}}}},
            {"Giantess", {{{10, 20, 0}, {10, 20, 50}, {10, 20, 100}}}},
            {"Giantess", {{{0, 100, 0}, {0, 100, 50}, {0, 100, 100}}}},
            {"Giantess", {{{0, 200, 0}, {0, 200, 50}, {0, 200, 100}}}},
        }};
        for (const auto& rejected : std::span{nearby}.first(3)) {
            Require(!SelectNearbyInteraction("Giantess", view, std::span{&rejected, 1}),
                    "behind, outside the view cone, or too distant");
        }
        Require(SelectNearbyInteraction("Giantess", view, nearby) == 4, "closest centered name match wins");
        Require(!SelectNearbyInteraction("Giantess", {{0, 0, 0}, {}}, nearby), "reject an unavailable view direction");
    });

    test("raw wheel input retains notches and clears residual on control loss", [] {
        WheelDetents wheel;
        Require(wheel.Accumulate(360, true) == 3, "three notches must not become one Skyrim event");
        Require(wheel.Accumulate(-30, true) == 0 && wheel.Accumulate(-90, true) == -1, "signed remainder");
        Require(wheel.Accumulate(100, true) == 0, "partial notch");
        Require(wheel.Accumulate(120, false) == 0, "menu should discard input and residual");
        Require(wheel.Accumulate(20, true) == 0 && wheel.Accumulate(100, true) == 1, "residual leaked across state change");
    });

    test("raw wheel samples apply to one matching engine press and release", [] {
        WheelPoll poll;
        poll.Begin(360);
        Require(!poll.Press(-1), "an unrelated direction must pass through");
        Require(poll.Press(1) == 3, "three detents");
        Require(!poll.Press(1), "one sample must not be reused");
        poll.End();
        poll.Begin(30);
        Require(poll.Press(1) == 0 && poll.HasRemainder(), "accepted partial detent");
        poll.End();
        poll.Begin(120);
        poll.End();  // No engine wheel event for this sample.
        poll.Begin(90);
        Require(!poll.HasRemainder() && poll.Press(1) == 0, "unmatched raw sample must discard its remainder");
        poll.Cancel();
        Require(!poll.HasRemainder(), "context loss must discard a partial detent");
        poll.Begin(-120);
        Require(poll.Press(-1) == -1, "negative detent after reopening");
    });

    test("phone controls require exactly one hand in a usable pose", [] {
        Require(HeldPhoneHand(true, false, true) == PhoneHand::left, "left hand");
        Require(HeldPhoneHand(false, true, true) == PhoneHand::right, "right hand");
        Require(HeldPhoneHand(false, false, true) == PhoneHand::none, "no handset");
        Require(HeldPhoneHand(true, true, true) == PhoneHand::none, "duplicate handsets");
        Require(HeldPhoneHand(true, false, false) == PhoneHand::none, "sheathed or conflicting pose");
    });

    test("a HUD session loses authorization on a hand change or release", [] {
        Require(SameHeldHand(PhoneHand::left, PhoneHand::left), "left hand remains valid");
        Require(SameHeldHand(PhoneHand::right, PhoneHand::right), "right hand remains valid");
        Require(!SameHeldHand(PhoneHand::left, PhoneHand::right), "switch invalidates the session");
        Require(!SameHeldHand(PhoneHand::right, PhoneHand::none), "release invalidates the session");
        Require(!SameHeldHand(PhoneHand::none, PhoneHand::none), "no active session");
    });

    test("dual handset resolution removes the previously observed hand", [] {
        Require(OldPhoneHand(PhoneHand::left) == PhoneHand::left, "keep the newly equipped right hand");
        Require(OldPhoneHand(PhoneHand::right) == PhoneHand::right, "keep the newly equipped left hand");
        Require(OldPhoneHand(PhoneHand::none) == PhoneHand::left, "loaded dual equip keeps the right hand");
    });

    test("exclusivity requires a unique side-specific worn list", [] {
        struct Extra { bool left; bool right; };
        const auto markers = [](const Extra& extra) { return ReadHandsetEquipment(extra.left, extra.right); };
        Extra left{true, false}, secondLeft{true, false}, right{false, true}, combined{true, true}, unworn{};
        const auto pick = [&](PhoneHand hand, std::initializer_list<Extra*> lists) {
            return FindUniqueWornHandset(hand, lists, markers);
        };
        Require(pick(PhoneHand::left, {}) == nullptr, "empty inventory entry");
        Require(pick(PhoneHand::left, {nullptr, &unworn, &right}) == nullptr, "no matching worn list");
        Require(pick(PhoneHand::left, {&combined}) == nullptr, "combined markers alone are ambiguous");
        Require(pick(PhoneHand::left, {&left, &combined}) == nullptr, "combined markers also claim the selected hand");
        Require(pick(PhoneHand::left, {&left, &secondLeft, &right}) == nullptr, "two matching lists are ambiguous");
        Require(pick(PhoneHand::left, {&unworn, &left, &right}) == &left, "one unambiguous left match");
        Require(pick(PhoneHand::right, {&unworn, &left, &right}) == &right, "one unambiguous right match");
    });

    test("failed exclusivity attempts are throttled until a cooldown or new slot evidence", [] {
        using namespace std::chrono_literals;
        HandsetExclusivity exclusivity;
        const auto t = HandsetExclusivity::Clock::time_point{};
        const auto dual = ReadHandsetEquipment(true, true);
        exclusivity.Observe(dual);
        Require(exclusivity.TryBegin(t), "attempt immediately on entering dual equip");
        for (const auto delay : {15ms, 30ms, 249ms}) {
            exclusivity.Observe(dual);
            Require(!exclusivity.TryBegin(t + delay), "unchanged slot evidence cannot cause a per-poll retry");
        }
        Require(exclusivity.TryBegin(t + 250ms), "bounded retry for a missed inventory change");
        exclusivity.Observe(ReadHandsetEquipment(false, true));
        Require(!exclusivity.TryBegin(t + 251ms), "a single handset does not need a retry");
        exclusivity.Observe(dual);
        Require(exclusivity.TryBegin(t + 252ms), "new dual equip can be handled immediately");
    });

    test("exclusivity updates the remembered hand only from slot readback", [] {
        HandsetExclusivity exclusivity;
        const auto dual = ReadHandsetEquipment(true, true);
        exclusivity.Observe(ReadHandsetEquipment(true, false));
        exclusivity.Observe(dual);
        Require(exclusivity.TryBegin({}), "attempt to remove the observed left handset");
        exclusivity.Observe(dual);
        Require(exclusivity.BothEquipped() && exclusivity.LastEquippedHand() == PhoneHand::left,
                "unchanged slots preserve history regardless of the unequip return value");
        exclusivity.Observe(ReadHandsetEquipment(false, true));
        Require(!exclusivity.BothEquipped() && exclusivity.LastEquippedHand() == PhoneHand::right,
                "only a confirmed right slot changes the remembered hand to right");
        exclusivity.Observe({});
        Require(exclusivity.LastEquippedHand() == PhoneHand::none, "empty readback never invents a survivor");
    });

    test("weapon stance opens automatically on entry and closes either HUD route on exit", [] {
        PhoneStance stance;
        Require(NeedsPhoneTimer(true, false, false, false, false, true), "equipped phone must be monitored without a hotkey");
        Require(stance.Observe(false, true, true, false) == StanceAction::none, "equipment alone does not auto-open");
        Require(stance.Observe(true, true, false, false) == StanceAction::none, "a menu defers the open");
        Require(stance.Observe(true, true, true, false) == StanceAction::open, "entering stance opens the HUD");
        Require(stance.Observe(true, true, true, true) == StanceAction::none, "do not toggle the existing HUD");
        Require(stance.Observe(false, true, false, true) == StanceAction::close, "sheathing closes even while input is unavailable");
        Require(stance.Observe(false, true, true, true) == StanceAction::none, "manual open while sheathed remains open");
        Require(stance.Observe(true, true, true, true) == StanceAction::none, "keep manual HUD when drawing");
        Require(stance.Observe(false, true, true, true) == StanceAction::close, "sheathing also closes manual HUD");
        Require(stance.Observe(true, true, true, false) == StanceAction::open, "another draw can open");
        stance.CancelOpen();
        Require(stance.Observe(true, true, true, false) == StanceAction::none, "manual close stays closed until next draw");
        Require(PhoneStance{}.Observe(true, true, true, false) == StanceAction::none, "reading a drawn save is not a draw event");
        const auto left = ReadHandsetEquipment(true, false);
        Require(PhoneSessionAllowed(PhoneAccess::equipped, PhoneHand::left, left, false, false, false),
                "special power works while sheathed");
        Require(!PhoneSessionAllowed(PhoneAccess::held, PhoneHand::left, left, false, false, false),
                "ordinary held shortcut retains its gate");
    });

    test("a shared key edge accepts either input route once per held press", [] {
        PressEdge key;
        Require(!key.Update(true, false), "initial released state");
        Require(key.Update(true, true) && !key.Update(true, true), "engine then timer");
        Require(!key.Update(true, false) && !key.Update(true, false), "release from both paths");
        Require(key.Update(true, true) && !key.Update(true, true), "timer then engine");
    });

    test("shortcut fallback and buffered events coalesce across release ordering", [] {
        using namespace std::chrono_literals;
        const ShortcutPress::Clock::time_point t{};
        ShortcutPress key;
        Require(!key.Poll(true, false, t), "initial released sample");
        Require(key.Poll(true, true, t + 5ms), "timer observes the tap");
        Require(!key.Poll(true, false, t + 20ms), "timer already sees release");
        Require(!key.Engine(true, true, t + 22ms), "late engine down cannot toggle twice");
        Require(!key.Engine(true, false, t + 24ms), "engine up does not fire");
        Require(key.Poll(true, true, t + 45ms), "new hardware tap can arrive sooner than debounce window");
        Require(!key.Poll(false, false, t + 50ms) && !key.Engine(false, true, t + 51ms), "no action in a menu or out of focus");
        Require(!key.Poll(true, false, t + 200ms), "foreground begins with a released key");
        Require(key.Engine(true, true, t + 205ms), "engine still handles first fresh press");
        Require(!key.Poll(true, true, t + 209ms), "timer cannot duplicate an engine press");
        Require(key.Engine(true, true, t + 260ms), "second engine tap works inside the cross-route window");
    });

    test("scale input survives a worker-thread poll and is drained once in order", [] {
        ScaleInputBridge bridge;
        using namespace std::chrono_literals;
        const auto now = ScaleInputBridge::Clock::time_point{};
        Require(!bridge.Current(now).id, "closed phone must leave the camera alone");
        bridge.Refresh(now, true);
        std::thread worker([&] {
            const auto permission = bridge.Current(now + 1ms);
            bridge.Submit(permission, now + 1ms, ScaleInput{ ScaleInputKind::step, 1 });
            bridge.Submit(permission, now + 1ms, ScaleInput{ ScaleInputKind::wheel, -3 });
            bridge.Submit(permission, now + 2ms, ScaleInput{ ScaleInputKind::press, -1 });
            bridge.Submit(permission, now + 3ms, ScaleInput{ ScaleInputKind::release, -1 });
        });
        worker.join();
        const auto commands = bridge.Refresh(now + 10ms, true);
        Require(commands.size == 4, "receive the complete worker-thread input batch");
        Require(commands.events[0].kind == ScaleInputKind::step && commands.events[0].direction == 1, "step first");
        Require(commands.events[1].kind == ScaleInputKind::wheel && commands.events[1].direction == -3, "wheel retains all detents");
        Require(commands.events[2].kind == ScaleInputKind::press && commands.events[3].kind == ScaleInputKind::release,
                "repeat termination reaches the main thread");
        Require(bridge.Refresh(now + 15ms, true).size == 0, "no duplicated work on next tick");
    });

    test("scale bridge revokes expired, menu, and previous-target input", [] {
        ScaleInputBridge bridge;
        using namespace std::chrono_literals;
        const auto now = ScaleInputBridge::Clock::time_point{};
        bridge.Refresh(now, true);
        auto permitted = bridge.Current(now);
        const ScaleInput command{ ScaleInputKind::wheel, -1 };
        Require(bridge.Submit(permitted, now + 1ms, command), "enqueue with a fresh scope");
        const auto expire = now + ScaleInputBridge::lease;
        Require(!bridge.Submit(permitted, expire, command), "lease expires when ticks stop");
        const auto restarted = bridge.Refresh(expire, true);
        Require(restarted.size == 0 && restarted.restarted, "discard queued input from the expired scope");
        Require(!bridge.Submit(permitted, expire + 1ms, command), "a refreshed scope does not accept old input");
        permitted = bridge.Current(expire + 1ms);
        Require(bridge.Submit(permitted, expire + 2ms, command), "a new request reaches the queue");
        bridge.Revoke();
        Require(!bridge.Submit(permitted, expire + 3ms, command) && !bridge.Current(expire + 3ms).id, "menu or close revokes immediately");
        Require(bridge.Refresh(expire + 5ms, false).size == 0 && !bridge.Current(expire + 5ms).canNudge, "missing target blocks nudges");
    });

    for (const bool timer : {false, true}) {
        const auto label = [timer](const char* scenario) {
            return std::string(timer ? "timer reset: " : "engine reset: ") + scenario;
        };
        test(label("older wheel cannot replace the Native or GTS reset").c_str(), [timer] {
            for (const auto backend : {ScaleBackend::native, ScaleBackend::gts}) {
                ResetInputHarness input(backend);
                input.ResetFrame(timer, ScaleInput{ScaleInputKind::wheel, -1});
                Near(input.Goal(), 1.0);
            }
        });
        test(label("newer wheel reaches both backends with the same input permit").c_str(), [timer] {
            for (const auto backend : {ScaleBackend::native, ScaleBackend::gts}) {
                ResetInputHarness newerOnly(backend);
                newerOnly.ResetFrame(timer, {}, ScaleInput{ScaleInputKind::wheel, 1});
                Near(newerOnly.Goal(), 2.10);

                ResetInputHarness both(backend);
                both.ResetFrame(timer, ScaleInput{ScaleInputKind::wheel, 1}, ScaleInput{ScaleInputKind::wheel, 1});
                Near(both.Goal(), 2.10);
            }
        });
        test(label("an unconsumed press cannot restart a hold on either backend").c_str(), [timer] {
            for (const auto backend : {ScaleBackend::native, ScaleBackend::gts}) {
                ResetInputHarness input(backend);
                input.ResetFrame(timer, ScaleInput{ScaleInputKind::press, 1});
                input.Drain();
                Require(!input.hold.Held(), "older press did not start a hold");
                Near(input.Goal(), 1.0);
            }
        });
        test(label("an active repeat stops and a new press can start another hold on either backend").c_str(), [timer] {
            for (const auto backend : {ScaleBackend::native, ScaleBackend::gts}) {
                ResetInputHarness input(backend);
                input.Submit(input.bridge.Current(input.now), {ScaleInputKind::press, 1});
                input.Drain();
                Near(input.Goal(), 2.10);
                input.Drain();
                Near(input.Goal(), 2.20);

                input.ResetFrame(timer, ScaleInput{ScaleInputKind::press, -1});
                input.Submit(input.bridge.Current(input.now), {ScaleInputKind::release, 1});
                input.Drain();
                Require(!input.hold.Held(), "active hold and its repeats were cancelled");
                Near(input.Goal(), 1.0);

                input.Submit(input.bridge.Current(input.now), {ScaleInputKind::press, 1});
                input.Drain();
                Require(input.hold.Held(), "a new press starts another hold");
                Near(input.Goal(), 2.10);
                input.Drain();
                Near(input.Goal(), 2.20);
            }
        });
    }

    test("reset preserves queued step and unbind actions in order", [] {
        ScaleInputBridge bridge;
        HoldRepeat hold;
        const auto now = ScaleInputBridge::Clock::time_point{};
        bridge.Refresh(now, true);
        const auto permit = bridge.Current(now);
        Require(bridge.Submit(permit, now, ScaleInput{ScaleInputKind::step, 1})
            && bridge.Submit(permit, now, ScaleInput{ScaleInputKind::wheel, 1})
            && bridge.Submit(permit, now, ScaleInput{ScaleInputKind::unbind, 0}), "queue mixed inputs");
        bridge.OnResetAccepted(hold);
        const auto batch = bridge.Refresh(now, true);
        Require(!batch.restarted && batch.size == 2 && batch.events[0].kind == ScaleInputKind::step
            && batch.events[1].kind == ScaleInputKind::unbind, "only nudges are removed from the live lease");
    });

    test("a 120 ms poll preserves the input lease and delivers releases", [] {
        ScaleInputBridge bridge;
        using namespace std::chrono_literals;
        const auto now = ScaleInputBridge::Clock::time_point{};
        bridge.Refresh(now, true);
        Require(bridge.Submit(bridge.Current(now + 110ms), now + 110ms, ScaleInput{ ScaleInputKind::release, 1 }),
                "release is still captured after a dropped frame");
        const auto batch = bridge.Refresh(now + 120ms, true);
        Require(!batch.restarted && batch.size == 1 && batch.events[0].kind == ScaleInputKind::release,
                "keep the held state synchronized with the input route");
    });

    std::cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
