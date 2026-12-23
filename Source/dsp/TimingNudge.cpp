#include "TimingNudge.h"

#include <algorithm>
#include <cmath>

namespace voxtune
{

namespace
{
inline int nextPow2 (int v)
{
    int p = 1;
    while (p < v) p <<= 1;
    return p;
}
} // namespace

void TimingNudge::prepare (double sampleRate, int numChannels)
{
    sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxCh = std::clamp (numChannels, 1, 2);

    maxShiftSamples = (int) std::lround (kMaxShiftSec * sr);
    nominal = maxShiftSamples + (int) std::lround (0.014 * sr) + 8;      // ~49 ms at 48 kHz

    ringSize = nextPow2 (nominal * 4 + 4096);
    mask = ringSize - 1;

    ring.assign ((size_t) maxCh * (size_t) ringSize, 0.0f);
    loudFlag.assign ((size_t) ringSize, (uint8_t) 0);

    envCoef = 1.0f - (float) std::exp (-1.0 / (0.004 * sr));

    reset();
}

void TimingNudge::reset()
{
    std::fill (ring.begin(), ring.end(), 0.0f);
    std::fill (loudFlag.begin(), loudFlag.end(), (uint8_t) 0);

    w = 0;
    r = -(double) nominal;
    rate = 1.0;
    ramping = false;
    rampEnd = 0.0;

    env = 0.0f;
    recentPeak = 0.0f;
    quietSamples = (int) (2.0 * sr);
    wasVoiced = false;
    curW0 = 0;
    lastShiftMs = 0.0f;
}

bool TimingNudge::isQuiet (double from, double to) const
{
    const int64_t a = (int64_t) std::ceil (from);
    const int64_t b = (int64_t) std::floor (to);

    for (int64_t i = a; i < b; i += 16)
        if (loudFlag[(size_t) (i & mask)] != 0)
            return false;

    return true;
}

void TimingNudge::analyzeChunk (int64_t startIdx, int len, const float* data,
                                const TimingParams& p, bool canShift)
{
    double e = 0.0;
    for (int i = 0; i < len; ++i)
        e += (double) data[i] * (double) data[i];

    const float rms = (float) std::sqrt (e / (double) len);

    // threshold relative to the recent peak (decayed ~1.5 s time constant)
    const float thr = std::max (0.004f, 0.05f * recentPeak);
    const bool voiced = rms > thr;

    recentPeak = std::max (rms, recentPeak * (float) std::exp (-(double) len / (sr * 1.5)));

    if (voiced)
    {
        if (! wasVoiced && (double) quietSamples >= 0.018 * sr)
        {
            if (canShift)
                planShift ((double) startIdx, p);
        }
        quietSamples = 0;
    }
    else
    {
        quietSamples = std::min (quietSamples + len, (int) (2.0 * sr));
    }

    wasVoiced = voiced;
    (void) startIdx;
}

void TimingNudge::planShift (double onsetIndex, const TimingParams& p)
{
    const double bpm = p.bpm > 1.0 ? p.bpm : 120.0;
    const double step = std::max (0.0625, (double) p.beatsPerStep);

    const double ppqOn   = p.ppq + (onsetIndex - (double) curW0) / sr * (bpm / 60.0);
    const double snapped = std::round (ppqOn / step) * step;
    double shiftSec = (snapped - ppqOn) * 60.0 / bpm * (double) p.strength;

    const double maxS = std::min ((double) p.maxShiftMs * 0.001, kMaxShiftSec);
    shiftSec = std::clamp (shiftSec, -maxS, maxS);

    if (std::fabs (shiftSec) < 1.0e-5)
    {
        lastShiftMs = 0.0f;
        return;
    }

    const double D_cur = (double) w - r;
    const double D_on  = (double) nominal + shiftSec * sr;

    const double guard = 0.003 * sr;            // never warp the onset itself
    double rEnd = onsetIndex - guard;
    if (rEnd <= r + 16.0)
        return;

    double G = rEnd - r;
    const double maxG = 0.120 * sr;             // at most 120 ms of warping before the onset
    if (G > maxG)
    {
        G = maxG;
        rEnd = r + maxG;
    }

    const bool quietGap = isQuiet (r, rEnd);
    const double rateLimit = quietGap ? 5.0 : 1.05;

    double dD = D_on - D_cur;
    dD = std::clamp (dD, G * (1.0 / rateLimit - 1.0), G * (rateLimit - 1.0));

    const double dMin = 16.0;
    const double dMax = (double) nominal + (double) maxShiftSamples + 16.0;
    const double D_target = std::clamp (D_cur + dD, dMin, dMax);
    dD = D_target - D_cur;

    rate = G / (G + dD);
    ramping = true;
    rampEnd = rEnd;

    lastShiftMs = (float) ((D_target - (double) nominal) / sr * 1000.0);
}

void TimingNudge::process (float* const* io, int numChannels, int numSamples, const TimingParams& p)
{
    if (numSamples <= 0 || ringSize == 0 || io == nullptr || io[0] == nullptr)
        return;

    const int ch = std::min (std::max (numChannels, 1), maxCh);

    curW0 = w;
    const int64_t w0 = w;

    // ---- write into the ring + per-sample loudness flag ---------------------------
    for (int i = 0; i < numSamples; ++i)
    {
        const float x = io[0][i];
        env += envCoef * (std::fabs (x) - env);

        const float thr = std::max (0.003f, 0.05f * recentPeak);
        loudFlag[(size_t) ((w0 + i) & mask)] = (env > thr) ? (uint8_t) 1 : (uint8_t) 0;

        for (int c = 0; c < ch; ++c)
            ring[(size_t) c * (size_t) ringSize + (size_t) ((w0 + i) & mask)] = io[c][i];
    }

    w = w0 + numSamples;

    // ---- onset detection (chunks of 64 samples) ------------------------------------
    const bool canShift = p.enabled && p.playing && p.hasTransport && p.strength > 0.001f;

    for (int cs = 0; cs < numSamples; cs += 64)
    {
        const int len = std::min (64, numSamples - cs);
        analyzeChunk (w0 + cs, len, io[0] + cs, p, canShift);
    }

    // ---- read back (cubic interpolation) -------------------------------------------
    for (int i = 0; i < numSamples; ++i)
    {
        const double fl = std::floor (r);
        const int64_t ip = (int64_t) fl;
        const float f = (float) (r - fl);

        for (int c = 0; c < ch; ++c)
        {
            const float* base = ring.data() + (size_t) c * (size_t) ringSize;
            const float s0 = base[(size_t) ((ip - 1) & mask)];
            const float s1 = base[(size_t) ((ip + 0) & mask)];
            const float s2 = base[(size_t) ((ip + 1) & mask)];
            const float s3 = base[(size_t) ((ip + 2) & mask)];

            const float c0 = s1;
            const float c1 = 0.5f * (s2 - s0);
            const float c2 = s0 - 2.5f * s1 + 2.0f * s2 - 0.5f * s3;
            const float c3 = 0.5f * (s3 - s0) + 1.5f * (s1 - s2);

            io[c][i] = ((c3 * f + c2) * f + c1) * f + c0;
        }

        r += rate;

        if (ramping && r >= rampEnd)
        {
            ramping = false;
            rate = 1.0;
        }

        const double maxR = (double) (w - 8);
        if (r > maxR)
        {
            r = maxR;
            ramping = false;
            rate = 1.0;
        }
    }
}

} // namespace voxtune
