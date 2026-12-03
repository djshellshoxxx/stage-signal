#include "App/AnalysisWorker.h"
#include <algorithm>

namespace ss::app {

bool AnalysisWorker::ensurePrepared(const AudioBlockView& v) {
    const bool newFormat = !havePrepared_ || v.rateHz != preparedRate_ || v.channels != preparedCh_ || v.generation != preparedGen_;
    if (!newFormat && !(v.flags & kAudioDiscontinuity)) return true;
    if (newFormat && !analyzer_.prepare(v.rateHz, v.channels).ok()) { havePrepared_ = false; return false; }

    // A capture gap resets the delay line while the raw analyzer handles its own discontinuity.
    ss::dynamics::DynamicsConfig cfg;
    cfg.sampleRateHz = v.rateHz; cfg.inChannels = v.channels; cfg.monoToStereo = false;
    cfg.truePeakLimiter = newFormat ? truePeakLimiter_.load(std::memory_order_relaxed) : preparedTruePeak_;
    auto info = dyn_.prepare(cfg);
    if (!info.ok()) { havePrepared_ = false; return false; }
    outCh_ = info.value().outChannels;
    out_.resize(std::size_t(1024) * std::max<std::uint32_t>(outCh_, 2));        // ingress slots are <= 1024 frames
    processingDelayFrames_ = info.value().processingDelaySamples;
    paddingFrames_ = processingDelayFrames_;
    processedDiscontinuity_ = true;
    preparedRate_ = v.rateHz; preparedCh_ = v.channels; preparedGen_ = v.generation;
    preparedTruePeak_ = cfg.truePeakLimiter;
    havePrepared_ = true;
    return true;
}

void AnalysisWorker::processDynamics(const AudioBlockView& raw) {
    const std::size_t need = std::size_t(raw.frames) * outCh_;
    if (need > out_.size() || !dyn_.process(raw.interleaved, out_.data(), raw.frames)) return;

    const auto skipped = std::min(paddingFrames_, raw.frames);
    paddingFrames_ -= skipped;
    if (skipped == raw.frames) return;
    const auto rewind = processingDelayFrames_ - skipped;
    if (raw.firstSampleIndex < rewind) return;

    const auto frames = raw.frames - skipped;
    const auto* samples = out_.data() + std::size_t(skipped) * outCh_;
    const Ns rewindNs = samplesToNs(rewind, raw.rateHz);
    std::uint32_t flags = 0;
    Ns captureNs = 0;
    if ((raw.flags & kAudioTimestampValid) && raw.captureNs >= rewindNs && raw.captureNs <= clock_.nowMonotonic()) {
        captureNs = raw.captureNs - rewindNs;
        flags |= kAudioTimestampValid;
    }
    if (processedDiscontinuity_) flags |= kAudioDiscontinuity;
    if (std::all_of(samples, samples + std::size_t(frames) * outCh_, [](float sample) { return sample == 0.f; }))
        flags |= kAudioSilent;
    const AudioBlockView processed{samples, frames, outCh_, raw.rateHz, raw.firstSampleIndex - rewind, captureNs, flags, raw.generation};
    for (auto* consumer : consumers_) consumer->onProcessedBlock(processed, raw);
    processedDiscontinuity_ = false;
}

std::size_t AnalysisWorker::step() {
    std::size_t n = 0;
    AudioBlockView v;
    std::uint32_t slot = 0;
    while (in_.pop(v, slot)) {
        ++n;
        if (ensurePrepared(v)) {
            analyzer_.process(v);
            // Dynamics sees the raw capture; its output feeds recording/broadcast only (never the host bus).
            processDynamics(v);
        }
        in_.release(slot);
        lastBlockNs_.store(clock_.nowMonotonic(), std::memory_order_relaxed);
        blocks_.fetch_add(1, std::memory_order_relaxed);
    }
    if (n && havePrepared_) {
        const ss::FeatureSnapshot fs = analyzer_.snapshot();       // consumes the analyser's onset latch
        if (fs.onsetFired) onsets_.fetch_add(1, std::memory_order_relaxed);
        features_.publish(fs);
        ss::render::AudioVisualInput av;
        analyzer_.copySpectrum(av.spectrum);
        analyzer_.copyWaveform(av.waveform);
        visual_.publish(av);
    }
    return n;
}

ss::dynamics::DynamicsTelemetry AnalysisWorker::dynamicsTelemetry() const { return dyn_.telemetry(); }

}  // namespace ss::app
