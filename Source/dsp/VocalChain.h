/*
    VocalChain - studio vocal processing chain (no JUCE dependency)

      processPre :  high-pass -> gate/expander                       (before the pitch engine)
      processPost:  de-esser -> 4-band EQ -> compressor -> saturation -> doubler
                    -> reverb + delay (sends) -> output gain -> look-ahead limiter
*/
#pragma once

#include <memory>

namespace voxtune
{

struct ChainParams
{
    // pre
    float hpfHz          = 80.0f;
    float gateThreshDb   = -80.0f;   // <= -79.5 : gate off

    // tone
    float deess          = 0.0f;     // 0..1
    float eqLowDb        = 0.0f;     // low shelf  120 Hz
    float eqMudDb        = 0.0f;     // bell       300 Hz
    float eqPresDb       = 0.0f;     // bell       3 kHz
    float eqAirDb        = 0.0f;     // high shelf 10 kHz
    float compThreshDb   = -18.0f;
    float compRatio      = 1.0f;     // < 1.05 : compressor off
    float compAttackMs   = 10.0f;
    float compReleaseMs  = 100.0f;
    float compMakeupDb   = 0.0f;
    float saturation     = 0.0f;     // 0..1

    // fx
    float doubler        = 0.0f;     // 0..1
    float revMix         = 0.0f;     // 0..1
    float revDecay       = 0.5f;     // 0..1
    float revPreMs       = 20.0f;
    float revTone        = 0.5f;     // 0 = bright .. 1 = dark
    float dlyMix         = 0.0f;     // 0..1
    int   dlyDivision    = 1;        // 0:1/16 1:1/8 2:1/8. 3:1/4 4:1/4. 5:1/2
    float dlyFeedback    = 0.3f;     // 0..0.9
    double bpm           = 120.0;

    float outGainDb      = 0.0f;
    bool  bypass         = false;
};

class VocalChain
{
public:
    VocalChain();
    ~VocalChain();

    void prepare (double sampleRate);
    void reset();

    void processPre  (float* const* channels, int numChannels, int numSamples, const ChainParams& p);
    void processPost (float* const* channels, int numChannels, int numSamples, const ChainParams& p);

    /** Latency (samples) added by processPost (limiter look-ahead). */
    int   getLatencySamples() const noexcept;

    /** Peak gain reduction of the compressor / de-esser during the last block (positive dB). */
    float getCompressorReductionDb() const noexcept;
    float getDeEsserReductionDb() const noexcept;
    float getOutputPeak() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace voxtune
