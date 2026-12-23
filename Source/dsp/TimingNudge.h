/*
    TimingNudge - micro-timing quantization for a vocal track ("onset nudge").
    No JUCE dependency.

    A fractional delay line whose delay is nudged right before note onsets (a voiced
    sound starting after a short pause) so that the onset lands on the host's beat
    grid (1/4, 1/8, 1/16, from the playhead's PPQ position and BPM).

    How it works:
      * the input is written into a ring buffer and read back with a nominal
        delay of ~49 ms (which is the reported latency);
      * when a voiced onset is detected after >= 18 ms of quiet, the module
        plans the delay value that puts this onset on the nearest grid line
        (shift limited by "range" and "strength");
      * the delay change is carried out by playing the *gap before the onset*
        slightly faster or slower (linear read-rate ramp, up to 5x in silence
        and only 1.05x if the gap contains audible sound), with a 3 ms guard
        so that the onset itself is never time-warped;
      * every onset is planned in absolute terms, so the correction does not
        drift: each note is played at the grid-aligned position of its input.
*/
#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

namespace voxtune
{

struct TimingParams
{
    bool   enabled      = false;
    float  strength     = 0.75f;     // 0..1
    float  maxShiftMs   = 35.0f;     // clamped to 35 ms
    float  beatsPerStep = 0.5f;      // 1/4 = 1.0, 1/8 = 0.5, 1/16 = 0.25
    bool   playing      = false;
    bool   hasTransport = false;     // PPQ position is available
    double bpm          = 120.0;
    double ppq          = 0.0;       // quarter notes at the first sample of the block
};

class TimingNudge
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();

    /** Fixed latency of the delay line, in samples. */
    int getLatencySamples() const noexcept { return nominal; }

    /** Processes in place. io[c] are the in/out channel buffers. */
    void process (float* const* io, int numChannels, int numSamples, const TimingParams& p);

    /** Last applied shift in ms (positive = the note was moved later). */
    float getLastShiftMs() const noexcept { return lastShiftMs; }

private:
    void analyzeChunk (int64_t startIdx, int len, const float* data, const TimingParams& p, bool canShift);
    void planShift (double onsetIndex, const TimingParams& p);
    bool isQuiet (double from, double to) const;

    double sr = 48000.0;
    int    maxCh = 2;
    int    nominal = 0;
    int    maxShiftSamples = 0;
    int    ringSize = 0;
    int    mask = 0;

    std::vector<float>   ring;       // [ch][ringSize]
    std::vector<uint8_t> loudFlag;   // per absolute sample position

    int64_t w = 0;          // written samples (absolute input clock)
    double  r = 0.0;        // read position (input samples, fractional)
    double  rate = 1.0;
    bool    ramping = false;
    double  rampEnd = 0.0;

    float env = 0.0f;
    float envCoef = 0.1f;
    float recentPeak = 0.0f;
    int   quietSamples = 0;
    bool  wasVoiced = false;
    int64_t curW0 = 0;
    float lastShiftMs = 0.0f;

    static constexpr double kMaxShiftSec = 0.035;
};

} // namespace voxtune
