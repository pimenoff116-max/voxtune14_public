#include "VocalChain.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace voxtune
{

namespace
{
    constexpr double kPiD = 3.14159265358979323846;
    constexpr int    kMaxCh = 2;

    inline float dbToLin (float db)  { return std::pow (10.0f, db * 0.05f); }
    inline float linToDb (float lin) { return 20.0f * std::log10 (std::max (lin, 1.0e-9f)); }
    inline float coeffMs (double ms, double sr)
    {
        return ms <= 0.0 ? 0.0f : (float) std::exp (-1.0 / (ms * 0.001 * sr));
    }
    inline int pow2ceil (int v) { int p = 1; while (p < v) p <<= 1; return p; }

    //==========================================================================
    struct Biquad
    {
        enum Type { LowPass, HighPass, BandPass, Peak, LowShelf, HighShelf };

        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;

        void reset() { z1 = z2 = 0.0; }

        void set (Type type, double fs, double f, double q, double gainDb)
        {
            f = std::clamp (f, 10.0, fs * 0.45);
            q = std::max (q, 0.1);
            const double w0 = 2.0 * kPiD * f / fs;
            const double cw = std::cos (w0), sw = std::sin (w0);
            const double alpha = sw / (2.0 * q);
            const double A = std::pow (10.0, gainDb / 40.0);

            double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;

            switch (type)
            {
                case HighPass:
                    B0 = (1 + cw) * 0.5; B1 = -(1 + cw); B2 = (1 + cw) * 0.5;
                    A0 = 1 + alpha; A1 = -2 * cw; A2 = 1 - alpha;
                    break;
                case LowPass:
                    B0 = (1 - cw) * 0.5; B1 = 1 - cw; B2 = (1 - cw) * 0.5;
                    A0 = 1 + alpha; A1 = -2 * cw; A2 = 1 - alpha;
                    break;
                case BandPass:
                    B0 = alpha; B1 = 0; B2 = -alpha;
                    A0 = 1 + alpha; A1 = -2 * cw; A2 = 1 - alpha;
                    break;
                case Peak:
                    B0 = 1 + alpha * A; B1 = -2 * cw; B2 = 1 - alpha * A;
                    A0 = 1 + alpha / A; A1 = -2 * cw; A2 = 1 - alpha / A;
                    break;
                case LowShelf:
                {
                    const double beta = 2.0 * std::sqrt (A) * (sw * 0.5 * std::sqrt (2.0));
                    B0 = A * ((A + 1) - (A - 1) * cw + beta);
                    B1 = 2 * A * ((A - 1) - (A + 1) * cw);
                    B2 = A * ((A + 1) - (A - 1) * cw - beta);
                    A0 = (A + 1) + (A - 1) * cw + beta;
                    A1 = -2 * ((A - 1) + (A + 1) * cw);
                    A2 = (A + 1) + (A - 1) * cw - beta;
                    break;
                }
                case HighShelf:
                {
                    const double beta = 2.0 * std::sqrt (A) * (sw * 0.5 * std::sqrt (2.0));
                    B0 = A * ((A + 1) + (A - 1) * cw + beta);
                    B1 = -2 * A * ((A - 1) + (A + 1) * cw);
                    B2 = A * ((A + 1) + (A - 1) * cw - beta);
                    A0 = (A + 1) - (A - 1) * cw + beta;
                    A1 = 2 * ((A - 1) - (A + 1) * cw);
                    A2 = (A + 1) - (A - 1) * cw - beta;
                    break;
                }
            }

            b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0;
            a1 = A1 / A0; a2 = A2 / A0;
        }

        inline float process (float x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return (float) y;
        }
    };

    //==========================================================================
    struct Gate
    {
        float env = 0.0f, gain = 1.0f;
        int   hold = 0;
        bool  open = true;

        void reset() { env = 0.0f; gain = 1.0f; hold = 0; open = true; }

        void process (float* const* ch, int nCh, int n, float thrDb, double sr)
        {
            if (thrDb <= -79.5f)
            {
                gain = 1.0f; open = true;
                return;
            }

            const float thr      = dbToLin (thrDb);
            const float closeThr = dbToLin (thrDb - 4.0f);
            const float envRel   = coeffMs (40.0, sr);
            const float atk      = coeffMs (1.5, sr);
            const float rel      = coeffMs (140.0, sr);
            const float range    = dbToLin (-30.0f);
            const int   holdN    = (int) (0.08 * sr);

            for (int i = 0; i < n; ++i)
            {
                float lvl = 0.0f;
                for (int c = 0; c < nCh; ++c)
                    lvl = std::max (lvl, std::fabs (ch[c][i]));

                env = std::max (lvl, env * envRel);

                if (env > thr)                      { open = true; hold = holdN; }
                else if (open && env < closeThr)    { if (hold > 0) --hold; else open = false; }

                const float target = open ? 1.0f : range;
                const float co = target > gain ? atk : rel;
                gain = co * gain + (1.0f - co) * target;

                for (int c = 0; c < nCh; ++c)
                    ch[c][i] *= gain;
            }
        }
    };

    //==========================================================================
    struct DeEsser
    {
        Biquad bp[kMaxCh];
        float env = 0.0f, g = 1.0f, peakRed = 0.0f;

        void reset() { for (auto& b : bp) b.reset(); env = 0.0f; g = 1.0f; peakRed = 0.0f; }
        void prepare (double sr) { for (auto& b : bp) b.set (Biquad::BandPass, sr, 6800.0, 1.1, 0.0); reset(); }

        void process (float* const* ch, int nCh, int n, float amount, double sr)
        {
            peakRed = 0.0f;
            if (amount <= 0.001f)
            {
                g = 1.0f; env = 0.0f;
                return;
            }

            const float thrDb = -22.0f - 12.0f * amount;
            const float ratio = 2.0f + 6.0f * amount;
            const float atk = coeffMs (0.4, sr), rel = coeffMs (30.0, sr);
            const float gAtk = coeffMs (0.6, sr), gRel = coeffMs (25.0, sr);

            for (int i = 0; i < n; ++i)
            {
                float sib[kMaxCh] = { 0.0f, 0.0f };
                float det = 0.0f;
                for (int c = 0; c < nCh; ++c)
                {
                    sib[c] = bp[c].process (ch[c][i]);
                    det = std::max (det, std::fabs (sib[c]));
                }

                env = det > env ? atk * env + (1.0f - atk) * det : rel * env + (1.0f - rel) * det;

                const float over = linToDb (env) - thrDb;
                const float grDb = over > 0.0f ? -std::min (12.0f, over * (1.0f - 1.0f / ratio)) : 0.0f;
                const float target = dbToLin (grDb);

                const float co = target < g ? gAtk : gRel;
                g = co * g + (1.0f - co) * target;
                peakRed = std::max (peakRed, -linToDb (g));

                for (int c = 0; c < nCh; ++c)
                    ch[c][i] += sib[c] * (g - 1.0f);
            }
        }
    };

    //==========================================================================
    struct Compressor
    {
        float grDb = 0.0f, peakRed = 0.0f;

        void reset() { grDb = 0.0f; peakRed = 0.0f; }

        void process (float* const* ch, int nCh, int n, const ChainParams& p, double sr)
        {
            peakRed = 0.0f;
            if (p.compRatio < 1.05f)
            {
                grDb = 0.0f;
                return;
            }

            const float thr = p.compThreshDb;
            const float slope = 1.0f / p.compRatio - 1.0f;
            const float W = 6.0f;                                   // soft knee width (dB)
            const float atk = coeffMs (p.compAttackMs, sr);
            const float rel = coeffMs (p.compReleaseMs, sr);
            const float makeup = dbToLin (p.compMakeupDb);

            for (int i = 0; i < n; ++i)
            {
                float lvl = 0.0f;
                for (int c = 0; c < nCh; ++c)
                    lvl = std::max (lvl, std::fabs (ch[c][i]));

                const float x = linToDb (lvl) - thr;
                float target;
                if (2.0f * x < -W)            target = 0.0f;
                else if (2.0f * std::fabs (x) <= W)
                {
                    const float t = x + W * 0.5f;
                    target = slope * t * t / (2.0f * W);
                }
                else                          target = slope * x;

                const float co = target < grDb ? atk : rel;
                grDb = co * grDb + (1.0f - co) * target;
                peakRed = std::max (peakRed, -grDb);

                const float gain = dbToLin (grDb) * makeup;
                for (int c = 0; c < nCh; ++c)
                    ch[c][i] *= gain;
            }
        }
    };

    //==========================================================================
    struct Doubler
    {
        std::vector<float> line;
        int mask = 0, pos = 0;
        double ph1 = 0.0, ph2 = 1.7;
        Biquad hp;

        void prepare (double sr)
        {
            line.assign ((size_t) pow2ceil ((int) (0.1 * sr)), 0.0f);
            mask = (int) line.size() - 1;
            hp.set (Biquad::HighPass, sr, 150.0, 0.707, 0.0);
            reset();
        }
        void reset() { std::fill (line.begin(), line.end(), 0.0f); pos = 0; hp.reset(); }

        float read (double delaySamples) const
        {
            const double rp = (double) pos - delaySamples;
            const double fl = std::floor (rp);
            const int i0 = (int) fl;
            const float fr = (float) (rp - fl);
            const float a = line[(size_t) (i0 & mask)];
            const float b = line[(size_t) ((i0 + 1) & mask)];
            return a + (b - a) * fr;
        }

        void process (float* const* ch, int n, float amt0, float amt1, double sr)
        {
            if (amt0 <= 0.0001f && amt1 <= 0.0001f)
                return;

            const double inc1 = 2.0 * kPiD * 0.31 / sr, inc2 = 2.0 * kPiD * 0.43 / sr;
            const double depth = 0.0012 * sr;

            for (int i = 0; i < n; ++i)
            {
                const float t = (float) (i + 1) / (float) n;
                const float amt = amt0 + (amt1 - amt0) * t;

                const float mono = hp.process (0.5f * (ch[0][i] + ch[1][i]));
                line[(size_t) (pos & mask)] = mono;

                const float v1 = read (0.019 * sr + depth * std::sin (ph1));
                const float v2 = read (0.027 * sr + depth * std::sin (ph2));
                ph1 += inc1; ph2 += inc2;

                ++pos;
                ch[0][i] += 0.65f * amt * v1;
                ch[1][i] += 0.65f * amt * v2;
            }
        }
    };

    //==========================================================================
    struct Reverb
    {
        struct Comb
        {
            std::vector<float> buf; int idx = 0; float store = 0.0f;
            void init (int size) { buf.assign ((size_t) std::max (1, size), 0.0f); idx = 0; store = 0.0f; }
            inline float process (float in, float fb, float damp)
            {
                const float out = buf[(size_t) idx];
                store = out * (1.0f - damp) + store * damp;
                buf[(size_t) idx] = in + store * fb;
                if (++idx >= (int) buf.size()) idx = 0;
                return out;
            }
        };
        struct Allpass
        {
            std::vector<float> buf; int idx = 0;
            void init (int size) { buf.assign ((size_t) std::max (1, size), 0.0f); idx = 0; }
            inline float process (float in)
            {
                const float b = buf[(size_t) idx];
                const float out = -in + b;
                buf[(size_t) idx] = in + b * 0.5f;
                if (++idx >= (int) buf.size()) idx = 0;
                return out;
            }
        };

        Comb combs[2][8];
        Allpass allp[2][4];
        std::vector<float> pre; int preMask = 0, prePos = 0;
        Biquad hp, lp;

        void prepare (double sr)
        {
            static const int combT[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
            static const int allT[4]  = { 556, 441, 341, 225 };
            const double k = sr / 44100.0;

            for (int c = 0; c < 2; ++c)
            {
                const int spread = c * 23;
                for (int i = 0; i < 8; ++i) combs[c][i].init ((int) ((combT[i] + spread) * k));
                for (int i = 0; i < 4; ++i) allp[c][i].init ((int) ((allT[i] + spread) * k));
            }

            pre.assign ((size_t) pow2ceil ((int) (0.25 * sr)), 0.0f);
            preMask = (int) pre.size() - 1;
            prePos = 0;
            hp.set (Biquad::HighPass, sr, 220.0, 0.707, 0.0);
            lp.set (Biquad::LowPass,  sr, 9000.0, 0.707, 0.0);
            hp.reset(); lp.reset();
        }

        void reset()
        {
            for (auto& r : combs) for (auto& c : r) { std::fill (c.buf.begin(), c.buf.end(), 0.0f); c.store = 0.0f; }
            for (auto& r : allp)  for (auto& a : r) std::fill (a.buf.begin(), a.buf.end(), 0.0f);
            std::fill (pre.begin(), pre.end(), 0.0f);
            hp.reset(); lp.reset();
        }

        inline void process (float inMono, float feedback, float damp, int preSamples, float& outL, float& outR)
        {
            pre[(size_t) (prePos & preMask)] = lp.process (hp.process (inMono));
            const float x = pre[(size_t) ((prePos - preSamples) & preMask)] * 0.015f;
            ++prePos;

            float l = 0.0f, r = 0.0f;
            for (int i = 0; i < 8; ++i)
            {
                l += combs[0][i].process (x, feedback, damp);
                r += combs[1][i].process (x, feedback, damp);
            }
            for (int i = 0; i < 4; ++i)
            {
                l = allp[0][i].process (l);
                r = allp[1][i].process (r);
            }
            outL = l; outR = r;
        }
    };

    //==========================================================================
    struct Delay
    {
        std::vector<float> line[2];
        int mask = 0, pos = 0;
        float curDelay = 0.0f;
        float lpState[2] = { 0.0f, 0.0f };
        bool  init = false;

        void prepare (double sr)
        {
            const int size = pow2ceil ((int) (3.3 * sr));
            for (auto& l : line) l.assign ((size_t) size, 0.0f);
            mask = size - 1;
            reset();
        }
        void reset()
        {
            for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
            pos = 0; curDelay = 0.0f; init = false;
            lpState[0] = lpState[1] = 0.0f;
        }

        float read (int ch, float delay) const
        {
            const float rp = (float) pos - delay;
            const float fl = std::floor (rp);
            const int i0 = (int) fl;
            const float fr = rp - fl;
            const float a = line[ch][(size_t) (i0 & mask)];
            const float b = line[ch][(size_t) ((i0 + 1) & mask)];
            return a + (b - a) * fr;
        }
    };

    //==========================================================================
    struct Limiter
    {
        std::vector<float> delayBuf[kMaxCh];
        std::vector<float> need;                 // required gain per input sample (ring)
        int N = 64, mask = 0, pos = 0;
        float g = 1.0f;
        float ceilingLin = 0.891f;               // -1 dBFS
        float peak = 0.0f;

        void prepare (double sr)
        {
            N = std::max (16, (int) std::lround (0.0015 * sr));
            const int size = pow2ceil (N * 2 + 8);
            mask = size - 1;
            for (auto& d : delayBuf) d.assign ((size_t) size, 0.0f);
            need.assign ((size_t) size, 1.0f);
            reset();
        }
        void reset()
        {
            for (auto& d : delayBuf) std::fill (d.begin(), d.end(), 0.0f);
            std::fill (need.begin(), need.end(), 1.0f);
            pos = 0; g = 1.0f; peak = 0.0f;
        }

        void process (float* const* ch, int nCh, int n, bool bypass, double sr)
        {
            const float atk = coeffMs (0.25, sr);
            const float rel = coeffMs (120.0, sr);
            peak = 0.0f;

            for (int i = 0; i < n; ++i)
            {
                float lvl = 0.0f;
                for (int c = 0; c < nCh; ++c)
                {
                    delayBuf[c][(size_t) (pos & mask)] = ch[c][i];
                    lvl = std::max (lvl, std::fabs (ch[c][i]));
                }
                need[(size_t) (pos & mask)] = (lvl > ceilingLin) ? ceilingLin / lvl : 1.0f;

                // minimum of the required gain over the look-ahead window
                float target = 1.0f;
                for (int k = 0; k < N; ++k)
                    target = std::min (target, need[(size_t) ((pos - k) & mask)]);

                if (bypass) target = 1.0f;

                const float co = target < g ? atk : rel;
                g = co * g + (1.0f - co) * target;

                const int rp = pos - (N - 1);
                for (int c = 0; c < nCh; ++c)
                {
                    float y = delayBuf[c][(size_t) (rp & mask)] * g;
                    if (! bypass)
                        y = std::clamp (y, -ceilingLin, ceilingLin);
                    ch[c][i] = y;
                    peak = std::max (peak, std::fabs (y));
                }
                ++pos;
            }
        }
    };

    //==========================================================================
    struct Smooth
    {
        float v = 0.0f; bool init = false;
        // returns previous value and stores the target
        float step (float target) { if (! init) { v = target; init = true; } const float old = v; v = target; return old; }
    };
}

//==============================================================================
struct VocalChain::Impl
{
    double sr = 48000.0;

    // pre
    Biquad hpf[kMaxCh];
    float  lastHpf = -1.0f;
    Gate   gate;

    // post
    DeEsser    de;
    Biquad     eqLow[kMaxCh], eqMud[kMaxCh], eqPres[kMaxCh], eqAir[kMaxCh];
    float      lastEq[4] = { 1e9f, 1e9f, 1e9f, 1e9f };
    Compressor comp;
    Doubler    dbl;
    Reverb     rev;
    Delay      dly;
    Limiter    lim;

    Smooth sGain, sDbl, sRev, sDly, sSat;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        de.prepare (sr);
        dbl.prepare (sr);
        rev.prepare (sr);
        dly.prepare (sr);
        lim.prepare (sr);
        reset();
    }

    void reset()
    {
        for (auto& b : hpf) b.reset();
        lastHpf = -1.0f;
        gate.reset();
        de.reset();
        for (auto& b : eqLow)  b.reset();
        for (auto& b : eqMud)  b.reset();
        for (auto& b : eqPres) b.reset();
        for (auto& b : eqAir)  b.reset();
        for (auto& v : lastEq) v = 1e9f;
        comp.reset();
        dbl.reset(); rev.reset(); dly.reset(); lim.reset();
        sGain = sDbl = sRev = sDly = sSat = Smooth();
    }
};

//==============================================================================
VocalChain::VocalChain() : impl (std::make_unique<Impl>()) {}
VocalChain::~VocalChain() = default;

void VocalChain::prepare (double sampleRate)  { impl->prepare (std::max (8000.0, sampleRate)); }
void VocalChain::reset()                      { impl->reset(); }

int   VocalChain::getLatencySamples() const noexcept        { return impl->lim.N - 1; }
float VocalChain::getCompressorReductionDb() const noexcept { return impl->comp.peakRed; }
float VocalChain::getDeEsserReductionDb() const noexcept    { return impl->de.peakRed; }
float VocalChain::getOutputPeak() const noexcept            { return impl->lim.peak; }

//==============================================================================
void VocalChain::processPre (float* const* ch, int nCh, int n, const ChainParams& p)
{
    auto& I = *impl;
    nCh = std::clamp (nCh, 1, kMaxCh);

    if (p.bypass || n <= 0)
        return;

    if (std::fabs (p.hpfHz - I.lastHpf) > 0.01f)
    {
        for (int c = 0; c < kMaxCh; ++c)
            I.hpf[c].set (Biquad::HighPass, I.sr, p.hpfHz, 0.707, 0.0);
        I.lastHpf = p.hpfHz;
    }

    if (p.hpfHz > 21.0f)
        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < n; ++i)
                ch[c][i] = I.hpf[c].process (ch[c][i]);

    I.gate.process (ch, nCh, n, p.gateThreshDb, I.sr);
}

