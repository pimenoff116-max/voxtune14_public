#include "AudioToMelody.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace voxtune
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

inline int nextPow2 (int v)
{
    int p = 1;
    while (p < v) p <<= 1;
    return p;
}

/** Minimal in-place radix-2 FFT. */
struct Fft
{
    int n = 0;
    std::vector<int>   rev;
    std::vector<float> cosT, sinT;

    void init (int size)
    {
        n = size;
        rev.assign ((size_t) n, 0);

        int bits = 0;
        while ((1 << bits) < n) ++bits;

        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b))
                    r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }

        cosT.resize ((size_t) (n / 2));
        sinT.resize ((size_t) (n / 2));
        for (int i = 0; i < n / 2; ++i)
        {
            const double a = -2.0 * kPi * (double) i / (double) n;
            cosT[(size_t) i] = (float) std::cos (a);
            sinT[(size_t) i] = (float) std::sin (a);
        }
    }

    void run (float* re, float* im) const
    {
        for (int i = 0; i < n; ++i)
            if (i < rev[(size_t) i])
            {
                std::swap (re[i], re[(size_t) rev[(size_t) i]]);
                std::swap (im[i], im[(size_t) rev[(size_t) i]]);
            }

        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len >> 1;
            const int step = n / len;

            for (int i = 0; i < n; i += len)
                for (int j = 0; j < half; ++j)
                {
                    const int k = j * step;
                    const float wr = cosT[(size_t) k], wi = sinT[(size_t) k];
                    const float xr = re[i + j + half] * wr - im[i + j + half] * wi;
                    const float xi = re[i + j + half] * wi + im[i + j + half] * wr;
                    re[i + j + half] = re[i + j] - xr;
                    im[i + j + half] = im[i + j] - xi;
                    re[i + j] += xr;
                    im[i + j] += xi;
                }
        }
    }
};

// Krumhansl-Kessler key profiles
const float kMajorProfile[12] = { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f };
const float kMinorProfile[12] = { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f };

} // namespace

