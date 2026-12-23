/*
    VoxTune - realtime monophonic pitch correction (auto-tune style)
    DSP core: no JUCE dependency, usable from the plugin and from unit tests.

    Signal flow (per sample):
      input -> ring buffer -> [YIN pitch detector on a decimated stream]
                            -> target note (scale quantizer OR external MIDI note)
                            -> pitch ratio (delayed so that it lines up with the audio it was measured on)
                            -> pitch shifter  (PSOLA = formants preserved  /  granular = classic)
                            -> dry/wet mix -> output
*/
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace voxtune
{

struct EngineParams
{
    float retuneMs       = 25.0f;   // 0 = instant snap, 400 = slow glide
    float amount         = 1.0f;    // 0..1, how much of the way to the target note
    float toleranceCents = 0.0f;    // deviations smaller than this are left untouched
    float mix            = 1.0f;    // 0..1 dry/wet
    float gainDb         = 0.0f;    // output gain in dB (the plugin applies gain in the chain instead)
    int   transpose      = 0;       // semitones added to the target note
    int   key            = 0;       // 0 = C ... 11 = B
    int   scale          = 1;       // index into getScaleTable()
    bool  bypass         = false;

    bool  preserveFormants = true;  // true: PSOLA shifter, false: granular shifter
    int   targetSource     = 0;     // 0 = quantize to key/scale, 1 = external (MIDI) note
    float externalMidi     = -1.0f; // external target (MIDI note number), < 0 = no note active
    bool  octaveMatch      = true;  // external target is moved to the octave the singer is in
};

struct EngineSnapshot
{
    float detectedHz    = 0.0f;
    float detectionMidi = 0.0f;  // continuous MIDI number of detected pitch (median filtered)
    float outMidi       = 0.0f;  // continuous MIDI number of the corrected pitch
    float targetMidi    = 0.0f;  // target note (incl. transpose)
    float confidence    = 0.0f;
    float inputRms      = 0.0f;
    bool  voiced        = false;
    bool  externalActive = false; // an external (MIDI) note is currently the target
};

struct ScaleInfo
{
    const char* name;
    const int*  intervals;
    int         count;
};

/** Scale table (first entry is always chromatic, index 0). */
const ScaleInfo* getScaleTable (int& numScales);

bool  scaleContainsPitchClass (int key, int scale, int pitchClass);
float quantizeMidiToScale (float midi, int key, int scale);
inline float midiToHz (float midi) { return 440.0f * std::exp2 ((midi - 69.0f) / 12.0f); }
inline float hzToMidi (float hz)   { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }

class PitchEngine
{
public:
    static constexpr int kMaxChannels = 2;

    void prepare (double sampleRate);
    void reset();

    /** Processes numSamples for numChannels (1 or 2). Inputs/outputs may alias (in-place). */
    void processBlock (const float* const* inputs, float* const* outputs,
                       int numChannels, int numSamples, const EngineParams& params);

    /** Total latency of the audio path in samples. */
    int getLatencySamples() const noexcept { return latencyD0_ + grainL_ / 2; }

    /** The control decisions made "now" (target note -> pitch ratio) are applied to the audio that is
        leaving the engine now, i.e. audio from getLatencySamples() ago. The pitch detector (window
        centre + median filter) lags by about the same amount, so these line up. External (MIDI)
        targets should therefore be looked up for the time  now - getAnalysisDelaySamples(). */
    int getAnalysisDelaySamples() const noexcept { return getLatencySamples(); }

    double getSampleRate() const noexcept  { return sr_; }
    EngineSnapshot getSnapshot() const noexcept { return snap_; }

private:
    struct Yin
    {
        void prepare (double sampleRate);
        void reset();
        bool push (float x);   // true when a new frame has been analysed
        void analyse();

        double sr = 48000.0, srA = 24000.0;
        int maxLag = 1, minLag = 1, W = 1, frameN = 2, hopA = 128;
        std::vector<float> frameRing, buf, diff, cmnd;
        int framePos = 0, hopCount = 0, decimCount = 0;
        float decimSum = 0.0f;
        float hz = 0.0f, confidence = 0.0f, rms = 0.0f;
        bool  voiced = false;
    };

    void  updateControl (const EngineParams& p);
    float readRing (int ch, double absoluteIndex) const;
    void  makeGrain (int numChannels, int64_t outputTime, double period);

    double sr_ = 48000.0;
    int    latencyD0_ = 0;
    int    grainL_ = 1;
    int    ringSize_ = 0, ringMask_ = 0;
    std::vector<float> ring_[kMaxChannels];
    int64_t written_ = 0;

    Yin yin_;

    // control-rate state
    float  ratio_ = 1.0f, targetRatio_ = 1.0f, ratioCoeff_ = 0.0f, dispRatio_ = 1.0f;
    double tapPhase_ = 0.0;
    float  shiftBlend_ = 0.0f, blendCoeff_ = 0.0f;
    float  gainLin_ = 1.0f, mixLin_ = 1.0f;
    float  medHist_[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    int    medCount_ = 0, medPos_ = 0;

    // delay line for the target ratio (so it is applied to the audio it was measured on)
    std::vector<float> ratioHist_;
    int    ratioHistMask_ = 0, ratioDelay_ = 0;

    // PSOLA state
    std::vector<float> olaRing_[kMaxChannels];
    int    olaMask_ = 0;
    bool   psolaInit_ = false;
    double synthPos_ = 0.0, lastCenter_ = 0.0, psolaPeriod_ = 240.0;
    double minPeriod_ = 40.0, maxPeriod_ = 700.0;
    bool   lastBypass_ = false;

    EngineSnapshot snap_;
};

} // namespace voxtune
