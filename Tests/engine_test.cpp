// Standalone DSP tests for VoxTune (no JUCE required).
// Build: g++ -O2 -std=c++17 Tests/engine_test.cpp Source/dsp/PitchEngine.cpp Source/dsp/VocalChain.cpp -o engine_test

#ifndef _USE_MATH_DEFINES
 #define _USE_MATH_DEFINES
#endif

#include "../Source/dsp/PitchEngine.h"
#include "../Source/dsp/VocalChain.h"
#include "../Source/dsp/MelodyMap.h"
#include "../Source/dsp/AudioToMelody.h"
#include "../Source/dsp/TimingNudge.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

using namespace voxtune;

static constexpr double kSr = 48000.0;
static constexpr double kPiD = 3.14159265358979323846;

// --- signal helpers -------------------------------------------------------------

static std::vector<float> makeSine (double hz, double seconds, double amp = 0.4,
                                    double vibRateHz = 0.0, double vibDepthCents = 0.0)
{
    const int n = (int) (seconds * kSr);
    std::vector<float> x ((size_t) n);
    double phase = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / kSr;
        const double f = hz * std::exp2 ((vibDepthCents / 1200.0) * std::sin (2.0 * kPiD * vibRateHz * t));
        phase += 2.0 * kPiD * f / kSr;
        x[(size_t) i] = (float) (amp * (std::sin (phase) + 0.35 * std::sin (2.0 * phase) + 0.15 * std::sin (3.0 * phase)));
    }
    return x;
}

static std::vector<float> pureSine (double hz, double seconds, double amp)
{
    const int n = (int) (seconds * kSr);
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
        x[(size_t) i] = (float) (amp * std::sin (2.0 * kPiD * hz * i / kSr));
    return x;
}

// Simple "vowel": pulse train at f0 through a 2-pole resonator at formantHz
static std::vector<float> makeVowel (double f0, double formantHz, double seconds)
{
    const int n = (int) (seconds * kSr);
    std::vector<float> x ((size_t) n, 0.0f);

    const double bw = 180.0;
    const double r = std::exp (-kPiD * bw / kSr);
    const double a1 = -2.0 * r * std::cos (2.0 * kPiD * formantHz / kSr), a2 = r * r;
    double y1 = 0, y2 = 0;

    double nextPulse = 0.0;
    for (int i = 0; i < n; ++i)
    {
        double in = 0.0;
        if (i >= nextPulse) { in = 1.0; nextPulse += kSr / f0; }
        const double y = in - a1 * y1 - a2 * y2;
        y2 = y1; y1 = y;
        x[(size_t) i] = (float) y;
    }

    float mx = 0.0f;
    for (float v : x) mx = std::max (mx, std::fabs (v));
    for (auto& v : x) v = v / mx * 0.5f;
    return x;
}

// Normalised autocorrelation pitch estimator on x[from, to)
static double estimateHz (const std::vector<float>& x, int from, int to, double sr = kSr)
{
    if (to - from < 4096) { to = from + 4096; }
    if (to > (int) x.size()) to = (int) x.size();

    int minLag = (int) (sr / 1500.0);
    int maxLag = (int) (sr / 60.0);
    std::vector<double> r ((size_t) maxLag + 2, 0.0);

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double s = 0, e1 = 0, e2 = 0;
        for (int i = from; i + lag < to; ++i)
        {
            const double a = x[(size_t) i], b = x[(size_t) i + lag];
            s += a * b; e1 += a * a; e2 += b * b;
        }
        r[(size_t) lag] = s / std::sqrt (e1 * e2 + 1e-30);
    }

    double best = 0;
    for (int lag = minLag; lag <= maxLag; ++lag) best = std::max (best, r[(size_t) lag]);

    int pick = -1;
    for (int lag = minLag + 1; lag < maxLag; ++lag)
        if (r[(size_t) lag] >= 0.9 * best && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1])
        { pick = lag; break; }
    if (pick < 0) return 0.0;

    const double s0 = r[(size_t) pick - 1], s1 = r[(size_t) pick], s2 = r[(size_t) pick + 1];
    const double denom = s0 - 2 * s1 + s2;
    double shift = 0.0;
    if (std::fabs (denom) > 1e-12) shift = 0.5 * (s0 - s2) / denom;
    return sr / (pick + shift);
}

static double centsBetween (double a, double b) { return 1200.0 * std::log2 (a / b); }

// amplitude of a sinusoid at frequency f inside x[from,to) (Hann windowed Goertzel-like DFT)
static double amplitudeAt (const std::vector<float>& x, int from, int to, double f)
{
    to = std::min (to, (int) x.size());
    double re = 0, im = 0, ws = 0;
    const int N = to - from;
    for (int i = 0; i < N; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPiD * i / (N - 1));
        const double ph = 2.0 * kPiD * f * (from + i) / kSr;
        re += w * x[(size_t) (from + i)] * std::cos (ph);
        im -= w * x[(size_t) (from + i)] * std::sin (ph);
        ws += w;
    }
    return 2.0 * std::sqrt (re * re + im * im) / ws;
}

static double rmsOf (const std::vector<float>& x, int from, int to)
{
    to = std::min (to, (int) x.size());
    double s = 0;
    for (int i = from; i < to; ++i) s += (double) x[(size_t) i] * x[(size_t) i];
    return std::sqrt (s / std::max (1, to - from));
}

