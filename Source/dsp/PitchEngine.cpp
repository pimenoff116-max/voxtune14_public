#include "PitchEngine.h"

#include <cstring>

namespace voxtune
{

//==============================================================================
// Scales
//==============================================================================

namespace
{
    const int kChromatic[]      = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    const int kMajor[]          = { 0, 2, 4, 5, 7, 9, 11 };
    const int kNaturalMinor[]   = { 0, 2, 3, 5, 7, 8, 10 };
    const int kHarmonicMinor[]  = { 0, 2, 3, 5, 7, 8, 11 };
    const int kMelodicMinor[]   = { 0, 2, 3, 5, 7, 9, 11 };
    const int kDorian[]         = { 0, 2, 3, 5, 7, 9, 10 };
    const int kPhrygian[]       = { 0, 1, 3, 5, 7, 8, 10 };
    const int kLydian[]         = { 0, 2, 4, 6, 7, 9, 11 };
    const int kMixolydian[]     = { 0, 2, 4, 5, 7, 9, 10 };
    const int kLocrian[]        = { 0, 1, 3, 5, 6, 8, 10 };
    const int kPentMajor[]      = { 0, 2, 4, 7, 9 };
    const int kPentMinor[]      = { 0, 3, 5, 7, 10 };
    const int kBlues[]          = { 0, 3, 5, 6, 7, 10 };

    template <typename T, size_t N>
    constexpr int countOf (const T (&)[N]) { return (int) N; }

    const ScaleInfo kScales[] =
    {
        { "Chromatic",       kChromatic,     countOf (kChromatic)     },
        { "Major",           kMajor,         countOf (kMajor)         },
        { "Minor",           kNaturalMinor,  countOf (kNaturalMinor)  },
        { "Harmonic Minor",  kHarmonicMinor, countOf (kHarmonicMinor) },
        { "Melodic Minor",   kMelodicMinor,  countOf (kMelodicMinor)  },
        { "Dorian",          kDorian,        countOf (kDorian)        },
        { "Phrygian",        kPhrygian,      countOf (kPhrygian)      },
        { "Lydian",          kLydian,        countOf (kLydian)        },
        { "Mixolydian",      kMixolydian,    countOf (kMixolydian)    },
        { "Locrian",         kLocrian,       countOf (kLocrian)       },
        { "Pentatonic Maj",  kPentMajor,     countOf (kPentMajor)     },
        { "Pentatonic Min",  kPentMinor,     countOf (kPentMinor)     },
        { "Blues",           kBlues,         countOf (kBlues)         },
    };