MelodyExtractionResult extractMelodyFromAudio (const float* mono, int numSamples, double sampleRate,
                                                float minHz, float maxHz)
{
    MelodyExtractionResult result;

    if (mono == nullptr || numSamples <= 0 || sampleRate <= 0.0)
        return result;

    const int N   = nextPow2 ((int) std::lround (sampleRate * 0.085));   // ~4096 @ 48 kHz
    const int hop = N / 4;

    if (numSamples < N)
        return result;

    const int numFrames = 1 + (numSamples - N) / hop;
    const int numBins   = N / 2 + 1;
    const double binHz  = sampleRate / (double) N;

    // ---- candidate notes ---------------------------------------------------------
    int minMidi = (int) std::ceil  (69.0 + 12.0 * std::log2 ((double) minHz / 440.0));
    int maxMidi = (int) std::floor (69.0 + 12.0 * std::log2 ((double) maxHz / 440.0));
    minMidi = std::clamp (minMidi, 24, 100);
    maxMidi = std::clamp (maxMidi, minMidi + 1, 108);

    const int C = maxMidi - minMidi + 1;
    const int S = C + 1;                        // last state = unvoiced

    struct Cand { int nh = 0; int lo[8] {}; int hi[8] {}; };
    std::vector<Cand> cands ((size_t) C);

    for (int c = 0; c < C; ++c)
    {
        const double f0 = 440.0 * std::exp2 (((minMidi + c) - 69.0) / 12.0);
        for (int h = 0; h < 8; ++h)
        {
            const double fh = f0 * (double) (h + 1);
            if (fh > sampleRate * 0.45)
                break;

            int b0 = (int) std::floor (fh * std::exp2 (-35.0 / 1200.0) / binHz);
            int b1 = (int) std::ceil  (fh * std::exp2 ( 35.0 / 1200.0) / binHz);
            b0 = std::clamp (b0, 1, numBins - 1);
            b1 = std::clamp (b1, b0, numBins - 1);

            cands[(size_t) c].lo[h] = b0;
            cands[(size_t) c].hi[h] = b1;
            cands[(size_t) c].nh = h + 1;
        }
    }

    const float harmonicWeight[8] = { 1.0f, 0.8f, 0.65f, 0.5f, 0.4f, 0.3f, 0.25f, 0.2f };

    // ---- STFT + salience + chroma -------------------------------------------------
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i)
        win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / (double) (N - 1)));

    Fft fft;
    fft.init (N);

    std::vector<float> re ((size_t) N), im ((size_t) N), mag ((size_t) numBins);
    std::vector<float> obs ((size_t) numFrames * (size_t) S, 0.0f);
    std::vector<double> chroma (12, 0.0);

    const double gate = 3.0e-4;
    const int bChromaLo = std::max (1, (int) (60.0 / binHz));
    const int bChromaHi = std::min (numBins - 1, (int) (2000.0 / binHz));

    for (int f = 0; f < numFrames; ++f)
    {
        const int start = f * hop;
        double e = 0.0;

        for (int i = 0; i < N; ++i)
        {
            const double x = (double) mono[start + i];
            e += x * x;
            re[(size_t) i] = (float) (x * (double) win[(size_t) i]);
            im[(size_t) i] = 0.0f;
        }

        const double rms = std::sqrt (e / (double) N);

        fft.run (re.data(), im.data());
        for (int b = 0; b < numBins; ++b)
            mag[(size_t) b] = std::sqrt (re[(size_t) b] * re[(size_t) b] + im[(size_t) b] * im[(size_t) b]);

        float* o = obs.data() + (size_t) f * (size_t) S;

        if (rms < gate)
        {
            o[C] = 0.35f;                        // silence -> unvoiced
            continue;
        }

        for (int b = bChromaLo; b <= bChromaHi; ++b)
        {
            const double hz = (double) b * binHz;
            const double m  = 69.0 + 12.0 * std::log2 (hz / 440.0);
            const int pc = (((int) std::lround (m)) % 12 + 12) % 12;
            chroma[(size_t) pc] += (double) mag[(size_t) b] * (double) mag[(size_t) b];
        }

        float best = 0.0f;
        for (int c = 0; c < C; ++c)
        {
            const Cand& cd = cands[(size_t) c];
            float s = 0.0f;

            for (int h = 0; h < cd.nh; ++h)
            {
                float mx = 0.0f;
                for (int b = cd.lo[h]; b <= cd.hi[h]; ++b)
                    mx = std::max (mx, mag[(size_t) b]);
                s += harmonicWeight[h] * mx;
            }

            o[c] = s;
            best = std::max (best, s);
        }

        if (best > 1.0e-9f)
            for (int c = 0; c < C; ++c)
                o[c] /= best;

        o[C] = 0.08f;
    }

    // ---- Viterbi decoding -----------------------------------------------------------
    const float lambda = 0.30f;                  // cost of a note change (normalised units)

    std::vector<float> dp ((size_t) numFrames * (size_t) S, 0.0f);
    std::vector<int>   back ((size_t) numFrames * (size_t) S, 0);

    for (int s = 0; s < S; ++s)
        dp[(size_t) s] = obs[(size_t) s];

    for (int f = 1; f < numFrames; ++f)
    {
        const float* prevRow = dp.data() + (size_t) (f - 1) * (size_t) S;
        const float* obsRow  = obs.data() + (size_t) f * (size_t) S;
        float*       row     = dp.data() + (size_t) f * (size_t) S;
        int*         bk      = back.data() + (size_t) f * (size_t) S;

        float bestPrev = -1.0e9f;
        int   bestIdx  = 0;
        for (int s = 0; s < S; ++s)
            if (prevRow[s] > bestPrev) { bestPrev = prevRow[s]; bestIdx = s; }

        for (int s = 0; s < S; ++s)
        {
            const float stay   = prevRow[s];
            const float change = bestPrev - lambda;

            if (stay >= change) { row[s] = stay   + obsRow[s]; bk[s] = s; }
            else                { row[s] = change + obsRow[s]; bk[s] = bestIdx; }
        }
    }

    std::vector<int> path ((size_t) numFrames, 0);
    {
        const float* last = dp.data() + (size_t) (numFrames - 1) * (size_t) S;
        float best = -1.0e9f;
        int   bi   = 0;
        for (int s = 0; s < S; ++s)
            if (last[s] > best) { best = last[s]; bi = s; }

        path[(size_t) (numFrames - 1)] = bi;
        for (int f = numFrames - 2; f >= 0; --f)
            path[(size_t) f] = back[(size_t) (f + 1) * (size_t) S + (size_t) path[(size_t) (f + 1)]];
    }

    // ---- frames -> note segments -------------------------------------------------------
    const double totalSeconds = (double) numSamples / sampleRate;
    const double frameToTime  = 1.0 / sampleRate;      // frame positions below are in samples

    struct Seg { double start, end; int pitch; };
    std::vector<Seg> segs;

    int f = 0;
    while (f < numFrames)
    {
        const int state = path[(size_t) f];
        int f2 = f + 1;
        while (f2 < numFrames && path[(size_t) f2] == state)
            ++f2;

        if (state < C)
        {
            const double startT = std::max (0.0, ((double) f  * hop + N * 0.5 - hop * 0.5) * frameToTime);
            const double endT   = std::min (totalSeconds, ((double) f2 * hop + N * 0.5 - hop * 0.5) * frameToTime);
            if (endT > startT)
                segs.push_back ({ startT, endT, minMidi + state });
        }

        f = f2;
    }

    // drop too-short notes
    const double minNoteDur = 0.08;
    segs.erase (std::remove_if (segs.begin(), segs.end(),
                                [minNoteDur] (const Seg& s) { return (s.end - s.start) < minNoteDur; }),
                segs.end());

    // merge same-pitch notes separated by a short gap
    const double maxGap = 0.06;
    std::vector<Seg> merged;
    for (const auto& s : segs)
    {
        if (! merged.empty() && merged.back().pitch == s.pitch && s.start - merged.back().end <= maxGap)
            merged.back().end = std::max (merged.back().end, s.end);
        else
            merged.push_back (s);
    }

    double noteSeconds = 0.0;
    for (const auto& s : merged)
    {
        result.notes.push_back ({ s.start, s.end, s.pitch });
        noteSeconds += s.end - s.start;
    }
    result.voicedFraction = totalSeconds > 0.0 ? (float) std::min (1.0, noteSeconds / totalSeconds) : 0.0f;

    // ---- key detection -------------------------------------------------------------------
    {
        double mean = 0.0;
        for (double c : chroma) mean += c;
        mean /= 12.0;

        double normC = 0.0;
        for (double c : chroma) normC += (c - mean) * (c - mean);
        normC = std::sqrt (normC);

        float bestCorr = -1.0e9f;
        int   bestKey = 0, bestScale = 1;

        if (normC > 1.0e-12)
        {
            for (int k = 0; k < 12; ++k)
            {
                for (int mode = 0; mode < 2; ++mode)
                {
                    const float* prof = mode == 0 ? kMajorProfile : kMinorProfile;

                    double pMean = 0.0;
                    for (int i = 0; i < 12; ++i) pMean += prof[i];
                    pMean /= 12.0;

                    double num = 0.0, normP = 0.0;
                    for (int i = 0; i < 12; ++i)
                    {
                        const double c = chroma[(size_t) ((i + k) % 12)] - mean;   // tonic k at profile position 0
                        const double p = (double) prof[i] - pMean;
                        num   += c * p;
                        normP += p * p;
                    }

                    const float corr = (float) (num / (normC * std::sqrt (normP) + 1.0e-12));
                    if (corr > bestCorr)
                    {
                        bestCorr  = corr;
                        bestKey   = k;
                        bestScale = mode == 0 ? 1 : 2;                             // 1 = Major, 2 = Minor
                    }
                }
            }
        }

        result.key = bestKey;
        result.scaleIndex = bestScale;
        result.keyConfidence = std::max (0.0f, bestCorr);
    }

    return result;
}

} // namespace voxtune