static double peakOf (const std::vector<float>& x, int from, int to)
{
    to = std::min (to, (int) x.size());
    double m = 0;
    for (int i = from; i < to; ++i) m = std::max (m, (double) std::fabs (x[(size_t) i]));
    return m;
}

static double spectralCentroid (const std::vector<float>& x, int from, int to, double lo = 120.0, double hi = 4000.0)
{
    double num = 0, den = 0;
    for (double f = lo; f <= hi; f += 12.0)
    {
        const double a = amplitudeAt (x, from, to, f);
        num += f * a * a;
        den += a * a;
    }
    return num / std::max (den, 1e-30);
}

static double dbOf (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1e-12)); }

// --- engine runner ---------------------------------------------------------------

struct RunResult { std::vector<float> out; std::vector<float> outR; double latencyMs = 0; };

static RunResult run (const std::vector<float>& in, EngineParams p, int channels = 1,
                      const std::function<void (EngineParams&, int)>& perChunk = nullptr)
{
    PitchEngine e;
    e.prepare (kSr);

    RunResult res;
    res.out.assign (in.size(), 0.0f);
    if (channels == 2)
        res.outR.assign (in.size(), 0.0f);
    res.latencyMs = 1000.0 * e.getLatencySamples() / kSr;

    const int block = 64;
    for (int pos = 0; pos < (int) in.size(); pos += block)
    {
        const int n = std::min (block, (int) in.size() - pos);
        if (perChunk) perChunk (p, pos);
        const float* ins[2] = { in.data() + pos, nullptr };
        float* outs[2] = { res.out.data() + pos, nullptr };
        if (channels == 2)
        {
            ins[1] = in.data() + pos;
            outs[1] = res.outR.data() + pos;
        }
        e.processBlock (ins, outs, channels, n, p);
    }
    return res;
}

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; std::printf ("  FAIL: " __VA_ARGS__); std::printf ("\n"); } } while (0)

// --- pitch tests (run for both shifters) ------------------------------------------------