    inline int wrap12 (int x) { int r = x % 12; return r < 0 ? r + 12 : r; }

    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr double kPi   = 3.14159265358979323846;
    constexpr float kMinHz = 65.0f;
    constexpr float kMaxHz = 1200.0f;
}

const ScaleInfo* getScaleTable (int& numScales)
{
    numScales = (int) (sizeof (kScales) / sizeof (kScales[0]));
    return kScales;
}

bool scaleContainsPitchClass (int key, int scale, int pitchClass)
{
    int n = 0;
    const ScaleInfo* tab = getScaleTable (n);
    scale = std::clamp (scale, 0, n - 1);
    key = wrap12 (key);
    const int pc = wrap12 (pitchClass);
    for (int i = 0; i < tab[scale].count; ++i)
        if ((key + tab[scale].intervals[i]) % 12 == pc)
            return true;
    return false;
}

float quantizeMidiToScale (float midi, int key, int scale)
{
    int n = 0;
    const ScaleInfo* tab = getScaleTable (n);
    scale = std::clamp (scale, 0, n - 1);
    key = wrap12 (key);
    const ScaleInfo& info = tab[scale];

    float best = std::round (midi);
    float bestDist = 1.0e9f;

    const int base = (int) std::floor (midi);
    const int anchorRoot = base - wrap12 (base);        // C of the octave containing "midi"

    for (int oct = -1; oct <= 1; ++oct)
        for (int i = 0; i < info.count; ++i)
        {
            const int pc = (key + info.intervals[i]) % 12;
            const int cand = anchorRoot + 12 * oct + pc;
            for (int k = -1; k <= 1; ++k)
            {
                const float c = (float) (cand + 12 * k);
                const float d = std::fabs (c - midi);
                if (d < bestDist - 1.0e-6f) { bestDist = d; best = c; }
            }
        }

    return best;
}

//==============================================================================
// YIN pitch detector (runs on a 2x decimated stream)
//==============================================================================

void PitchEngine::Yin::prepare (double sampleRate)
{
    sr   = sampleRate;
    srA  = sampleRate * 0.5;
    maxLag = std::max (8, (int) std::floor (srA / kMinHz));
    minLag = std::max (2, (int) std::floor (srA / kMaxHz));
    W = maxLag;
    frameN = W + maxLag;
    hopA = 128;

    frameRing.assign ((size_t) frameN, 0.0f);
    buf.assign ((size_t) frameN, 0.0f);
    diff.assign ((size_t) maxLag + 2, 0.0f);
    cmnd.assign ((size_t) maxLag + 2, 0.0f);
    reset();
}

void PitchEngine::Yin::reset()
{
    std::fill (frameRing.begin(), frameRing.end(), 0.0f);
    framePos = 0; hopCount = 0; decimCount = 0; decimSum = 0.0f;
    hz = 0.0f; confidence = 0.0f; rms = 0.0f; voiced = false;
}

bool PitchEngine::Yin::push (float x)
{
    decimSum += x;
    if (++decimCount < 2)
        return false;
    decimCount = 0;
    const float s = decimSum * 0.5f;
    decimSum = 0.0f;

    frameRing[(size_t) framePos] = s;
    if (++framePos >= frameN) framePos = 0;

    if (++hopCount < hopA)
        return false;
    hopCount = 0;
    analyse();
    return true;
}

void PitchEngine::Yin::analyse()
{
    // Linearise ring (oldest -> newest)
    for (int i = 0; i < frameN; ++i)
        buf[(size_t) i] = frameRing[(size_t) ((framePos + i) % frameN)];

    double energy = 0.0;
    for (int i = 0; i < frameN; ++i)
        energy += (double) buf[(size_t) i] * (double) buf[(size_t) i];
    rms = (float) std::sqrt (energy / (double) frameN);

    voiced = false; hz = 0.0f; confidence = 0.0f;

    const float gate = 3.0e-4f;   // about -68 dBFS RMS
    if (rms < gate)
        return;

    // Difference function d(tau) = sum (x[j] - x[j+tau])^2
    const float* a = buf.data();
    diff[0] = 0.0f;
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        const float* b = a + tau;
        float acc = 0.0f;
        for (int j = 0; j < W; ++j)
        {
            const float d = a[j] - b[j];
            acc += d * d;
        }
        diff[(size_t) tau] = acc;
    }

    // Cumulative mean normalised difference
    cmnd[0] = 1.0f;
    double running = 0.0;
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        running += (double) diff[(size_t) tau];
        cmnd[(size_t) tau] = running > 0.0 ? (float) ((double) diff[(size_t) tau] * tau / running) : 1.0f;
    }

    // Absolute threshold search (first local minimum below threshold)
    const float threshold = 0.15f;
    int best = -1;
    for (int tau = minLag; tau < maxLag; ++tau)
    {
        if (cmnd[(size_t) tau] < threshold
             && cmnd[(size_t) tau] <= cmnd[(size_t) tau + 1]
             && cmnd[(size_t) tau] <  cmnd[(size_t) tau - 1])
        {
            best = tau;
            break;
        }
    }

    if (best < 0)
    {
        // Fall back to the global minimum
        int argmin = minLag;
        float mn = cmnd[(size_t) minLag];
        for (int tau = minLag + 1; tau < maxLag; ++tau)
            if (cmnd[(size_t) tau] < mn) { mn = cmnd[(size_t) tau]; argmin = tau; }

        if (mn > 0.30f)
            return;                     // too aperiodic -> unvoiced

        best = argmin;
    }

    // Parabolic interpolation for sub-sample accuracy
    const float s0 = cmnd[(size_t) best - 1];
    const float s1 = cmnd[(size_t) best];
    const float s2 = cmnd[(size_t) best + 1];
    const float denom = s0 - 2.0f * s1 + s2;
    float shift = 0.0f;
    if (std::fabs (denom) > 1.0e-12f)
        shift = std::clamp (0.5f * (s0 - s2) / denom, -1.0f, 1.0f);

    const float tau = (float) best + shift;
    if (tau < 1.0f)
        return;

    const float f = (float) (srA / (double) tau);
    if (f < kMinHz || f > kMaxHz)
        return;

    hz = f;
    confidence = 1.0f - std::min (1.0f, cmnd[(size_t) best]);
    voiced = true;
}

