#include "Tests/SelfTest.h"
#include "App/RenderHost.h"

#include <array>

namespace ss::app {
namespace {
using Pixel = std::array<std::uint8_t, 4>;
constexpr Pixel red{255, 0, 0, 255};
constexpr Pixel green{0, 255, 0, 255};

struct TextRig {
    FakeClock clock;
    BlackoutLatch latch;
    LatestShared<ss::show::ShowSnapshot> show;
    LatestShared<SceneTable> scenes;
    ss::LatestMailbox<ss::FeatureSnapshot> features;
    ss::LatestMailbox<ss::render::AudioVisualInput> visual;
    RenderHost host{clock, latch, show, scenes, features, visual};
    explicit TextRig(bool configure = true) {
        if (configure) host.setOutputs({{1, 160, 120, 0}, {2, 160, 120, 0}});
    }

    void banner(std::uint64_t seq, OutputId target, Pixel color) {
        auto req = std::make_shared<TextRequest>();
        req->seq = seq;
        req->target = target;
        auto bitmap = std::make_shared<PixelBuffer>(1, 1);
        bitmap->rgba.assign(color.begin(), color.end());
        req->item.id = 1;
        req->item.utf8 = "banner";
        req->item.bitmap = bitmap;
        req->item.colorBitmap = true;
        req->item.durationSec = 0;
        req->item.fadeSec = 0;
        host.publishText(req);
    }
    void clear(std::uint64_t seq, OutputId target) {
        auto req = std::make_shared<TextRequest>();
        req->seq = seq;
        req->target = target;
        req->clear = true;
        host.publishText(req);
    }
    Pixel center(OutputId id) {
        const auto f = host.latestFrame(id);
        if (!f || f->pixels.empty()) return {};
        const auto& p = f->pixels;
        const auto i = (p.width * (p.height / 2) + p.width / 2) * 4;
        return {p.rgba[i], p.rgba[i + 1], p.rgba[i + 2], p.rgba[i + 3]};
    }
};

SelfTestResult simultaneousTargets() {
    TextRig r;
    if (r.host.renderFrame() != 2) return {false, "missing audience frames"};
    const auto empty = r.center(1);
    r.banner(1, 1, red);
    r.banner(2, 2, green);
    r.host.renderFrame();
    if (r.center(1) != red || r.center(2) != green) return {false, "one target lost its pending banner"};
    r.clear(3, 2);
    r.clear(4, 1);
    for (int frame = 0; frame < 2; ++frame) {
        r.host.renderFrame();
        if (r.center(1) != empty || r.center(2) != empty) return {false, "a target kept its cleared banner"};
    }
    return {true, "both targeted publishes and clears survive a shared frame interval"};
}

SelfTestResult allAndTargetOrdering() {
    TextRig r;
    if (r.host.renderFrame() != 2) return {false, "missing audience frames"};
    const auto empty = r.center(1);
    r.banner(1, kAllOutputs, red);
    r.clear(2, 2);
    r.host.renderFrame();
    if (r.center(1) != red || r.center(2) != empty) return {false, "targeted clear displaced the global publish"};
    r.clear(3, kAllOutputs);
    r.banner(4, 2, green);
    r.host.renderFrame();
    if (r.center(1) != empty || r.center(2) != green) return {false, "targeted publish displaced the global clear"};
    r.banner(5, 1, red);
    r.banner(6, kAllOutputs, green);
    r.host.renderFrame();
    if (r.center(1) != green || r.center(2) != green) return {false, "global publish did not supersede the target"};
    r.banner(8, 2, green);
    r.banner(7, kAllOutputs, red);  // an earlier producer completes delivery later
    r.host.renderFrame();
    if (r.center(1) != red || r.center(2) != green) return {false, "older global request overrode a newer target"};
    r.clear(10, 2);
    r.banner(9, 2, red);
    r.host.renderFrame();
    if (r.center(2) != empty) return {false, "older target resurrected a cleared banner"};
    return {true, "global and targeted requests take effect in sequence order"};
}

SelfTestResult reconfiguredTargets() {
    TextRig r(false);
    r.banner(1, 1, red);
    r.host.setOutputs({{1, 160, 120, 0}, {2, 160, 120, 0}});
    if (r.host.renderFrame() != 2 || r.center(1) != red) return {false, "preconfiguration publish lost"};
    const auto empty = r.center(2);
    r.clear(3, 1);
    r.banner(4, 2, green);
    r.host.setOutputs({{1, 160, 120, 0}, {2, 160, 120, 0}, {3, 160, 120, 0}});
    r.host.renderFrame();
    if (r.center(1) != empty || r.center(2) != green || r.center(3) != empty)
        return {false, "reconfiguration replayed text outside the latest request's target"};
    r.banner(2, 1, red);  // delayed publisher from the old configuration
    r.host.renderFrame();
    if (r.center(1) != empty) return {false, "a stale publish resurrected cleared text after reconfiguration"};
    return {true, "fresh outputs inherit the latest applicable banner and reject superseded requests"};
}
}  // namespace

void registerRenderTextSelfTests(SelfTestRegistry& r) {
    r.add("render-text: pending changes on two outputs", simultaneousTargets);
    r.add("render-text: global and targeted ordering", allAndTargetOrdering);
    r.add("render-text: reconfigured outputs and stale publishes", reconfiguredTargets);
}
}  // namespace ss::app