void VocalChain::processPost (float* const* ch, int nCh, int n, const ChainParams& p)
{
    auto& I = *impl;
    nCh = std::clamp (nCh, 1, kMaxCh);
    if (n <= 0)
        return;

    if (p.bypass)
    {
        I.comp.peakRed = 0.0f; I.de.peakRed = 0.0f;
        I.lim.process (ch, nCh, n, true, I.sr);
        return;
    }

    // ---- de-esser ----------------------------------------------------------------
    I.de.process (ch, nCh, n, p.deess, I.sr);

    // ---- EQ ------------------------------------------------------------------------
    {
        const float v[4] = { p.eqLowDb, p.eqMudDb, p.eqPresDb, p.eqAirDb };
        for (int b = 0; b < 4; ++b)
        {
            if (std::fabs (v[b] - I.lastEq[b]) < 1.0e-4f)
                continue;

            for (int c = 0; c < kMaxCh; ++c)
            {
                switch (b)
                {
                    case 0: I.eqLow[c].set  (Biquad::LowShelf,  I.sr, 120.0,   0.707, v[0]); break;
                    case 1: I.eqMud[c].set  (Biquad::Peak,      I.sr, 300.0,   1.0,   v[1]); break;
                    case 2: I.eqPres[c].set (Biquad::Peak,      I.sr, 3000.0,  0.9,   v[2]); break;
                    default: I.eqAir[c].set (Biquad::HighShelf, I.sr, 10000.0, 0.707, v[3]); break;
                }
            }
            I.lastEq[b] = v[b];
        }

        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < n; ++i)
            {
                float x = ch[c][i];
                if (p.eqLowDb  != 0.0f) x = I.eqLow[c].process (x);
                if (p.eqMudDb  != 0.0f) x = I.eqMud[c].process (x);
                if (p.eqPresDb != 0.0f) x = I.eqPres[c].process (x);
                if (p.eqAirDb  != 0.0f) x = I.eqAir[c].process (x);
                ch[c][i] = x;
            }
    }

    // ---- compressor ----------------------------------------------------------------
    I.comp.process (ch, nCh, n, p, I.sr);

    // ---- saturation ----------------------------------------------------------------
    {
        const float s0 = I.sSat.step (p.saturation);
        const float s1 = p.saturation;
        if (s0 > 0.0001f || s1 > 0.0001f)
        {
            for (int i = 0; i < n; ++i)
            {
                const float a = s0 + (s1 - s0) * ((float) (i + 1) / (float) n);
                const float d = 1.0f + 3.0f * a;
                for (int c = 0; c < nCh; ++c)
                {
                    const float x = ch[c][i];
                    const float sat = std::tanh (d * x) / d;
                    ch[c][i] = x + a * (sat - x);
                }
            }
        }
    }

    // ---- doubler (stereo only) ---------------------------------------------------
    {
        const float d0 = I.sDbl.step (p.doubler);
        if (nCh == 2)
            I.dbl.process (ch, n, d0, p.doubler, I.sr);
    }

    // ---- sends: reverb + delay ---------------------------------------------------------
    {
        const float r0 = I.sRev.step (p.revMix), r1 = p.revMix;
        const float y0 = I.sDly.step (p.dlyMix), y1 = p.dlyMix;

        const bool revOn = (r0 > 0.0001f || r1 > 0.0001f);
        const bool dlyOn = (y0 > 0.0001f || y1 > 0.0001f);

        const float fb    = 0.70f + 0.28f * std::clamp (p.revDecay, 0.0f, 1.0f);
        const float damp  = 0.10f + 0.80f * std::clamp (p.revTone, 0.0f, 1.0f);
        const int preSamp = std::clamp ((int) (p.revPreMs * 0.001 * I.sr), 0, (int) I.rev.pre.size() - 2);

        static const float kBeats[6] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
        const double bpm = std::clamp (p.bpm, 40.0, 300.0);
        const float delaySamples = (float) std::clamp (kBeats[std::clamp (p.dlyDivision, 0, 5)] * 60.0 / bpm * I.sr,
                                                       16.0, 3.0 * I.sr);
        const float fbk = std::clamp (p.dlyFeedback, 0.0f, 0.9f);
        const float lpCo = (float) std::exp (-2.0 * kPiD * 4500.0 / I.sr);
        const float smoothCo = coeffMs (60.0, I.sr);

        if (revOn || dlyOn)
        {
            for (int i = 0; i < n; ++i)
            {
                const float t = (float) (i + 1) / (float) n;
                const float rm = r0 + (r1 - r0) * t;
                const float ym = y0 + (y1 - y0) * t;

                const float inL = ch[0][i];
                const float inR = nCh > 1 ? ch[1][i] : inL;
                const float mono = 0.5f * (inL + inR);

                if (revOn)
                {
                    float wl, wr;
                    I.rev.process (mono, fb, damp, preSamp, wl, wr);
                    const float gW = 2.5f * rm;
                    if (nCh > 1) { ch[0][i] += gW * wl; ch[1][i] += gW * wr; }
                    else         { ch[0][i] += gW * 0.5f * (wl + wr); }
                }

                if (dlyOn || I.dly.curDelay > 0.0f)
                {
                    if (! I.dly.init) { I.dly.curDelay = delaySamples; I.dly.init = true; }
                    I.dly.curDelay = smoothCo * I.dly.curDelay + (1.0f - smoothCo) * delaySamples;

                    const float dL = I.dly.read (0, I.dly.curDelay);
                    const float dR = I.dly.read (1, I.dly.curDelay);

                    // low-pass in the feedback path, ping-pong between the channels
                    I.dly.lpState[0] = dL * (1.0f - lpCo) + I.dly.lpState[0] * lpCo;
                    I.dly.lpState[1] = dR * (1.0f - lpCo) + I.dly.lpState[1] * lpCo;

                    if (nCh > 1)
                    {
                        I.dly.line[0][(size_t) (I.dly.pos & I.dly.mask)] = mono + fbk * I.dly.lpState[1];
                        I.dly.line[1][(size_t) (I.dly.pos & I.dly.mask)] = fbk * I.dly.lpState[0];
                        ch[0][i] += ym * dL;
                        ch[1][i] += ym * dR;
                    }
                    else
                    {
                        I.dly.line[0][(size_t) (I.dly.pos & I.dly.mask)] = mono + fbk * I.dly.lpState[0];
                        I.dly.line[1][(size_t) (I.dly.pos & I.dly.mask)] = 0.0f;
                        ch[0][i] += ym * dL;
                    }
                    ++I.dly.pos;
                }
            }
        }
        else
        {
            I.dly.curDelay = 0.0f;
            I.dly.init = false;
        }
    }

    // ---- output gain --------------------------------------------------------------
    {
        const float g0 = I.sGain.step (dbToLin (p.outGainDb));
        const float g1 = dbToLin (p.outGainDb);
        for (int i = 0; i < n; ++i)
        {
            const float g = g0 + (g1 - g0) * ((float) (i + 1) / (float) n);
            for (int c = 0; c < nCh; ++c)
                ch[c][i] *= g;
        }
    }

    // ---- limiter ----------------------------------------------------------------------
    I.lim.process (ch, nCh, n, false, I.sr);
}

} // namespace voxtune