//==============================================================================
// PitchEngine
//==============================================================================

void PitchEngine::prepare (double sampleRate)
{
    sr_ = std::max (8000.0, sampleRate);

    yin_.prepare (sr_);

    // Frame is 2*W analysis samples (= 4*W original samples); the estimate is
    // centred, so delay the audio path accordingly.
    const int hopOrig = 2 * yin_.hopA;              // 256 samples
    latencyD0_ = 2 * yin_.W + hopOrig / 2;

    grainL_ = std::max (64, (int) std::lround (sr_ * 0.030));   // 30 ms grain

    const int latency = getLatencySamples();

    // PSOLA works with periods between sr/kMaxHz and a maximum chosen so that the
    // look-ahead needed (about 2 periods) always fits in the reported latency.
    minPeriod_ = sr_ / (double) kMaxHz;
    maxPeriod_ = std::min (sr_ / (double) kMinHz, (double) (latency - 4) / 2.05);

    const int need = 2 * (latencyD0_ + grainL_) + (int) (4.0 * maxPeriod_) + 256;
    ringSize_ = 1;
    while (ringSize_ < need) ringSize_ <<= 1;
    ringMask_ = ringSize_ - 1;
    for (auto& r : ring_) r.assign ((size_t) ringSize_, 0.0f);

    int olaSize = 1;
    while (olaSize < (int) (4.0 * maxPeriod_) + 64) olaSize <<= 1;
    olaMask_ = olaSize - 1;
    for (auto& r : olaRing_) r.assign ((size_t) olaSize, 0.0f);

    ratioDelay_ = 0;     // detector lag (~window centre + median) ~= output latency: no extra delay needed
    int histSize = 1;
    while (histSize < ratioDelay_ + 16) histSize <<= 1;
    ratioHistMask_ = histSize - 1;
    ratioHist_.assign ((size_t) histSize, 1.0f);

    blendCoeff_ = (float) std::exp (-1.0 / (0.008 * sr_));

    reset();
}

void PitchEngine::reset()
{
    for (auto& r : ring_) std::fill (r.begin(), r.end(), 0.0f);
    for (auto& r : olaRing_) std::fill (r.begin(), r.end(), 0.0f);
    std::fill (ratioHist_.begin(), ratioHist_.end(), 1.0f);
    written_ = 0;
    yin_.reset();
    ratio_ = 1.0f; targetRatio_ = 1.0f; dispRatio_ = 1.0f;
    tapPhase_ = 0.0;
    shiftBlend_ = 0.0f;
    gainLin_ = 1.0f; mixLin_ = 1.0f;
    std::fill (std::begin (medHist_), std::end (medHist_), 0.0f);
    medCount_ = 0; medPos_ = 0;
    psolaInit_ = false;
    synthPos_ = 0.0; lastCenter_ = 0.0; psolaPeriod_ = sr_ / 200.0;
    lastBypass_ = false;
    snap_ = EngineSnapshot {};
}

void PitchEngine::updateControl (const EngineParams& p)
{
    snap_.confidence = yin_.confidence;
    snap_.inputRms   = yin_.rms;

    if (! yin_.voiced || p.bypass)
    {
        medCount_ = 0;
        medPos_ = 0;
        targetRatio_ = 1.0f;
        snap_.voiced = false;
        snap_.externalActive = false;
        snap_.detectedHz = 0.0f;
        snap_.detectionMidi = 0.0f;
        snap_.targetMidi = 0.0f;
        return;
    }

    // Median filter over the last 5 estimates to suppress octave glitches
    medHist_[medPos_] = hzToMidi (yin_.hz);
    medPos_ = (medPos_ + 1) % 5;
    if (medCount_ < 5) ++medCount_;

    float tmp[5];
    for (int i = 0; i < medCount_; ++i) tmp[i] = medHist_[i];
    std::sort (tmp, tmp + medCount_);
    const float detMidi = tmp[medCount_ / 2];

    // Period used by the PSOLA shifter
    {
        const double per = sr_ / (double) midiToHz (detMidi);
        psolaPeriod_ += 0.5 * (per - psolaPeriod_);
    }

    // ---- target note --------------------------------------------------------
    float target;
    bool  ext = false;

    if (p.targetSource == 1)
    {
        if (p.externalMidi >= 0.0f)
        {
            float e = p.externalMidi;
            if (p.octaveMatch)
                e += 12.0f * std::round ((detMidi - e) / 12.0f);
            target = e + (float) p.transpose;
            ext = true;
        }
        else
        {
            target = detMidi + (float) p.transpose;     // no note -> leave the singer alone
        }
    }
    else
    {
        target = quantizeMidiToScale (detMidi, p.key, p.scale) + (float) p.transpose;
    }

    float snapped = target;
    if (p.toleranceCents > 0.0f
         && std::fabs (target - detMidi) * 100.0f < p.toleranceCents)
        snapped = detMidi;                            // close enough to the note: leave human

    const float corrected = detMidi + std::clamp (p.amount, 0.0f, 1.0f) * (snapped - detMidi);
    targetRatio_ = std::clamp (std::exp2 ((corrected - detMidi) / 12.0f), 0.5f, 2.0f);

    snap_.voiced         = true;
    snap_.externalActive = ext;
    snap_.detectedHz     = yin_.hz;
    snap_.detectionMidi  = detMidi;
    snap_.targetMidi     = target;
    snap_.outMidi        = corrected;
}

