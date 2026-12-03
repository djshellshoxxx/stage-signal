// Audience-output policy through the real RenderHost (no threads, fake clock): REQ-A09 per-output BPM/key labels and
// REQ-S05/S06 published text. The compositor and overlay rules themselves are covered by the core compose tests; this file
// proves the app actually feeds them.
#include <chrono>
#include <functional>
#include <cstring>
#include <thread>
#include <memory>
#include "App/AppController.h"
#include "App/RenderHost.h"
#include "App/ShellState.h"
#include "Engine/Fakes.h"
#include "Tests/SelfTest.h"
#include "UI/Live/Actions.h"
#include "UI/MediaTextPanel.h"
#include "UI/SetupPanel.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace ss::app {
namespace {
#define REQUIRE_T(c, msg) do { if (!(c)) return {false, msg}; } while (0)

struct Rig {
    ss::FakeClock clock;
    BlackoutLatch latch;
    LatestShared<ss::show::ShowSnapshot> show;
    LatestShared<SceneTable> scenes;
    ss::LatestMailbox<ss::FeatureSnapshot> features;
    ss::LatestMailbox<ss::render::AudioVisualInput> visual;
    RenderHost host;
    Rig() : host(clock, latch, show, scenes, features, visual) {
        host.setOutputs({{1, 320, 240, 0}, {2, 320, 240, 0}});
        auto snap = std::make_shared<ss::show::ShowSnapshot>();
        snap->tempo.bpm = 128.0; snap->tempo.confidence = 1.f; snap->tempo.source = ss::ValueSource::Manual;
        snap->key.tonic = 9; snap->key.minor = true; snap->key.confidence = 1.f; snap->key.source = ss::ValueSource::Manual;
        show.publish(snap);
        scenes.publish(std::make_shared<SceneTable>());
    }
    // One frame per output; returns the pixels of output `id`.
    std::vector<std::uint8_t> frame(OutputId id) {
        clock.advance(40 * ss::kNsPerMs);
        host.renderFrame();
        auto f = host.latestFrame(id);
        return f ? f->pixels.rgba : std::vector<std::uint8_t>();
    }
    void policies(bool bpmKey1, bool bpmKey2, bool text1 = true, bool text2 = true) {
        OutputPolicyEntry a; a.id = 1; a.policy.showBpmKey = bpmKey1; a.policy.showText = text1;
        OutputPolicyEntry b; b.id = 2; b.policy.showBpmKey = bpmKey2; b.policy.showText = text2;
        host.setPolicies({a, b});
    }
};

std::shared_ptr<TextRequest> textRequest(std::uint64_t seq, OutputId target, double duration = 0.0) {
    auto r = std::make_shared<TextRequest>();
    r->seq = seq; r->target = target;
    auto px = std::make_shared<ss::PixelBuffer>(64, 16);
    for (std::size_t i = 0; i < px->rgba.size(); ++i) px->rgba[i] = 255;           // opaque white block
    r->item.id = 1; r->item.utf8 = "Doors at 8"; r->item.bitmap = px; r->item.colorBitmap = true;
    r->item.x = 0.5f; r->item.y = 0.5f; r->item.size = 0.3f; r->item.fadeSec = 0.0; r->item.durationSec = duration;
    return r;
}

SelfTestResult bpmKeyPerOutput() {
    Rig r;
    r.policies(false, false);
    const auto base1 = r.frame(1), base2 = r.frame(2);
    REQUIRE_T(!base1.empty() && base1 == base2, "two identical idle outputs must render identically with the overlay off");
    r.policies(true, false);                                              // REQ-A09: enabled on output 1 only
    const auto on1 = r.frame(1), off2 = r.frame(2);
    REQUIRE_T(on1 != base1, "output 1 shows no BPM/key label although it is enabled");
    REQUIRE_T(off2 == base2, "output 2 changed although its BPM/key label is off");
    r.policies(false, false);
    REQUIRE_T(r.frame(1) == base1, "turning the label off did not restore the frame");
    // An unknown tempo and key are never drawn as numbers.
    auto none = std::make_shared<ss::show::ShowSnapshot>();
    r.show.publish(none);
    r.policies(true, true);
    REQUIRE_T(r.frame(1) == base1 && r.frame(2) == base2, "unknown tempo/key were drawn");
    return {true, "label only on the enabled output, restored when off, nothing drawn for unknown tempo/key"};
}

SelfTestResult textOnlyWhenPublishedAndTargeted() {
    Rig r;
    r.policies(false, false);
    const auto base1 = r.frame(1), base2 = r.frame(2);
    r.host.publishText(textRequest(1, 1));                                // published to output 1 only
    const auto t1 = r.frame(1), t2 = r.frame(2);
    REQUIRE_T(t1 != base1, "published text did not appear on the targeted output");
    REQUIRE_T(t2 == base2, "text appeared on an output that was not selected");
    r.host.publishText(textRequest(2, ss::kAllOutputs));                  // every output now
    REQUIRE_T(r.frame(2) != base2, "text for all outputs did not reach output 2");
    auto clear = std::make_shared<TextRequest>(); clear->seq = 3; clear->clear = true;
    r.host.publishText(clear);
    REQUIRE_T(r.frame(1) == base1 && r.frame(2) == base2, "clear did not remove the text everywhere");
    return {true, "text appears only after publish, only on the selected output, and clear removes it"};
}

SelfTestResult textPolicyAndDuration() {
    Rig r;
    r.policies(false, false, /*text1*/ false, /*text2*/ true);            // output 1 must never show text
    const auto base1 = r.frame(1), base2 = r.frame(2);
    r.host.publishText(textRequest(1, ss::kAllOutputs, /*duration*/ 1.0));
    REQUIRE_T(r.frame(1) == base1, "showText=false output drew the message");
    REQUIRE_T(r.frame(2) != base2, "showText=true output did not draw the message");
    r.clock.advance(2 * ss::kNsPerSec);                                   // past the 1 s duration
    r.frame(2);
    REQUIRE_T(r.frame(2) == base2, "timed text did not expire");
    return {true, "showText policy honoured per output, timed text expires"};
}

struct Catcher final : UiModelListener {
    std::vector<ActionOutcome> actions;
    void uiActionOutcome(const ActionOutcome& o) override { actions.push_back(o); }
    void uiCommandOutcome(const CommandOutcome&) override {}
};

SelfTestResult toggleThroughController() {
    // The Setup tab sends ToggleOverlayBpmKey. Before this module nothing handled it, so the toggle did nothing at all.
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false; cfg.useSampleShow = true;
    AppController c(makeFakeAdapterSet(false), cfg);
    Catcher cat;
    c.ui().addListener(&cat);
    if (!c.start().ok()) return {false, "start"};
    auto send = [&](OutputId target, double value, ActionOutcome* out) {
        ss::Action a; a.actionId = ss::id(ss::ActionId::ToggleOverlayBpmKey); a.source = ss::ActionSource::Ui; a.value = value; a.target = target;
        const std::size_t before = cat.actions.size();
        c.ui().submitAction(a);
        for (int i = 0; i < 400; ++i) {
            c.ui().poll();
            for (std::size_t k = before; k < cat.actions.size(); ++k)
                if (cat.actions[k].actionId == a.actionId) { *out = cat.actions[k]; return true; }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    ActionOutcome on, all, bad;
    const bool gotOn = send(kPrimaryOutput, 1.0, &on), gotAll = gotOn && send(kAllOutputs, 0.0, &all), gotBad = gotAll && send(99, 1.0, &bad);
    c.ui().removeListener(&cat);
    c.stop();
    REQUIRE_T(gotOn && gotAll && gotBad, "no outcome delivered for ToggleOverlayBpmKey");
    REQUIRE_T(on.accepted, "ToggleOverlayBpmKey on the primary output was rejected: " + on.reason);
    REQUIRE_T(all.accepted, "ToggleOverlayBpmKey for all outputs was rejected: " + all.reason);
    REQUIRE_T(!bad.accepted, "ToggleOverlayBpmKey for an output that does not exist was accepted");
    return {true, "toggle accepted for one output and for all, refused for an unknown output"};
}

// ---- operator controls: audio-loss policy, true-peak limiter opt-in, text options ------------------------------------------
struct CommandCatcher final : UiModelListener {
    std::vector<CommandOutcome> commands;
    void uiActionOutcome(const ActionOutcome&) override {}
    void uiCommandOutcome(const CommandOutcome& o) override { commands.push_back(o); }
};

bool waitPoll(AppController& c, const std::function<bool()>& done, int ms) {
    for (int t = 0; t < ms; t += 10) { c.ui().poll(); if (done()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    c.ui().poll();
    return done();
}

ss::model::ShowDocument overlayDocument(const std::string& name, bool first, bool second) {
    ss::model::ShowDocument d;
    d.name = name;
    d.uuid = "00000000-0000-4000-8000-000000000009";
    ss::model::SceneDef scene;
    scene.id = 1; scene.name = "Black field"; scene.kind = ss::model::SceneKind::ColorField;
    scene.params.brightness = 0.f;                   // any visible pixels must come from the BPM/key overlay
    d.scenes.push_back(scene);
    d.outputs[0].width = 320; d.outputs[0].height = 240; d.outputs[0].showBpmKey = first;
    auto other = d.outputs[0]; other.id = 2; other.label = "Second"; other.kind = RouteKind::Independent;
    other.showBpmKey = second; d.outputs.push_back(other);
    d.overrides.tempoActive = true; d.overrides.bpm = 128.0;
    d.overrides.keyActive = true; d.overrides.tonic = 9; d.overrides.keyMinor = true;
    d.strobingDisabled = true;
    return d;
}

bool selectIndependentBlackField(AppController& c, const std::string& name) {
    // Independent outputs intentionally start idle and do not follow the primary Auto scene. Wait for the
    // newly installed empty root before submitting, because installing a show clears the previous action queue.
    if (!waitPoll(c, [&] {
        const auto s = c.ui().snapshot();
        const auto* output = s ? s->show.output(2) : nullptr;
        return s && s->showFile.name == name && output && !output->hasScene;
    }, 4000)) return false;
    ss::Action select;
    select.actionId = ss::id(ss::ActionId::SceneSelect); select.source = ss::ActionSource::Ui;
    select.target = 2; select.fixtureId = 1;
    if (!c.ui().submitAction(select).result.queued) return false;
    if (!waitPoll(c, [&] {
        const auto s = c.ui().snapshot();
        const auto* output = s ? s->show.output(2) : nullptr;
        return output && output->hasScene && output->sceneId == 1;
    }, 4000)) return false;
    // Retire any idle frame that was already in flight when CONTROL published the scene.
    const auto afterSelection = c.clock().nowMonotonic();
    return waitPoll(c, [&] {
        const auto a = c.ui().latestFrame(1), b = c.ui().latestFrame(2);
        return a && b && a->info.producedNs > afterSelection && b->info.producedNs > afterSelection;
    }, 4000);
}

bool overlayStateMatches(AppController& c, const std::string& name, bool first, bool second) {
    const auto s = c.ui().snapshot();
    if (!s || s->showFile.name != name || !s->show.tempo.valid() || !s->show.key.valid()) return false;
    for (OutputId id : {OutputId{1}, OutputId{2}}) {
        const bool expected = id == 1 ? first : second;
        const auto* state = s->show.output(id);
        if (!state || !state->hasScene || state->sceneId != 1 || state->params.brightness != 0.f || state->showBpmKey != expected) return false;
        bool found = false;
        for (const auto& output : s->outputs) if (output.id == id) { found = true; if (output.showBpmKey != expected) return false; }
        if (!found) return false;
        const auto f = c.ui().latestFrame(id);
        if (!f || f->pixels.width != 320 || f->pixels.height != 240 || f->pixels.rgba.empty()) return false;
        bool visible = false;
        for (std::size_t p = 0; p + 3 < f->pixels.rgba.size(); p += 4)
            if (f->pixels.rgba[p] || f->pixels.rgba[p + 1] || f->pixels.rgba[p + 2]) { visible = true; break; }
        if (visible != expected) return false;
    }
    return true;
}

SelfTestResult overlayEditsTravelWithState() {
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false;
    std::string blob;
    {
        AppController a(makeFakeAdapterSet(false), cfg);
        REQUIRE_T(a.start().ok(), "start original controller");
        REQUIRE_T(a.loadShow(overlayDocument("Overlay saved", false, false)).ok(), "load overlay show");
        REQUIRE_T(selectIndependentBlackField(a, "Overlay saved"), "select independent scene after load");
        REQUIRE_T(waitPoll(a, [&] { return overlayStateMatches(a, "Overlay saved", false, false); }, 4000), "initial overlay state did not reach both rendered outputs");
        ss::Action action;
        action.actionId = ss::id(ss::ActionId::ToggleOverlayBpmKey); action.source = ss::ActionSource::Ui;
        action.target = 2; action.value = 1.0;
        REQUIRE_T(a.ui().submitAction(action).result.queued, "queue targeted overlay edit");
        REQUIRE_T(waitPoll(a, [&] { return overlayStateMatches(a, "Overlay saved", false, true); }, 4000), "targeted overlay edit did not reach snapshot and rendered pixels");
        const auto encoded = a.getStateBlob();
        REQUIRE_T(encoded.ok(), "save plugin state");
        blob = encoded.value();
        const auto decoded = decodeStateBlob(blob.data(), blob.size());
        REQUIRE_T(decoded.ok(), "decode plugin state");
        REQUIRE_T(decoded.value().doc.outputs.size() == 2 && !decoded.value().doc.outputs[0].showBpmKey && decoded.value().doc.outputs[1].showBpmKey,
                  "plugin state did not preserve the per-output overlay edit");
        a.stop();
    }
    AppController restored(makeFakeAdapterSet(false), cfg);
    REQUIRE_T(restored.setStateBlob(blob.data(), blob.size()).ok(), "stage restored plugin state");
    REQUIRE_T(restored.start().ok(), "start restored controller");
    REQUIRE_T(selectIndependentBlackField(restored, "Overlay saved"), "select independent scene after restore");
    const bool ok = waitPoll(restored, [&] { return overlayStateMatches(restored, "Overlay saved", false, true); }, 4000);
    restored.stop();
    REQUIRE_T(ok, "restored overlay state did not reach snapshots and rendered pixels");
    return {true, "targeted overlay edit persists through plugin state and restores UI readback and rendered labels"};
}

SelfTestResult showReloadReplacesOutputPolicies() {
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false;
    AppController c(makeFakeAdapterSet(false), cfg);
    REQUIRE_T(c.start().ok(), "start");
    auto current = overlayDocument("Overlay A", true, false);
    REQUIRE_T(c.loadShow(current).ok(), "load first show");
    REQUIRE_T(selectIndependentBlackField(c, current.name), "select independent scene in first show");
    REQUIRE_T(waitPoll(c, [&] { return overlayStateMatches(c, current.name, true, false); }, 4000), "first show policies did not reach rendered outputs");
    // Reuse the same logical IDs. Route count cannot identify whether a different show was loaded.
    current = overlayDocument("Overlay B", false, true);
    REQUIRE_T(c.loadShow(current).ok(), "load second show");
    REQUIRE_T(selectIndependentBlackField(c, current.name), "select independent scene in second show");
    REQUIRE_T(waitPoll(c, [&] { return overlayStateMatches(c, current.name, false, true); }, 4000), "reloaded show retained the previous output policies");
    for (bool chained : {false, true}) {
        auto invalid = current;
        invalid.name = "Must not replace active show";
        if (chained) {
            invalid.outputs[1].kind = RouteKind::Duplicate; invalid.outputs[1].duplicateOf = 1;
            auto third = invalid.outputs[1]; third.id = 3; third.duplicateOf = 2; invalid.outputs.push_back(third);
        } else invalid.outputs[0].id = 1002;           // reserved desktop router range
        REQUIRE_T(!c.loadShow(invalid).ok(), "desktop accepted an unrepresentable route");
        StateBlobContent state; state.doc = invalid;
        const auto encoded = encodeStateBlob(state);
        REQUIRE_T(encoded.ok(), "prepare core-valid unsupported desktop state");
        REQUIRE_T(!c.setStateBlob(encoded.value().data(), encoded.value().size()).ok(), "plugin state accepted an unrepresentable route");
        REQUIRE_T(waitPoll(c, [&] {
            const auto s = c.ui().snapshot();
            return s && s->showFile.error.find("saved plugin state could not be used") != std::string::npos;
        }, 1000), "unsupported plugin state did not report an operator-visible error");
        const auto blob = c.getStateBlob();
        REQUIRE_T(blob.ok(), "read preserved state");
        const auto preserved = decodeStateBlob(blob.value().data(), blob.value().size());
        REQUIRE_T(preserved.ok() && preserved.value().doc.name == current.name && preserved.value().doc.outputs.size() == 2,
                  "rejected load replaced the active document");
        REQUIRE_T(waitPoll(c, [&] { return overlayStateMatches(c, current.name, false, true); }, 1000), "rejected load changed UI or render policies");
    }
    c.stop();
    return {true, "reload replaces policies for reused output IDs; unsupported direct and plugin loads preserve the active show"};
}

SelfTestResult prefsAreValidated() {
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false;
    AppController c(makeFakeAdapterSet(false), cfg);
    CommandCatcher cat;
    c.ui().addListener(&cat);
    if (!c.start().ok()) return {false, "start"};
    auto send = [&](const char* key, const char* value, bool* accepted) {
        AppCommand cmd; cmd.kind = AppCommandKind::SetPref; cmd.text = key; cmd.text2 = value;
        std::uint64_t id = 0;
        if (!c.ui().postCommand(cmd, &id)) return false;
        return waitPoll(c, [&] { for (const auto& o : cat.commands) if (o.correlationId == id) { *accepted = o.ok; return true; } return false; }, 3000);
    };
    struct Row { const char* key; const char* value; bool expect; };
    const Row rows[] = {
        {"audio.losspolicy", "idle", true}, {"audio.losspolicy", "continue", true}, {"audio.losspolicy", "bogus", false}, {"audio.losspolicy", "", false},
        {"dynamics.truepeak", "1", true}, {"dynamics.truepeak", "yes", false},
        {"text.duration", "0", true}, {"text.duration", "10", true}, {"text.duration", "0.05", false}, {"text.duration", "5000", false}, {"text.duration", "abc", false},
        {"text.duration", "nan", false}, {"text.fade", "0.5", true}, {"text.fade", "-1", false}, {"text.scroll", "1", true}, {"text.scroll", "2", false},
        {"text.y", "0.9", true}, {"text.y", "1.5", false}, {"text.size", "0.2", true}, {"text.size", "0", false},
        {"streamkey.secret", "x", false}, {"broadcast.host", "evil", false}};
    std::string bad;
    for (const auto& r : rows) {
        bool accepted = !r.expect;
        if (!send(r.key, r.value, &accepted)) { bad = std::string("no outcome for ") + r.key; break; }
        if (accepted != r.expect) { bad = std::string(r.key) + "=" + r.value + (r.expect ? " was refused" : " was accepted"); break; }
    }
    const std::string lossPref = c.pref("audio.losspolicy");      // last accepted value is "continue"
    const std::string rejectedStaysOut = c.pref("text.size");     // "0" was refused, so the earlier 0.2 stays
    c.ui().removeListener(&cat);
    c.stop();
    if (!bad.empty()) return {false, bad};
    if (lossPref != "continue") return {false, "refused value replaced a saved preference (audio.losspolicy=" + lossPref + ")"};
    if (rejectedStaysOut != "0.2") return {false, "refused value replaced a saved preference (text.size=" + rejectedStaysOut + ")"};
    return {true, "22 values checked: allowed ones accepted, out-of-range, malformed and unknown keys refused, refusals change nothing"};
}

SelfTestResult operatorControlsWritePrefs() {
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false;
    AppController c(makeFakeAdapterSet(false), cfg);
    if (!c.start().ok()) return {false, "start"};
    if (!waitPoll(c, [&] { return c.ui().snapshot() != nullptr; }, 3000)) return {false, "no snapshot"};
    SetupPanel setup(c.ui());
    setup.setBounds(0, 0, 800, 456);
    MediaTextPanel media(c.ui());
    media.setBounds(0, 0, 800, 456);
    c.ui().poll();
    auto* loss = dynamic_cast<juce::ComboBox*>(uikit::findById(&setup, "setup.audio.losspolicy"));
    auto* tp = dynamic_cast<juce::Button*>(uikit::findById(&setup, "setup.audio.truepeak"));
    auto* dur = dynamic_cast<juce::ComboBox*>(uikit::findById(&media, "text.duration"));
    auto* fade = dynamic_cast<juce::ComboBox*>(uikit::findById(&media, "text.fade"));
    auto* scroll = dynamic_cast<juce::Button*>(uikit::findById(&media, "text.scroll"));
    if (!loss || !tp || !dur || !fade || !scroll) return {false, "an operator control is missing"};
    if (!loss->isEnabled() || !tp->isEnabled() || !dur->isEnabled()) return {false, "a control is disabled"};
    loss->setSelectedId(2, juce::sendNotificationSync);
    tp->setToggleState(true, juce::dontSendNotification); if (tp->onClick) tp->onClick();
    dur->setSelectedId(3, juce::sendNotificationSync);       // 10 seconds
    fade->setSelectedId(4, juce::sendNotificationSync);      // 2 s
    scroll->setToggleState(true, juce::dontSendNotification); if (scroll->onClick) scroll->onClick();
    const bool saved = waitPoll(c, [&] {
        return c.pref("audio.losspolicy") == "idle" && c.pref("dynamics.truepeak") == "1" && c.pref("text.duration") == "10" &&
               c.pref("text.fade") == "2" && c.pref("text.scroll") == "1";
    }, 3000);
    c.stop();
    return saved ? SelfTestResult{true, "audio-loss policy, true-peak opt-in and the three text options reach the saved preferences"}
                 : SelfTestResult{false, "a control did not reach the saved preferences"};
}

SelfTestResult textClearHonoursTarget() {
    Catcher cat;
    AppConfig cfg; cfg.headless = true; cfg.startAudio = false;
    AppController c(makeFakeAdapterSet(false), cfg);
    c.ui().addListener(&cat);
    REQUIRE_T(c.start().ok(), "start text routing controller");
    REQUIRE_T(c.loadShow(overlayDocument("Text clear targets", false, false)).ok(), "load text routing show");
    REQUIRE_T(selectIndependentBlackField(c, "Text clear targets"), "select independent black scene");
    REQUIRE_T(waitPoll(c, [&] { return overlayStateMatches(c, "Text clear targets", false, false); }, 4000), "black scene baseline");

    auto pixelsMatch = [&](bool first, bool second, Ns after) {
        const auto snapshot = c.ui().snapshot();
        for (OutputId id : {OutputId{1}, OutputId{2}}) {
            const auto* state = snapshot ? snapshot->show.output(id) : nullptr;
            if (!state || !state->hasScene || state->sceneId != 1 || state->params.brightness > 0.f || state->showBpmKey) return false;
            const auto frame = c.ui().latestFrame(id);
            if (!frame || frame->info.producedNs <= after || frame->pixels.rgba.empty()) return false;
            bool visible = false;
            for (std::size_t p = 0; p + 3 < frame->pixels.rgba.size(); p += 4)
                if (frame->pixels.rgba[p] || frame->pixels.rgba[p + 1] || frame->pixels.rgba[p + 2]) { visible = true; break; }
            if (visible != (id == 1 ? first : second)) return false;
        }
        return true;
    };
    auto publish = [&] {
        TextOptions options; options.fadeSec = 0.0;
        if (!c.media().setTextBanner("Keep this message", options, kAllOutputs, 320, 240).ok()) return false;
        return waitPoll(c, [&] { return pixelsMatch(true, true, 0); }, 4000);
    };
    auto clear = [&](OutputId target, bool accepted) {
        ss::Action action; action.actionId = ss::id(ss::ActionId::TextClear);
        action.source = ss::ActionSource::Ui; action.target = target;
        const auto ticket = c.ui().submitAction(action);
        if (!ticket.result.queued) return false;
        return waitPoll(c, [&] {
            for (const auto& outcome : cat.actions)
                if (outcome.correlationId == ticket.correlationId) return outcome.accepted == accepted;
            return false;
        }, 4000);
    };

    REQUIRE_T(publish(), "publish a banner to both outputs before targeted clear");
    REQUIRE_T(clear(2, true), "targeted TextClear was not accepted");
    auto after = c.clock().nowMonotonic();
    REQUIRE_T(waitPoll(c, [&] { return pixelsMatch(true, false, after); }, 4000), "TextClear for output 2 changed output 1 or left output 2 visible");
    REQUIRE_T(publish(), "republish banners before invalid clear");
    REQUIRE_T(clear(99, false), "unknown TextClear target was accepted");
    after = c.clock().nowMonotonic();
    REQUIRE_T(waitPoll(c, [&] { return pixelsMatch(true, true, after); }, 4000), "invalid TextClear changed a rendered output");

    ss::Action select; select.actionId = ss::id(ss::ActionId::SelectOutput); select.source = ss::ActionSource::Ui; select.value = 2.0;
    REQUIRE_T(c.ui().submitAction(select).result.queued, "queue output selection");
    REQUIRE_T(waitPoll(c, [&] { return c.ui().snapshot()->show.selectedOutput == 2; }, 4000), "select output 2 for operator clear");
    MediaTextPanel panel(c.ui());
    juce::Button* button = nullptr;
    for (auto* child : panel.getChildren())
        if (auto* candidate = dynamic_cast<juce::Button*>(child); candidate && candidate->getButtonText() == "Clear published") button = candidate;
    REQUIRE_T(button && button->onClick, "find Clear published control");
    button->onClick();
    after = c.clock().nowMonotonic();
    REQUIRE_T(waitPoll(c, [&] { return pixelsMatch(true, false, after); }, 4000), "operator clear did not preserve the unselected output");
    REQUIRE_T(clear(kAllOutputs, true), "all-output clear was not accepted");
    after = c.clock().nowMonotonic();
    REQUIRE_T(waitPoll(c, [&] { return pixelsMatch(false, false, after); }, 4000), "all-output clear left a published banner");
    c.ui().removeListener(&cat);
    c.stop();
    return {true, "targeted action and operator clear preserve the other output; invalid targets change nothing; all-output clear works"};
}
}  // namespace

void registerAudienceSelfTests(SelfTestRegistry& r) {
    r.add("audience: REQ-A09 BPM and key label only where enabled", bpmKeyPerOutput);
    r.add("audience: REQ-S05 text only when published and only on the selected output", textOnlyWhenPublishedAndTargeted);
    r.add("audience: REQ-S06 showText policy and timed expiry", textPolicyAndDuration);
    r.add("audience: ToggleOverlayBpmKey reaches the router", toggleThroughController);
    r.add("audience: REQ-A09 overlay edits persist and restore rendered output", overlayEditsTravelWithState);
    r.add("audience: show reload replaces policies and rejected routes preserve state", showReloadReplacesOutputPolicies);
    r.add("audience: SetPref validates policy, limiter and text options", prefsAreValidated);
    r.add("audience: operator controls write the saved preferences", operatorControlsWritePrefs);
    r.add("audience: TextClear preserves unselected rendered outputs", textClearHonoursTarget);
}

}  // namespace ss::app
