#include "App/RenderHost.h"
#include <algorithm>
#include <chrono>
#include <cstring>

namespace ss::app {

namespace {
// 25% multiply toward the tint colour. Only darkens a little (premultiplied alpha stays valid); no allocation.
void applyTint(PixelBuffer& p, std::uint32_t tint) {
    const int tr = (tint >> 16) & 255, tg = (tint >> 8) & 255, tb = tint & 255;
    const int mr = 192 + (tr * 64) / 255, mg = 192 + (tg * 64) / 255, mb = 192 + (tb * 64) / 255;   // 192..256 of 256
    std::uint8_t* d = p.rgba.data();
    for (std::size_t i = 0, n = p.rgba.size(); i + 3 < n; i += 4) {
        d[i] = static_cast<std::uint8_t>((d[i] * mr) >> 8);
        d[i + 1] = static_cast<std::uint8_t>((d[i + 1] * mg) >> 8);
        d[i + 2] = static_cast<std::uint8_t>((d[i + 2] * mb) >> 8);
    }
}
}  // namespace

RenderHost::RenderHost(const ss::IClock& clock, BlackoutLatch& latch, const LatestShared<ss::show::ShowSnapshot>& show,
                       const LatestShared<SceneTable>& scenes, const ss::LatestMailbox<ss::FeatureSnapshot>& features,
                       const ss::LatestMailbox<ss::render::AudioVisualInput>& visual)
    : clock_(clock), latch_(latch), show_(show), scenes_(scenes), features_(features), visual_(visual) {}

void RenderHost::setOutputs(std::vector<OutputSpec> specs) {
    // Fresh compositors start empty and inherit only the latest applicable request, as before.
    std::lock_guard<std::mutex> textGuard(textPublishMutex_);
    auto next = std::make_shared<OutputText>();
    for (const auto& spec : specs) {
        const bool applies = latestText_ && (latestText_->target == kAllOutputs || latestText_->target == spec.id);
        next->emplace(spec.id, applies ? latestText_ : nullptr);
    }
    if (latestText_) textSeqFloor_ = latestText_->seq;
    std::lock_guard<std::mutex> g(stageMutex_);
    text_.publish(std::move(next));
    staged_ = std::move(specs);
    haveStaged_ = true;
}

void RenderHost::publishText(std::shared_ptr<const TextRequest> request) {
    std::lock_guard<std::mutex> g(textPublishMutex_);
    if (request && request->seq <= textSeqFloor_) return;
    if (!request && latestText_) textSeqFloor_ = latestText_->seq;
    if (!request || !latestText_ || request->seq > latestText_->seq) latestText_ = request;
    const auto current = text_.get();
    if (!current) return;  // setOutputs applies the latest request on the first configuration
    auto next = std::make_shared<OutputText>(*current);
    for (auto& [id, pending] : *next) {
        if (request && request->target != kAllOutputs && request->target != id) continue;
        if (!request || !pending || request->seq > pending->seq) pending = request;
    }
    text_.publish(std::move(next));
}

void RenderHost::setPolicies(std::vector<OutputPolicyEntry> entries) {
    {
        std::lock_guard<std::mutex> g(policyMutex_);
        policies_ = std::move(entries);
    }
    policyVersion_.fetch_add(1, std::memory_order_release);
}

// RENDER thread, once per policy change (allocates here, not per frame).
void RenderHost::applyPolicies() {
    const std::uint64_t v = policyVersion_.load(std::memory_order_acquire);
    if (v == appliedPolicyVersion_) return;
    {
        std::lock_guard<std::mutex> g(policyMutex_);
        activePolicies_ = policies_;
    }
    appliedPolicyVersion_ = v;
    std::vector<std::shared_ptr<OutputRender>> outs;
    { std::lock_guard<std::mutex> g(mapMutex_); outs = outputs_; }
    for (auto& o : outs) {
        ss::compose::CompositorConfig cfg = o->comp.config();
        cfg.policy = ss::compose::OutputPolicy{};
        for (const auto& e : activePolicies_) if (e.id == o->spec.id) cfg.policy = e.policy;
        o->comp.setConfig(cfg);
    }
}

std::shared_ptr<const RenderHost::OutputText> RenderHost::applyStaged() {
    std::vector<OutputSpec> specs;
    std::shared_ptr<const OutputText> text;
    {
        std::lock_guard<std::mutex> g(stageMutex_);
        // Capture pending text and its matching output configuration at the same frame boundary.
        text = text_.get();
        if (!haveStaged_) return text;
        specs = std::move(staged_);
        haveStaged_ = false;
    }
    std::vector<std::shared_ptr<OutputRender>> next;
    for (const auto& s : specs) {
        auto o = std::make_shared<OutputRender>();
        o->spec = s;
        if (!o->comp.prepare(s.width, s.height, 1.0f, 3, s.rotationDeg).ok()) continue;   // bad size: output stays idle/absent
        o->exchange.resize(s.width, s.height, 4);
        o->fx.prepare(s.width, s.height);
        next.push_back(std::move(o));
    }
    {
        std::lock_guard<std::mutex> g(mapMutex_);
        outputs_.swap(next);
    }
    appliedPolicyVersion_ = ~0ull;                 // new compositors: policies must be applied again
    return text;
}

void RenderHost::ensureScene(OutputRender& o, std::unique_ptr<ss::render::SceneRenderer>& r, std::uint32_t& cur,
                             std::uint32_t wantId, const SceneTable& table, PixelBuffer& frame) {
    if (cur == wantId) return;
    cur = wantId;
    r.reset();
    auto it = table.scenes.find(wantId);
    if (it == table.scenes.end()) return;
    r = ss::render::makeScene(it->second.kind);      // nullptr for Image/Gif/Video: media layer path (engine-media-record)
    if (!r) return;
    const std::uint32_t sw = std::clamp<std::uint32_t>(o.spec.width / 2, 64, 400);
    const std::uint32_t sh = std::max<std::uint32_t>(48, sw * o.spec.height / std::max<std::uint32_t>(1, o.spec.width));
    r->prepare(sw, sh, it->second.seed);
    frame = PixelBuffer(sw, sh);
}

std::size_t RenderHost::renderFrame() {
    using clk = std::chrono::steady_clock;
    const auto t0 = clk::now();
    const auto text = applyStaged();
    applyPolicies();
    const Ns now = clock_.nowMonotonic();
    const auto snap = show_.get();
    const auto table = scenes_.get();
    ss::FeatureSnapshot feat;
    const bool haveFeat = features_.read(feat);
    ss::render::AudioVisualInput av;
    const bool haveAv = visual_.read(av);

    std::vector<std::shared_ptr<OutputRender>> outs;
    { std::lock_guard<std::mutex> g(mapMutex_); outs = outputs_; }

    std::size_t published = 0;
    for (auto& op : outs) {
        OutputRender& o = *op;
        if (text) {
            const auto it = text->find(o.spec.id);
            if (it != text->end() && it->second && it->second->seq > o.textSeq) {
                const auto& request = *it->second;
                if (request.clear) o.text.clear(); else (void)o.text.publish(request.item, now);
                o.textSeq = request.seq;
            }
        }
        o.text.purgeExpired(now);
        ss::compose::FrameInputs in;
        in.nowNs = now;
        in.text = &o.text;                                          // drawn only where the output's policy allows text (REQ-A09/S05)
        if (snap) { o.overlay.tempo = snap->tempo; o.overlay.key = snap->key; }
        o.overlay.clipWarning = haveFeat && feat.inputNearFullScale;
        in.overlay = &o.overlay;
        const ss::show::OutputState* st = (snap && table) ? snap->output(o.spec.id) : nullptr;
        const bool blackout = (snap && (snap->visualBlackout || snap->emergencyBlackout)) || latch_.anyVisual();
        o.comp.setVisualBlackout(blackout);
        const bool audioIdle = snap && snap->audioIdle;        // REQ-D09: confirmed audio loss with the Idle policy
        in.idle = audioIdle || (st == nullptr || !st->hasScene);
        if (!in.idle) {
            const std::uint32_t prevA = o.idA;
            ensureScene(o, o.sceneA, o.idA, st->sceneId, *table, o.frameA);
            if (o.idA != prevA) o.sceneStartNs = now;
            const bool transitioning = st->hasFrom && st->transitionProgress < 1.0;
            if (transitioning) ensureScene(o, o.sceneB, o.idB, st->fromSceneId, *table, o.frameB);
            ss::render::SceneInput si;
            si.timeNs = now - o.sceneStartNs;
            si.dtSec = 0.0;
            si.features = haveFeat ? &feat : nullptr;
            si.audio = haveAv ? &av : nullptr;
            si.params = &st->params;
            si.seed = st->sceneSeed;
            si.strobingDisabled = snap->strobingDisabled;
            const PixelBuffer* a = nullptr;
            const std::uint32_t tint = tint_.load(std::memory_order_relaxed);
            if (o.sceneA) {
                o.sceneA->render(si, o.frameA);
                if (st->params.effectAmount[0] > 0.f)
                    ss::render::applyEffect(model::EffectKind::PrismMirror, st->params.effectAmount[0], si, o.frameA, o.fx);
                if (st->params.effectAmount[1] > 0.f)
                    ss::render::applyEffect(model::EffectKind::BloomPulse, st->params.effectAmount[1], si, o.frameA, o.fx);
                if (tint & 0x01000000u) applyTint(o.frameA, tint);
                a = &o.frameA;
            }
            if (transitioning && o.sceneB) {
                o.sceneB->render(si, o.frameB);
                if (tint & 0x01000000u) applyTint(o.frameB, tint);
                // compose: a = outgoing, b = incoming, progress 0..1
                in.scene = {&o.frameB, a, st->transition, static_cast<float>(st->transitionProgress)};
            } else {
                in.scene = {a, nullptr, st->transition, 0.f};
            }
        }
        if (layers_ && !audioIdle) layers_->fillLayers(o.spec.id, now, in);
        ss::compose::ComposedFrame f = o.comp.compose(in);
        if (!f.ok()) { dropped_.fetch_add(1, std::memory_order_relaxed); continue; }
        if (auto sf = o.exchange.acquireForWrite()) {
            if (sf->pixels.width == f.pixels->width && sf->pixels.height == f.pixels->height)
                std::memcpy(sf->pixels.rgba.data(), f.pixels->rgba.data(), f.pixels->rgba.size());
            sf->info = FrameInfo{o.spec.id, 0, ++o.sequence, now, f.blackout};
            o.exchange.publish(sf);
            ++published;
        } else {
            dropped_.fetch_add(1, std::memory_order_relaxed);
        }
        o.comp.release(f);
    }
    rendered_.fetch_add(published, std::memory_order_relaxed);
    const double ms = std::chrono::duration<double, std::milli>(clk::now() - t0).count();
    lastMs_.store(ms, std::memory_order_relaxed);
    if (ms > worstMs_.load(std::memory_order_relaxed)) worstMs_.store(ms, std::memory_order_relaxed);
    if (lastFrameNs_ != 0 && now > lastFrameNs_) {
        const double inst = 1e9 / double(now - lastFrameNs_);
        const double old = fps_.load(std::memory_order_relaxed);
        fps_.store(old <= 0.0 ? inst : old * 0.9 + inst * 0.1, std::memory_order_relaxed);
    }
    lastFrameNs_ = now;
    return published;
}

std::shared_ptr<const SharedFrame> RenderHost::latestFrame(OutputId id) const {
    std::shared_ptr<OutputRender> o;
    {
        std::lock_guard<std::mutex> g(mapMutex_);
        for (const auto& x : outputs_) if (x->spec.id == id) { o = x; break; }
    }
    return o ? o->exchange.latest() : nullptr;
}

RenderStats RenderHost::stats() const {
    RenderStats s;
    s.framesRendered = rendered_.load(); s.framesDropped = dropped_.load();
    s.fpsMeasured = fps_.load(); s.lastFrameMs = lastMs_.load(); s.worstFrameMs = worstMs_.load();
    return s;
}

}  // namespace ss::app
