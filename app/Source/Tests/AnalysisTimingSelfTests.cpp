#include "Tests/SelfTest.h"
#include "App/AnalysisWorker.h"

#include <array>
#include <cmath>

namespace ss::app {
namespace {

struct CapturedBlock {
    AudioBlockView processed, raw;
    std::vector<float> samples;
};

struct Capture final : IProcessedAudioConsumer {
    void onProcessedBlock(const AudioBlockView& processed, const AudioBlockView& raw) override {
        blocks.push_back({processed, raw, {processed.interleaved, processed.interleaved + processed.frames * processed.channels}});
        blocks.back().processed.interleaved = nullptr;
        blocks.back().raw.interleaved = nullptr;
    }
    std::vector<CapturedBlock> blocks;
};

struct Fixture {
    explicit Fixture(ITimestampMapper& mapper) : ingress(mapper, {2, 1024, 1}) {
        worker.addConsumer(&capture);
        auto params = worker.dynamics().params();
        params.bypass = true;  // dry audio still traverses the full delay line
        worker.dynamics().setParams(params);
    }

    void open(std::uint32_t rate, bool truePeak = false) {
        rateHz = rate;
        worker.setTruePeakLimiter(truePeak);
        AudioStreamFormat format;
        format.rateHz = rate;
        format.channels = 1;
        ingress.streamOpened(format);
    }

    void enqueue(const std::vector<float>& samples, Ns stamp) {
        clock.set(stamp);
        ingress.pushBlock(samples.data(), static_cast<std::uint32_t>(samples.size()), 1, rateHz, stamp);
    }

    void push(const std::vector<float>& samples, Ns stamp) {
        enqueue(samples, stamp);
        worker.step();
    }