float PitchEngine::readRing (int ch, double absoluteIndex) const
{
    const double fl = std::floor (absoluteIndex);
    const int64_t i0 = (int64_t) fl;
    const float frac = (float) (absoluteIndex - fl);
    const auto& r = ring_[ch];
    const float x0 = r[(size_t) (i0 & ringMask_)];
    const float x1 = r[(size_t) ((i0 + 1) & ringMask_)];
    return x0 + (x1 - x0) * frac;
}

// Creates one PSOLA grain and overlap-adds it into the output accumulator.
void PitchEngine::makeGrain (int numChannels, int64_t outputTime, double Tin)
{
    const double r    = std::clamp ((double) ratio_, 0.5, 2.0);
    const double Tout = Tin / r;

    // analysis mark: the latest mark (spaced by one input period) that is not after the synthesis mark
    double k = std::floor ((synthPos_ - lastCenter_) / Tin + 0.02);
    if (k < 0.0) k = 0.0;
    double center = lastCenter_ + k * Tin;

    // when no pitch change is requested, slowly pull the analysis marks back onto the
    // synthesis marks so that output and (dry) input stay time aligned
    if (std::fabs (r - 1.0) < 0.003)
    {
        const double d = synthPos_ - center;
        if (d > 0.0)
            center += std::min (d, 0.1);
    }
    lastCenter_ = center;

    const int64_t P = (int64_t) std::llround (synthPos_);
    const double  e = synthPos_ - (double) P;
    const int     half = (int) std::ceil (Tin);
    const float   g = (float) (Tout / Tin);
    const double  invT = kPi / Tin;

    for (int u = -half; u <= half; ++u)
    {
        if ((double) std::abs (u) >= Tin)
            continue;

        const int64_t idx = P + u;
        if (idx < outputTime)
            continue;

        const float w = g * (float) (0.5 + 0.5 * std::cos (invT * (double) u));
        const size_t slot = (size_t) (idx & olaMask_);

        for (int ch = 0; ch < numChannels; ++ch)
            olaRing_[ch][slot] += w * readRing (ch, center + (double) u - e);
    }
}