static void pitchTests (bool formant)
{
    std::printf ("\n=== pitch engine, %s shifter ===\n", formant ? "PSOLA (formant preserving)" : "granular");

    auto base = [formant] { EngineParams p; p.preserveFormants = formant; p.retuneMs = 10.0f; return p; };

    {   // in-tune passes
        auto x = makeSine (440.0, 2.0);
        EngineParams p = base(); p.scale = 0;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("1) steady 440 Hz in-tune -> %.2f Hz\n", hz);
        CHECK (std::fabs (centsBetween (hz, 440.0)) < 6.0, "in-tune note moved: %.2f Hz", hz);
    }
    {   // snap to scale note
        auto x = makeSine (452.0, 2.0);
        EngineParams p = base(); p.scale = 1;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("2) 452 Hz in C major -> %.2f Hz (target 440)\n", hz);
        CHECK (std::fabs (centsBetween (hz, 440.0)) < 10.0, "did not snap to A4: %.2f Hz", hz);
    }
    {   // chromatic snap upward
        auto x = makeSine (458.0, 2.0);
        EngineParams p = base(); p.scale = 0;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("3) 458 Hz chromatic -> %.2f Hz (target 466.16)\n", hz);
        CHECK (std::fabs (centsBetween (hz, 466.1638)) < 10.0, "wrong chromatic target: %.2f Hz", hz);
    }
    {   // vibrato flattened
        auto x = makeSine (440.0, 3.0, 0.4, 5.0, 40.0);
        EngineParams p = base(); p.scale = 1; p.retuneMs = 5.0f;

        double mnIn = 1e9, mxIn = 0;
        for (double t = 1.0; t < 2.3; t += 0.05)
        {
            double hz = estimateHz (x, (int) (t * kSr), (int) ((t + 0.12) * kSr));
            if (hz > 0) { mnIn = std::min (mnIn, hz); mxIn = std::max (mxIn, hz); }
        }
        auto r = run (x, p);
        double mn = 1e9, mx = 0;
        for (double t = 1.0; t < 2.3; t += 0.05)
        {
            double hz = estimateHz (r.out, (int) (t * kSr), (int) ((t + 0.12) * kSr));
            if (hz > 0) { mn = std::min (mn, hz); mx = std::max (mx, hz); }
        }
        const double spreadIn = centsBetween (mxIn, mnIn), spreadOut = centsBetween (mx, mn);
        std::printf ("4) vibrato +-40c: input spread %.1f c, output spread %.1f c\n", spreadIn, spreadOut);
        CHECK (spreadOut < spreadIn * 0.4, "vibrato not corrected enough: %.1f vs %.1f", spreadOut, spreadIn);
    }
    {   // step change
        auto a = makeSine (440.0, 1.5);
        auto b = makeSine (493.88, 1.5);
        a.insert (a.end(), b.begin(), b.end());
        EngineParams p = base(); p.scale = 1; p.retuneMs = 5.0f;
        auto r = run (a, p);
        const double hz1 = estimateHz (r.out, (int) (1.0 * kSr), (int) (1.4 * kSr));
        const double hz2 = estimateHz (r.out, (int) (1.5 * kSr) + 3000, (int) (2.9 * kSr));
        std::printf ("5) A4 -> B4 step: %.2f Hz then %.2f Hz\n", hz1, hz2);
        CHECK (std::fabs (centsBetween (hz1, 440.0)) < 10.0, "first note wrong: %.2f", hz1);
        CHECK (std::fabs (centsBetween (hz2, 493.88)) < 12.0, "second note wrong: %.2f", hz2);
    }
    {   // amount 0 and bypass
        auto x = makeSine (452.0, 2.0);
        EngineParams p = base(); p.scale = 1; p.amount = 0.0f;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("6) amount 0: 452 Hz -> %.2f Hz\n", hz);
        CHECK (std::fabs (centsBetween (hz, 452.0)) < 8.0, "amount=0 changed pitch: %.2f", hz);

        EngineParams q = base(); q.scale = 1; q.bypass = true;
        auto r2 = run (x, q);
        const double hz2 = estimateHz (r2.out, (int) (1.2 * kSr), (int) (1.8 * kSr));
        std::printf ("7) bypass: 452 Hz -> %.2f Hz\n", hz2);
        CHECK (std::fabs (centsBetween (hz2, 452.0)) < 5.0, "bypass changed pitch: %.2f", hz2);
    }
    {   // transpose
        auto x = makeSine (440.0, 2.0);
        EngineParams p = base(); p.scale = 1; p.transpose = 3;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("8) transpose +3 on 440 Hz -> %.2f Hz (target 523.25)\n", hz);
        CHECK (std::fabs (centsBetween (hz, 523.2511)) < 12.0, "transpose wrong: %.2f", hz);
    }
    {   // stereo
        auto x = makeSine (452.0, 2.0);
        EngineParams p = base(); p.scale = 1;
        auto r = run (x, p, 2);
        bool finite = true;
        for (float v : r.out)  if (! std::isfinite (v)) finite = false;
        for (float v : r.outR) if (! std::isfinite (v)) finite = false;
        float maxDiff = 0.0f;
        for (size_t i = 0; i < r.out.size(); ++i) maxDiff = std::max (maxDiff, std::fabs (r.out[i] - r.outR[i]));
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("9) stereo run finite=%d, L/R diff=%.6f, pitch %.2f Hz\n", (int) finite, maxDiff, hz);
        CHECK (finite, "non-finite output in stereo run");
        CHECK (maxDiff == 0.0f, "L/R differ");
        CHECK (std::fabs (centsBetween (hz, 440.0)) < 10.0, "stereo run wrong pitch: %.2f", hz);
    }
}

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);

    {
        PitchEngine e; e.prepare (kSr);
        std::printf ("engine latency: %d samples (%.1f ms @ 48k), analysis delay %d\n",
                     e.getLatencySamples(), 1000.0 * e.getLatencySamples() / kSr, e.getAnalysisDelaySamples());
    }

    pitchTests (true);
    pitchTests (false);

    std::printf ("\n=== latency / formants / external target ===\n");

    {   // latency alignment (bypass, impulse)
        std::vector<float> x (24000, 0.0f);
        x[5000] = 1.0f;
        EngineParams p; p.bypass = true;
        auto r = run (x, p);
        int peak = 0; float mx = 0;
        for (int i = 0; i < (int) r.out.size(); ++i)
            if (std::fabs (r.out[(size_t) i]) > mx) { mx = std::fabs (r.out[(size_t) i]); peak = i; }
        PitchEngine e; e.prepare (kSr);
        std::printf ("10) impulse delay %d samples (reported latency %d)\n", peak - 5000, e.getLatencySamples());
        CHECK (std::abs ((peak - 5000) - e.getLatencySamples()) < 64, "latency mismatch");
    }

    {   // formants: PSOLA keeps the spectral envelope, granular moves it
        auto x = makeVowel (150.0, 1000.0, 2.5);
        const int a = (int) (1.2 * kSr), b = (int) (2.2 * kSr);
        const double cIn = spectralCentroid (x, a, b);

        EngineParams p; p.scale = 0; p.transpose = 4; p.retuneMs = 5.0f;
        p.preserveFormants = true;
        auto rp = run (x, p);
        p.preserveFormants = false;
        auto rg = run (x, p);

        const double f0p = estimateHz (rp.out, a, b), f0g = estimateHz (rg.out, a, b);
        const double cP = spectralCentroid (rp.out, a, b), cG = spectralCentroid (rg.out, a, b);
        std::printf ("11) vowel 150 Hz +4 st: f0 PSOLA %.1f / granular %.1f Hz\n", f0p, f0g);
        std::printf ("    spectral centroid: input %.0f Hz, PSOLA %.0f Hz (%+.1f%%), granular %.0f Hz (%+.1f%%)\n",
                     cIn, cP, 100.0 * (cP / cIn - 1.0), cG, 100.0 * (cG / cIn - 1.0));
        CHECK (std::fabs (centsBetween (f0p, 150.0 * std::exp2 (4.0 / 12.0))) < 60.0, "PSOLA f0 wrong: %.1f", f0p);
        CHECK (std::fabs (cP / cIn - 1.0) < 0.12, "PSOLA moved the formants too much");
        CHECK (cG / cIn - 1.0 > 0.08, "granular unexpectedly kept formants");
    }

    {   // external (MIDI) target: 452 Hz sung, notes A4 then B4
        auto x = makeSine (452.0, 3.0);
        EngineParams p; p.targetSource = 1; p.retuneMs = 8.0f;
        auto r = run (x, p, 1, [] (EngineParams& q, int pos) { q.externalMidi = (pos < (int) (1.5 * kSr)) ? 69.0f : 71.0f; });
        const double hz1 = estimateHz (r.out, (int) (1.0 * kSr), (int) (1.4 * kSr));
        const double hz2 = estimateHz (r.out, (int) (1.5 * kSr) + 5000, (int) (2.9 * kSr));
        std::printf ("12) MIDI target A4 -> B4 on 452 Hz input: %.2f Hz then %.2f Hz (440 / 493.88)\n", hz1, hz2);
        CHECK (std::fabs (centsBetween (hz1, 440.0)) < 12.0, "MIDI note 1 wrong: %.2f", hz1);
        CHECK (std::fabs (centsBetween (hz2, 493.88)) < 15.0, "MIDI note 2 wrong: %.2f", hz2);
    }

    {   // octave matching: singer is an octave below the MIDI note
        auto x = makeSine (225.0, 2.0);
        EngineParams p; p.targetSource = 1; p.retuneMs = 8.0f; p.externalMidi = 69.0f;
        p.octaveMatch = true;
        auto r1 = run (x, p);
        p.octaveMatch = false;
        auto r2 = run (x, p);
        const double h1 = estimateHz (r1.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        const double h2 = estimateHz (r2.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("13) 225 Hz vs MIDI A4: octave match -> %.2f Hz (220), off -> %.2f Hz (440)\n", h1, h2);
        CHECK (std::fabs (centsBetween (h1, 220.0)) < 12.0, "octave match wrong: %.2f", h1);
        CHECK (std::fabs (centsBetween (h2, 440.0)) < 20.0, "no octave match wrong: %.2f", h2);
    }

    {   // no MIDI note active -> singer left alone
        auto x = makeSine (452.0, 2.0);
        EngineParams p; p.targetSource = 1; p.externalMidi = -1.0f; p.retuneMs = 8.0f;
        auto r = run (x, p);
        const double hz = estimateHz (r.out, (int) (1.2 * kSr), (int) (1.9 * kSr));
        std::printf ("14) MIDI source but no note: 452 Hz -> %.2f Hz\n", hz);
        CHECK (std::fabs (centsBetween (hz, 452.0)) < 8.0, "no-note case changed pitch: %.2f", hz);
    }

    std::printf ("\n=== melody map ===\n");
    {
        std::vector<MelodyNote> notes = { { 0.0, 1.0, 60 }, { 0.5, 1.5, 64 }, { 2.0, 3.0, 67 }, { 3.0, 4.0, 67 } };
        auto m = MelodyMap::fromNotes (notes);
        std::printf ("15) segments: %d, length %.1f s\n", m.numSegments(), m.lengthSeconds());
        CHECK (m.pitchAt (0.2) == 60, "t=0.2 expected 60, got %d", m.pitchAt (0.2));
        CHECK (m.pitchAt (0.7) == 64, "t=0.7 expected 64 (highest wins), got %d", m.pitchAt (0.7));
        CHECK (m.pitchAt (1.2) == 64, "t=1.2 expected 64, got %d", m.pitchAt (1.2));
        CHECK (m.pitchAt (1.7) == -1, "t=1.7 expected silence, got %d", m.pitchAt (1.7));
        CHECK (m.pitchAt (3.5) == 67, "t=3.5 expected 67, got %d", m.pitchAt (3.5));
        CHECK (m.pitchAt (4.5) == -1, "t=4.5 expected silence");
        CHECK (m.numSegments() == 3, "expected 3 segments (equal neighbours merged), got %d", m.numSegments());
    }

    // ------------------------------------------------------------------------------------------------
    std::printf ("\n=== vocal chain ===\n");

    auto runChain = [] (std::vector<float> L, std::vector<float> R, const ChainParams& p, int nCh)
    {
        VocalChain c;
        c.prepare (kSr);
        std::vector<std::vector<float>> out (2);
        out[0] = L; out[1] = nCh > 1 ? R : std::vector<float>();
        const int block = 512;
        for (int pos = 0; pos < (int) L.size(); pos += block)
        {
            const int n = std::min (block, (int) L.size() - pos);
            float* ptr[2] = { out[0].data() + pos, nCh > 1 ? out[1].data() + pos : nullptr };
            c.processPre (ptr, nCh, n, p);
            c.processPost (ptr, nCh, n, p);
        }
        return out;
    };

    auto allFinite = [] (const std::vector<float>& v) { for (float x : v) if (! std::isfinite (x)) return false; return true; };

    {   // bypass == pure delay
        auto x = pureSine (500.0, 0.5, 0.3);
        ChainParams p; p.bypass = true;
        auto o = runChain (x, {}, p, 1);
        VocalChain c; c.prepare (kSr);
        const int lat = c.getLatencySamples();
        double maxErr = 0;
        for (int i = lat + 10; i < (int) x.size(); ++i) maxErr = std::max (maxErr, (double) std::fabs (o[0][(size_t) i] - x[(size_t) (i - lat)]));
        std::printf ("16) chain bypass: pure delay of %d samples, max error %.2e\n", lat, maxErr);
        CHECK (maxErr < 1e-6, "bypass is not transparent");
    }
    {   // HPF
        auto lo = pureSine (40.0, 1.0, 0.3), mid = pureSine (1000.0, 1.0, 0.3);
        ChainParams p; p.hpfHz = 120.0f;
        auto a = runChain (lo, {}, p, 1), b = runChain (mid, {}, p, 1);
        const double dl = dbOf (rmsOf (a[0], 24000, 48000) / rmsOf (lo, 24000, 48000));
        const double dm = dbOf (rmsOf (b[0], 24000, 48000) / rmsOf (mid, 24000, 48000));
        std::printf ("17) HPF 120 Hz: 40 Hz %.1f dB, 1 kHz %.2f dB\n", dl, dm);
        CHECK (dl < -15.0, "40 Hz not attenuated enough: %.1f dB", dl);
        CHECK (std::fabs (dm) < 0.5, "1 kHz altered: %.2f dB", dm);
    }
    {   // gate
        std::mt19937 rng (7);
        std::normal_distribution<float> nd (0.0f, 1.0f);
        std::vector<float> x ((size_t) (2.0 * kSr));
        for (int i = 0; i < (int) x.size(); ++i)
        {
            const bool loud = i > (int) kSr;
            x[(size_t) i] = nd (rng) * (loud ? 0.1f : 0.001f);
        }
        ChainParams p; p.hpfHz = 20.0f; p.gateThreshDb = -45.0f;
        auto o = runChain (x, {}, p, 1);
        const double quiet = dbOf (rmsOf (o[0], 24000, 40000) / rmsOf (x, 24000, 40000));
        const double loud  = dbOf (rmsOf (o[0], 60000, 90000) / rmsOf (x, 60000, 90000));
        std::printf ("18) gate -45 dB: quiet part %.1f dB, loud part %.2f dB\n", quiet, loud);
        CHECK (quiet < -15.0, "gate does not close: %.1f dB", quiet);
        CHECK (std::fabs (loud) < 0.6, "gate alters loud part: %.2f dB", loud);
    }
    {   // EQ
        auto s3k = pureSine (3000.0, 1.0, 0.1), s300 = pureSine (300.0, 1.0, 0.1), s12k = pureSine (12000.0, 1.0, 0.1);
        ChainParams p; p.hpfHz = 20.0f; p.eqPresDb = 6.0f; p.eqMudDb = -6.0f; p.eqAirDb = 6.0f;
        auto a = runChain (s3k, {}, p, 1), b = runChain (s300, {}, p, 1), c = runChain (s12k, {}, p, 1);
        const double g3 = dbOf (rmsOf (a[0], 24000, 48000) / rmsOf (s3k, 24000, 48000));
        const double g300 = dbOf (rmsOf (b[0], 24000, 48000) / rmsOf (s300, 24000, 48000));
        const double g12 = dbOf (rmsOf (c[0], 24000, 48000) / rmsOf (s12k, 24000, 48000));
        std::printf ("19) EQ: 3 kHz %+.2f dB (+6), 300 Hz %+.2f dB (-6), 12 kHz %+.2f dB (>+4)\n", g3, g300, g12);
        CHECK (std::fabs (g3 - 6.0) < 1.0, "presence gain off: %.2f", g3);
        CHECK (std::fabs (g300 + 6.0) < 1.0, "mud cut off: %.2f", g300);
        CHECK (g12 > 4.0, "air shelf too weak: %.2f", g12);
    }
    {   // compressor
        auto x = pureSine (1000.0, 1.5, 0.5);   // -6 dBFS peak
        ChainParams p; p.hpfHz = 20.0f; p.compThreshDb = -20.0f; p.compRatio = 4.0f; p.compAttackMs = 1.0f; p.compReleaseMs = 50.0f;
        VocalChain c; c.prepare (kSr);
        std::vector<float> o = x;
        float maxGr = 0;
        for (int pos = 0; pos < (int) o.size(); pos += 512)
        {
            const int n = std::min (512, (int) o.size() - pos);
            float* ptr[1] = { o.data() + pos };
            c.processPre (ptr, 1, n, p); c.processPost (ptr, 1, n, p);
            if (pos > 48000) maxGr = std::max (maxGr, c.getCompressorReductionDb());
        }
        const double pk = peakOf (o, 48000, 70000);
        const double expected = 0.5 * std::pow (10.0, -10.5 / 20.0);
        std::printf ("20) compressor: output peak %.3f (expected ~%.3f), meter %.1f dB (expected ~10.5)\n", pk, expected, maxGr);
        CHECK (std::fabs (dbOf (pk / expected)) < 1.5, "compression amount off");
        CHECK (std::fabs (maxGr - 10.5) < 2.0, "meter wrong");
    }
    {   // limiter
        auto x = pureSine (800.0, 1.0, 2.0);
        ChainParams p; p.hpfHz = 20.0f;
        auto o = runChain (x, {}, p, 1);
        const double pk = peakOf (o[0], 2000, 48000);
        std::printf ("21) limiter: input peak 2.0 -> output peak %.4f (ceiling 0.8913)\n", pk);
        CHECK (pk <= 0.8914, "limiter ceiling exceeded: %.4f", pk);
        CHECK (pk > 0.80, "limiter over-reduces: %.4f", pk);
        CHECK (allFinite (o[0]), "non-finite output");
    }
    {   // reverb tail
        std::vector<float> x ((size_t) (2.0 * kSr), 0.0f);
        std::mt19937 rng (3);
        std::normal_distribution<float> nd (0.0f, 0.2f);
        for (int i = 0; i < 2400; ++i) x[(size_t) i] = nd (rng);
        ChainParams p; p.hpfHz = 20.0f; p.revMix = 0.5f; p.revDecay = 0.6f;
        auto a = runChain (x, x, p, 2);
        p.revMix = 0.0f;
        auto b = runChain (x, x, p, 2);
        const double tailOn  = rmsOf (a[0], 24000, 48000);
        const double tailOff = rmsOf (b[0], 24000, 48000);
        const double burst   = rmsOf (x, 0, 2400);
        std::printf ("22) reverb: tail RMS (0.5-1.0 s) %.5f vs %.7f without; burst RMS %.3f\n", tailOn, tailOff, burst);
        CHECK (tailOn > 1e-4, "no reverb tail: %.6f", tailOn);
        CHECK (tailOff < 1e-6, "tail present with reverb off");
        CHECK (tailOn < burst, "reverb tail louder than the source");
        CHECK (allFinite (a[0]) && allFinite (a[1]), "non-finite reverb output");
    }
    {   // delay echo position
        std::vector<float> x ((size_t) (1.5 * kSr), 0.0f);
        x[1000] = 0.5f;
        ChainParams p; p.hpfHz = 20.0f; p.dlyMix = 0.6f; p.dlyDivision = 1; p.bpm = 120.0; p.dlyFeedback = 0.0f;
        auto o = runChain (x, x, p, 2);
        // echo 1: left channel at 0.25 s after the dry impulse (in the left channel)
        VocalChain c; c.prepare (kSr);
        const int lat = c.getLatencySamples();
        const int expect = 1000 + lat + (int) (0.25 * kSr);
        int pk = 0; float mx = 0;
        for (int i = 1000 + lat + 2000; i < (int) o[0].size(); ++i)
            if (std::fabs (o[0][(size_t) i]) > mx) { mx = std::fabs (o[0][(size_t) i]); pk = i; }
        std::printf ("23) delay 1/8 @120 bpm: echo at sample %d (expected %d), level %.3f\n", pk, expect, mx);
        CHECK (std::abs (pk - expect) < 150, "echo position wrong");
        CHECK (mx > 0.05f, "echo too quiet");
    }
    {   // doubler widens
        std::mt19937 rng (11);
        std::normal_distribution<float> nd (0.0f, 0.1f);
        std::vector<float> x ((size_t) (1.0 * kSr));
        for (auto& v : x) v = nd (rng);
        ChainParams p; p.hpfHz = 20.0f; p.doubler = 1.0f;
        auto a = runChain (x, x, p, 2);
        p.doubler = 0.0f;
        auto b = runChain (x, x, p, 2);
        double dA = 0, dB = 0;
        for (int i = 20000; i < 40000; ++i) { dA += std::fabs (a[0][(size_t) i] - a[1][(size_t) i]); dB += std::fabs (b[0][(size_t) i] - b[1][(size_t) i]); }
        std::printf ("24) doubler: |L-R| sum %.3f with, %.6f without\n", dA, dB);
        CHECK (dA > 10.0 * (dB + 1e-3), "doubler does not decorrelate L/R");
        CHECK (dB < 1e-3, "L/R differ with doubler off");
    }
    {   // saturation adds harmonics
        auto x = pureSine (400.0, 1.0, 0.6);
        ChainParams p; p.hpfHz = 20.0f;
        auto a = runChain (x, {}, p, 1);
        p.saturation = 1.0f;
        auto b = runChain (x, {}, p, 1);
        const double h3a = amplitudeAt (a[0], 24000, 40000, 1200.0), h3b = amplitudeAt (b[0], 24000, 40000, 1200.0);
        std::printf ("25) saturation: 3rd harmonic %.5f -> %.5f\n", h3a, h3b);
        CHECK (h3b > 20.0 * (h3a + 1e-5), "no harmonic content added");
    }
    {   // de-esser
        auto sib = pureSine (7000.0, 1.0, 0.3), vow = pureSine (500.0, 1.0, 0.3);
        ChainParams p; p.hpfHz = 20.0f; p.deess = 1.0f;
        auto a = runChain (sib, {}, p, 1), b = runChain (vow, {}, p, 1);
        const double ds = dbOf (rmsOf (a[0], 24000, 48000) / rmsOf (sib, 24000, 48000));
        const double dv = dbOf (rmsOf (b[0], 24000, 48000) / rmsOf (vow, 24000, 48000));
        std::printf ("26) de-esser: 7 kHz %.1f dB, 500 Hz %.2f dB\n", ds, dv);
        CHECK (ds < -3.0, "sibilance not reduced: %.1f", ds);
        CHECK (std::fabs (dv) < 0.5, "vowel altered: %.2f", dv);
    }
    {   // full-chain stability on a loud, busy preset
        std::mt19937 rng (5);
        std::normal_distribution<float> nd (0.0f, 0.3f);
        std::vector<float> x ((size_t) (3.0 * kSr)), y = x;
        for (size_t i = 0; i < x.size(); ++i) { x[i] = nd (rng) + (float) std::sin (0.05 * i); y[i] = x[i] * 0.8f; }
        ChainParams p; p.gateThreshDb = -55.0f; p.deess = 0.5f; p.eqLowDb = 2; p.eqMudDb = -3; p.eqPresDb = 3; p.eqAirDb = 3;
        p.compRatio = 4.0f; p.compMakeupDb = 6.0f; p.saturation = 0.5f; p.doubler = 0.5f;
        p.revMix = 0.3f; p.dlyMix = 0.3f; p.dlyFeedback = 0.6f; p.outGainDb = 6.0f;
        auto o = runChain (x, y, p, 2);
        const double pk = std::max (peakOf (o[0], 0, (int) o[0].size()), peakOf (o[1], 0, (int) o[1].size()));
        std::printf ("27) full chain, loud noise: finite=%d, peak %.4f\n", (int) (allFinite (o[0]) && allFinite (o[1])), pk);
        CHECK (allFinite (o[0]) && allFinite (o[1]), "non-finite output");
        CHECK (pk <= 0.8914, "peak above ceiling: %.4f", pk);
    }

    // ======================= audio-to-melody (LEARN from the minus) ====================
    {
        const auto midiHz = [] (int m) { return 440.0 * std::exp2 ((m - 69) / 12.0); };
        const auto addNote = [midiHz] (std::vector<float>& x, double startSec, double durSec, int midi, float amp, int harmonics)
        {
            const int s0 = (int) (startSec * kSr), n = (int) (durSec * kSr);
            const double f0 = midiHz (midi);
            const int fade = (int) (0.008 * kSr);
            for (int i = 0; i < n && s0 + i < (int) x.size(); ++i)
            {
                double v = 0.0;
                for (int h = 1; h <= harmonics; ++h)
                    v += std::sin (2.0 * kPiD * f0 * h * i / kSr) / (double) h;
                float e = 1.0f;
                if (i < fade) e = (float) i / (float) fade;
                if (i > n - fade) e = (float) (n - i) / (float) fade;
                x[(size_t) (s0 + i)] += amp * e * (float) v;
            }
        };

        // 28) melody over a pad + bass: A minor (A4 C5 E5 D5 C5 B4 A4)
        std::vector<float> x ((size_t) (4.0 * kSr), 0.0f);
        const int melody[] = { 69, 72, 76, 74, 72, 71, 69 };
        for (int i = 0; i < 7; ++i)
            addNote (x, i * 0.5, 0.48, melody[i], 0.20f, 4);
        addNote (x, 0.0, 4.0, 45, 0.10f, 1);                     // bass A2
        addNote (x, 0.0, 4.0, 57, 0.05f, 1);                     // pad A3 C4 E4
        addNote (x, 0.0, 4.0, 60, 0.05f, 1);
        addNote (x, 0.0, 4.0, 64, 0.05f, 1);

        const auto res = extractMelodyFromAudio (x.data(), (int) x.size(), kSr);

        int matched = 0;
        for (int i = 0; i < 7; ++i)
        {
            const double t = i * 0.5 + 0.25;
            for (const auto& n : res.notes)
                if (t >= n.start && t < n.end && n.pitch == melody[i]) { ++matched; break; }
        }

        std::printf ("28) learn from minus: %d notes, %d/7 melody notes matched, key %d scale %d (conf %.2f)\n",
                     (int) res.notes.size(), matched, res.key, res.scaleIndex, res.keyConfidence);
        CHECK (matched >= 6, "melody not detected: %d/7", matched);
        CHECK (res.key == 9 && res.scaleIndex == 2, "wrong key: %d %d (expected A minor 9/2)", res.key, res.scaleIndex);
        CHECK (res.keyConfidence > 0.5f, "weak key confidence: %.2f", res.keyConfidence);

        const auto map = MelodyMap::fromNotes (res.notes);
        CHECK (map.pitchAt (0.25) == 69 && map.pitchAt (1.25) == 76, "learned map lookup wrong");

        // 29) C major scale, dry melody
        std::vector<float> y ((size_t) (3.0 * kSr), 0.0f);
        const int scale[] = { 60, 62, 64, 65, 67, 69 };
        for (int i = 0; i < 6; ++i)
            addNote (y, i * 0.5, 0.48, scale[i], 0.3f, 5);

        const auto r2 = extractMelodyFromAudio (y.data(), (int) y.size(), kSr);
        std::printf ("29) C major scale: %d notes, key %d scale %d (conf %.2f)\n",
                     (int) r2.notes.size(), r2.key, r2.scaleIndex, r2.keyConfidence);
        CHECK (r2.notes.size() == 6, "scale notes: %d", (int) r2.notes.size());
        CHECK (r2.key == 0 && r2.scaleIndex == 1, "wrong key: %d %d (expected C major 0/1)", r2.key, r2.scaleIndex);

        // 30) silence gives no melody
        std::vector<float> z ((size_t) (2.0 * kSr), 0.0f);
        const auto r3 = extractMelodyFromAudio (z.data(), (int) z.size(), kSr);
        std::printf ("30) silence: %d notes\n", (int) r3.notes.size());
        CHECK (r3.notes.empty(), "notes from silence");
    }

    // ======================= timing quantization (onset nudge) ==========================
    {
        const auto makeBursts = [&] (const std::vector<double>& starts, double lenSec, double durSec)
        {
            std::vector<float> x ((size_t) (durSec * kSr), 0.0f);
            for (double st : starts)
            {
                const int s0 = (int) (st * kSr), n = (int) (lenSec * kSr);
                for (int i = 0; i < n && s0 + i < (int) x.size(); ++i)
                    x[(size_t) (s0 + i)] = 0.4f * (float) std::sin (2.0 * kPiD * 440.0 * i / kSr);
            }
            return x;
        };

        const auto runNudge = [&] (std::vector<float> in, bool enabled, float strength, float maxShiftMs,
                                   bool playing, int& latencyOut)
        {
            TimingNudge tn;
            tn.prepare (kSr, 1);
            latencyOut = tn.getLatencySamples();
            std::vector<float> out ((size_t) in.size(), 0.0f);
            const int BS = 128;
            for (size_t s = 0; s + BS <= in.size(); s += BS)
            {
                float* ptr = in.data() + s;
                TimingParams tp;
                tp.enabled = enabled; tp.strength = strength; tp.maxShiftMs = maxShiftMs;
                tp.beatsPerStep = 0.5f; tp.playing = playing; tp.hasTransport = true;
                tp.bpm = 120.0; tp.ppq = ((double) s / kSr) * 120.0 / 60.0;    // 1/8 grid = 0.25 s
                tn.process (&ptr, 1, BS, tp);
                std::copy (ptr, ptr + BS, out.begin() + (long) s);
            }
            return out;
        };

        const auto onsetAfterLatency = [&] (const std::vector<float>& y, int lat)
        {
            for (int i = lat; i < (int) y.size(); ++i)
                if (std::fabs (y[(size_t) i]) > 0.1f)
                    return (i - lat) / kSr;
            return -1.0;
        };

        int lat = 0;

        // 31) late onset 0.52 s -> snapped to 0.50 s
        auto yLate = runNudge (makeBursts ({ 0.52 }, 0.20, 2.0), true, 1.0f, 35.0f, true, lat);
        const double tLate = onsetAfterLatency (yLate, lat);
        std::printf ("31) timing: late onset 0.52 -> %.4f s (grid 0.250, latency %.1f ms)\n", tLate, lat * 1000.0 / kSr);
        CHECK (std::fabs (tLate - 0.50) < 0.006, "late onset not snapped: %.4f", tLate);

        // 32) early onset 0.48 s -> snapped to 0.50 s
        auto yEarly = runNudge (makeBursts ({ 0.48 }, 0.20, 2.0), true, 1.0f, 35.0f, true, lat);
        const double tEarly = onsetAfterLatency (yEarly, lat);
        std::printf ("32) timing: early onset 0.48 -> %.4f s\n", tEarly);
        CHECK (std::fabs (tEarly - 0.50) < 0.006, "early onset not snapped: %.4f", tEarly);

        // 33) disabled / stopped transport: untouched (only the fixed latency)
        auto yOff = runNudge (makeBursts ({ 0.52 }, 0.20, 2.0), false, 1.0f, 35.0f, true, lat);
        auto yStop = runNudge (makeBursts ({ 0.52 }, 0.20, 2.0), true, 1.0f, 35.0f, false, lat);
        std::printf ("33) timing off: %.4f s, transport stopped: %.4f s (both want 0.520)\n",
                     onsetAfterLatency (yOff, lat), onsetAfterLatency (yStop, lat));
        CHECK (std::fabs (onsetAfterLatency (yOff, lat) - 0.52) < 0.003, "off changed timing");
        CHECK (std::fabs (onsetAfterLatency (yStop, lat) - 0.52) < 0.003, "stopped changed timing");

        // 34) strength 50 % -> half of the shift: 0.52 -> 0.51
        auto yHalf = runNudge (makeBursts ({ 0.52 }, 0.20, 2.0), true, 0.5f, 35.0f, true, lat);
        std::printf ("34) timing strength 50%%: 0.52 -> %.4f s (want 0.510)\n", onsetAfterLatency (yHalf, lat));
        CHECK (std::fabs (onsetAfterLatency (yHalf, lat) - 0.51) < 0.006, "strength scaling wrong");

        // 35) range 10 ms -> partial shift: 0.52 -> 0.51
        auto yRange = runNudge (makeBursts ({ 0.52 }, 0.20, 2.0), true, 1.0f, 10.0f, true, lat);
        std::printf ("35) timing range 10 ms: 0.52 -> %.4f s (want 0.510)\n", onsetAfterLatency (yRange, lat));
        CHECK (std::fabs (onsetAfterLatency (yRange, lat) - 0.51) < 0.006, "range limiting wrong");

        // 36) two bursts: 0.53 -> 0.50 and 1.04 -> 1.00 (no drift)
        auto yTwo = runNudge (makeBursts ({ 0.53, 1.04 }, 0.15, 2.0), true, 1.0f, 35.0f, true, lat);
        const double t1 = onsetAfterLatency (yTwo, lat);
        double t2 = -1.0;
        for (int i = lat + (int) (0.7 * kSr); i < (int) yTwo.size(); ++i)
            if (std::fabs (yTwo[(size_t) i]) > 0.1f) { t2 = (i - lat) / kSr; break; }
        std::printf ("36) timing two bursts: %.4f s (want 0.50), %.4f s (want 1.00)\n", t1, t2);
        CHECK (std::fabs (t1 - 0.50) < 0.006, "first onset: %.4f", t1);
        CHECK (std::fabs (t2 - 1.00) < 0.006, "second onset: %.4f", t2);

        // 37) audio content is preserved when the timing stage is off (only delayed)
        {
            std::vector<float> in = makeBursts ({ 0.52 }, 0.20, 1.0);
            int lat2 = 0;
            auto y = runNudge (in, false, 1.0f, 35.0f, true, lat2);
            double maxErr = 0.0;
            for (int i = 0; i + lat2 < (int) in.size(); ++i)
                maxErr = std::max (maxErr, (double) std::fabs (y[(size_t) (i + lat2)] - in[(size_t) i]));
            std::printf ("37) timing off: passthrough error %.2e\n", maxErr);
            CHECK (maxErr < 1.0e-4, "passthrough not transparent: %.2e", maxErr);
        }
    }

    std::printf (failures == 0 ? "\nALL TESTS PASSED\n" : "\n%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
