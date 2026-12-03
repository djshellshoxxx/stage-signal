#include <limits>
#include "rig.hpp"
using namespace sst;

namespace {
model::ShowDocument overlayShow() {
    auto d = mkDoc(3);
    model::OutputDef independent; independent.id = 2; independent.kind = RouteKind::Independent;
    model::OutputDef duplicate; duplicate.id = 3; duplicate.kind = RouteKind::Duplicate; duplicate.duplicateOf = 1;
    d.outputs.push_back(independent);
    d.outputs.push_back(duplicate);
    return d;
}
}

TEST_CASE("REQ-A09: overlay edits persist per logical output without changing duplicate source") {
    Rig r(overlayShow());
    const auto before = r.snap.revision;
    REQUIRE(r.actNow(ActionId::ToggleOverlayBpmKey, 1.0, 3).accepted);
    auto saved = r.eng.document();
    CHECK_FALSE(saved.outputs[0].showBpmKey);
    CHECK_FALSE(saved.outputs[1].showBpmKey);
    CHECK(saved.outputs[2].showBpmKey);
    CHECK_FALSE(r.snap.output(1)->showBpmKey);
    CHECK(r.snap.output(3)->showBpmKey);
    CHECK(r.snap.revision > before);
    Rig restored(saved);
    CHECK(restored.eng.document().outputs[2].showBpmKey);
    CHECK(restored.snap.output(3)->showBpmKey);
    REQUIRE(r.actNow(ActionId::ToggleOverlayBpmKey, 1.0).accepted);
    for (const auto& output : r.eng.document().outputs) CHECK(output.showBpmKey);
    REQUIRE(r.actNow(ActionId::ToggleOverlayBpmKey, 0.0, 2).accepted);
    saved = r.eng.document();
    CHECK(saved.outputs[0].showBpmKey);
    CHECK_FALSE(saved.outputs[1].showBpmKey);
    CHECK(saved.outputs[2].showBpmKey);
}

TEST_CASE("REQ-A09: invalid overlay requests preserve the document and revision") {
    Rig r(overlayShow());
    REQUIRE(r.actNow(ActionId::ToggleOverlayBpmKey, 1.0, 1).accepted);
    const auto revision = r.snap.revision;
    for (double value : {-1.0, 1.01, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        CHECK_FALSE(r.actNow(ActionId::ToggleOverlayBpmKey, value, 1).accepted);
    CHECK_FALSE(r.actNow(ActionId::ToggleOverlayBpmKey, 0.0, 999).accepted);
    CHECK(r.snap.revision == revision);
    CHECK(r.eng.document().outputs[0].showBpmKey);
    CHECK_FALSE(r.eng.document().outputs[1].showBpmKey);
}

TEST_CASE("REQ-A09: overlay edits follow the scheduled trigger and reject stale revisions") {
    Rig r(overlayShow());
    REQUIRE(r.act(ActionId::ToggleOverlayBpmKey, 1.0, 1, TriggerKind::AtTime, msToNs(500)).accepted);
    r.step(msToNs(499));
    CHECK_FALSE(r.eng.document().outputs[0].showBpmKey);
    r.step(msToNs(1));
    CHECK(r.eng.document().outputs[0].showBpmKey);
    CHECK_FALSE(r.act(ActionId::ToggleOverlayBpmKey, 0.0, 1, TriggerKind::Immediate, 0, r.snap.revision + 1).accepted);
}

TEST_CASE("REQ-D03 IF-02: output selection rejects numeric overflow before converting the id") {
    Rig r(overlayShow());
    for (double value : {4294967297.0, 1e100, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        CHECK_FALSE(r.actNow(ActionId::SelectOutput, value).accepted);
    CHECK(r.snap.selectedOutput == kAllOutputs);
    REQUIRE(r.actNow(ActionId::SelectOutput, 2.0).accepted);
    CHECK(r.snap.selectedOutput == 2);
}