void PitchEngine::processBlock (const float* const* inputs, float* const* outputs,
                                int numChannels, int numSamples, const EngineParams& params)
{
    numChannels = std::clamp (numChannels, 1, kMaxChannels);
    if (numSamples <= 0)
        return;

    // Retune speed -> one-pole coefficient for the pitch ratio (audio rate)
    if (params.retuneMs <= 0.5f)
        ratioCoeff_ = 0.0f;
    else
        ratioCoeff_ = (float) std::exp (-1.0 / ((double) params.retuneMs * 0.001 * sr_));

    // Gain / mix smoothing (block rate, ~15 ms)
    const float blockCoef = (float) std::exp (-(double) numSamples / (0.015 * sr_));
    const float gainTarget = std::pow (10.0f, params.gainDb / 20.0f);
    const float mixTarget  = params.bypass ? 1.0f : std::clamp (params.mix, 0.0f, 1.0f);
    gainLin_ = blockCoef * gainLin_ + (1.0f - blockCoef) * gainTarget;
    mixLin_  = blockCoef * mixLin_  + (1.0f - blockCoef) * mixTarget;

    const bool formant = params.preserveFormants;
    if (params.bypass)
        psolaInit_ = false;          // re-synchronise the PSOLA marks when bypass is released

    const float L = (float) grainL_;
    const float halfL = 0.5f * L;
    const float invL = 1.0f / L;
    const float blendAlpha = 1.0f - blendCoeff_;
    const float dispCoeff = ratioCoeff_;

    for (int i = 0; i < numSamples; ++i)
    {
        // --- input ---------------------------------------------------------
        const float in0 = inputs[0][i];
        const float in1 = numChannels > 1 ? inputs[1][i] : 0.0f;
        const float mono = numChannels > 1 ? 0.5f * (in0 + in1) : in0;

        const size_t wp = (size_t) (written_ & ringMask_);
        ring_[0][wp] = in0;
        if (numChannels > 1) ring_[1][wp] = in1;

        // --- analysis (+ control update) -------------------------------------
        if (yin_.push (mono))
            updateControl (params);

        // --- smoothed pitch ratio (delayed to line up with the analysed audio)
        ratioHist_[(size_t) (written_ & ratioHistMask_)] = targetRatio_;
        const float delayedTarget = ratioHist_[(size_t) ((written_ - ratioDelay_) & ratioHistMask_)];

        if (ratioCoeff_ > 0.0f)
        {
            ratio_     = ratioCoeff_ * ratio_     + (1.0f - ratioCoeff_) * delayedTarget;
            dispRatio_ = dispCoeff   * dispRatio_ + (1.0f - dispCoeff)   * targetRatio_;
        }
        else
        {
            ratio_ = delayedTarget;
            dispRatio_ = targetRatio_;
        }

        // --- reference ("dry") position and output time ------------------------
        const double base = (double) (written_ - 1) - (double) latencyD0_;
        const int64_t outT = written_ - 1 - (int64_t) getLatencySamples();

        float wet[kMaxChannels] = { 0.0f, 0.0f };
        float direct[kMaxChannels] = { 0.0f, 0.0f };

        for (int ch = 0; ch < numChannels; ++ch)
            direct[ch] = readRing (ch, base - (double) halfL);

        if (formant && ! params.bypass)
        {
            // ---- PSOLA (formant preserving) ---------------------------------
            if (! psolaInit_)
            {
                synthPos_ = (double) outT;
                lastCenter_ = (double) outT;
                psolaInit_ = true;
            }

            const double Tin = std::clamp (psolaPeriod_, minPeriod_, maxPeriod_);
            const double rr  = std::clamp ((double) ratio_, 0.5, 2.0);

            if (synthPos_ < (double) outT - Tin)
                synthPos_ = (double) outT - Tin;

            while (synthPos_ <= (double) outT + Tin)
            {
                makeGrain (numChannels, outT, Tin);
                synthPos_ += Tin / rr;
            }

            const size_t slot = (size_t) (outT & olaMask_);
            for (int ch = 0; ch < numChannels; ++ch)
            {
                wet[ch] = olaRing_[ch][slot];
                olaRing_[ch][slot] = 0.0f;
            }
        }
        else
        {
            // ---- classic two-tap granular shifter --------------------------------
            const float dev = std::fabs (ratio_ - 1.0f);
            const float blendTarget = std::clamp (dev / 0.004f, 0.0f, 1.0f);
            shiftBlend_ += (blendTarget - shiftBlend_) * blendAlpha;

            const double d1 = tapPhase_;
            double d2 = d1 + (double) halfL;
            if (d2 >= (double) grainL_) d2 -= (double) grainL_;

            const float w1 = 0.5f - 0.5f * std::cos (kTwoPi * (float) d1 * invL);
            const float w2 = 1.0f - w1;

            tapPhase_ += 1.0 - (double) ratio_;
            if (tapPhase_ >= (double) grainL_)      tapPhase_ -= (double) grainL_;
            else if (tapPhase_ < 0.0)               tapPhase_ += (double) grainL_;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float a1 = readRing (ch, base - d1);
                const float a2 = readRing (ch, base - d2);
                const float shifted = w1 * a1 + w2 * a2;
                wet[ch] = shiftBlend_ * shifted + (1.0f - shiftBlend_) * direct[ch];
            }
        }

        // --- output -------------------------------------------------------------
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float y = mixLin_ * wet[ch] + (1.0f - mixLin_) * direct[ch];
            outputs[ch][i] = y * gainLin_;
        }

        ++written_;
    }

    // Display value: pitch actually produced (uses the smoothed ratio)
    if (snap_.voiced)
        snap_.outMidi = snap_.detectionMidi + 12.0f * std::log2 (std::max (0.25f, dispRatio_));
}

} // namespace voxtune