    FakeClock clock;
    Capture capture;
    AudioIngress ingress;
    AnalysisWorker worker{ingress, clock};
    std::uint32_t rateHz = 48000;
};

SelfTestResult lookaheadTimestamps() {
    FixedLatencyTimestampMapper mapper;
    Fixture f(mapper);
    Generation lastGeneration = 0;
    for (const auto rate : {48000u, 44100u}) {
        const bool truePeak = rate == 44100;
        const Ns origin = truePeak ? secToNs(3) : secToNs(2);
        const auto delay = static_cast<std::uint32_t>(std::lround(0.005 * rate)) +
                           (truePeak ? dynamics::kTruePeakExtraDelay : 0u);
        f.open(rate, truePeak);
        f.capture.blocks.clear();
        std::uint64_t inputFrames = 0;
        for (const auto frames : std::array{73u, 91u, 128u, 64u}) {
            std::vector<float> samples(frames, 0.f);
            if (inputFrames == 0) samples[0] = 0.25f;
            f.push(samples, origin + samplesToNs(inputFrames, rate));
            inputFrames += frames;
            if (inputFrames <= delay && !f.capture.blocks.empty())
                return {false, "dynamics startup padding reached a processed consumer"};
        }
        if (f.capture.blocks.size() != 2)
            return {false, "expected two processed blocks after the delay line was primed"};

        std::uint64_t outputFrames = 0;
        for (const auto& block : f.capture.blocks) {
            const auto& proc = block.processed;
            const auto& raw = block.raw;
            const bool first = outputFrames == 0;
            if (proc.firstSampleIndex != outputFrames || proc.rateHz != rate || proc.generation != raw.generation)
                return {false, "processed block is on the wrong sample timeline"};
            // Mapping the nominal delay from a rounded input timestamp can differ by one nanosecond at 44.1 kHz.
            if (!(proc.flags & kAudioTimestampValid) || proc.captureNs > raw.captureNs ||
                std::abs(proc.captureNs - (origin + samplesToNs(outputFrames, rate))) > 1)
                return {false, "processed timestamp does not identify the captured sample"};
            if (raw.captureNs != origin + samplesToNs(raw.firstSampleIndex, rate) || !(raw.flags & kAudioSilent))
                return {false, "raw timing or silence flag changed"};
            const bool silent = !first;
            if (bool(proc.flags & kAudioDiscontinuity) != first || bool(proc.flags & kAudioSilent) != silent)
                return {false, "processed flags describe the raw block instead of the delayed content"};
            for (std::size_t i = 0; i < block.samples.size(); ++i)
                if (block.samples[i] != (first && i == 0 ? 0.25f : 0.f))
                    return {false, "the capture-origin impulse was lost or offset"};
            outputFrames += proc.frames;
        }
        if (outputFrames != inputFrames - delay)
            return {false, "processed stream lost or duplicated frames after startup"};
        const auto generation = f.capture.blocks.front().processed.generation;
        if (generation == lastGeneration) return {false, "stream reopen did not reset the processed generation"};
        lastGeneration = generation;
        FeatureSnapshot features;
        if (!f.worker.features(features) || features.sourceNs != origin + samplesToNs(inputFrames, rate))
            return {false, "input feature time moved to the delayed audio timeline"};
    }
    return {true, "sample-peak and true-peak timings track the capture impulse across split blocks and a rate change"};
}

SelfTestResult discontinuityTimestamps() {
    FixedLatencyTimestampMapper mapper;
    Fixture f(mapper);
    f.open(48000);
    const Ns origin = secToNs(2);
    const std::vector<float> oldAudio(256, 0.25f);
    for (std::uint64_t i = 0; i < 3; ++i) f.enqueue(oldAudio, origin + samplesToNs(i * 256, f.rateHz));
    if (f.ingress.stats().droppedBlocks != 1 || f.worker.step() != 2)
        return {false, "the two-slot ingress fixture did not create a real capture gap"};
    f.capture.blocks.clear();

    const std::uint64_t resumedIndex = 3 * 256;
    const Ns resumedNs = origin + samplesToNs(resumedIndex, f.rateHz);
    std::vector<float> block(128, 0.f);
    block[0] = 0.5f;
    f.push(block, resumedNs);
    if (!f.capture.blocks.empty()) return {false, "pre-gap audio escaped after the capture discontinuity"};
    f.push(std::vector<float>(128, 0.f), origin + samplesToNs(resumedIndex + 128, f.rateHz));
    if (f.capture.blocks.size() != 1) return {false, "new audio never emerged after the capture gap"};
    const auto& captured = f.capture.blocks.front();
    if (captured.processed.firstSampleIndex != resumedIndex || std::abs(captured.processed.captureNs - resumedNs) > 1 ||
        !(captured.processed.flags & kAudioDiscontinuity) || (captured.raw.flags & kAudioDiscontinuity) ||
        captured.samples.empty() || captured.samples.front() != 0.5f)
        return {false, "post-gap audio did not resume at the first new capture sample"};
    return {true, "capture gaps discard stale delayed audio and carry discontinuity to the next delivered sample"};
}

SelfTestResult invalidTimestamps() {
    UnknownTimestampMapper unknown;
    Fixture unmapped(unknown);
    unmapped.open(48000);
    unmapped.push(std::vector<float>(256, 0.f), secToNs(2));
    if (unmapped.capture.blocks.empty()) return {false, "unmapped block was not processed"};
    const auto& u = unmapped.capture.blocks.front();
    if ((u.processed.flags & kAudioTimestampValid) || u.processed.captureNs != 0 ||
        u.raw.captureNs != secToNs(2) || (u.raw.flags & kAudioTimestampValid))
        return {false, "the unmapped capture time was published as a processed timestamp"};

    FixedLatencyTimestampMapper fixed;
    Fixture early(fixed);
    early.open(48000);
    early.push(std::vector<float>(256, 0.f), msToNs(1));
    early.push(std::vector<float>(64, 0.f), msToNs(2));
    if (early.capture.blocks.size() != 2) return {false, "expected two early-clock blocks"};
    const auto& e = early.capture.blocks.back();
    if ((e.processed.flags & kAudioTimestampValid) || e.processed.captureNs != 0 ||
        e.raw.captureNs != msToNs(2) || !(e.raw.flags & kAudioTimestampValid))
        return {false, "an early capture time was treated as valid after lookahead compensation"};

    Fixture future(fixed);
    future.open(48000);
    future.push(std::vector<float>(256, 0.f), secToNs(2));
    if (future.capture.blocks.size() != 1 || !(future.capture.blocks.front().processed.flags & kAudioTimestampValid))
        return {false, "future capture fixture did not start with a valid processed block"};

    Ns now = secToNs(2);
    // After priming, 1 ms ahead is shorter than the 5 ms delay and 1 s ahead is longer.
    for (const Ns lead : {msToNs(1), secToNs(1)}) {
        now += msToNs(6);
        const Ns rawStamp = now + lead;
        future.capture.blocks.clear();
        future.enqueue(std::vector<float>(64, 0.f), rawStamp);
        future.clock.set(now);
        future.worker.step();
        if (future.capture.blocks.size() != 1) return {false, "future capture fixture produced no processed block"};
        const auto& captured = future.capture.blocks.front();
        if ((captured.processed.flags & kAudioTimestampValid) || captured.processed.captureNs != 0 ||
            captured.raw.captureNs != rawStamp || !(captured.raw.flags & kAudioTimestampValid))
            return {false, "a future device mapping was treated as a valid processed timestamp"};
    }
    return {true, "unknown, early and future capture times stay invalid in the processed stream"};
}

}  // namespace

void registerAnalysisTimingSelfTests(SelfTestRegistry& r) {
    r.add("analysis-timing: REQ-R03 processing delay and raw feature clock", lookaheadTimestamps);
    r.add("analysis-timing: REQ-R03 delay reset on capture gap", discontinuityTimestamps);
    r.add("analysis-timing: REQ-R03 invalid capture timestamps", invalidTimestamps);
}

}  // namespace ss::app
