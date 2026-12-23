/*
    MelodyMap - monophonic melody timeline built from (possibly polyphonic) note lists.
    No JUCE dependency. Times are in seconds.
*/
#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <vector>

namespace voxtune
{

struct MelodyNote
{
    double start = 0.0;
    double end   = 0.0;
    int    pitch = 60;
};

struct MelodySegment
{
    double start = 0.0;
    double end   = 0.0;
    int    pitch = 60;
};

class MelodyMap
{
public:
    /** Builds a monophonic map: where notes overlap, the highest pitch wins. */
    static MelodyMap fromNotes (const std::vector<MelodyNote>& notes)
    {
        struct Ev { double t; int type; int pitch; };   // type: 0 = off, 1 = on  (offs sort first)
        std::vector<Ev> evs;
        evs.reserve (notes.size() * 2);
        for (const auto& n : notes)
        {
            if (n.end <= n.start + 1.0e-6)
                continue;
            evs.push_back ({ n.start, 1, n.pitch });
            evs.push_back ({ n.end,   0, n.pitch });
        }

        std::sort (evs.begin(), evs.end(), [] (const Ev& a, const Ev& b)
        {
            if (a.t != b.t) return a.t < b.t;
            return a.type < b.type;
        });

        MelodyMap map;
        std::multiset<int> active;
        double lastT = 0.0;

        for (size_t i = 0; i < evs.size(); ++i)
        {
            const Ev& e = evs[i];

            if (! active.empty() && e.t > lastT + 1.0e-9)
                map.append (lastT, e.t, *active.rbegin());

            if (e.type == 1)
                active.insert (e.pitch);
            else
            {
                const auto it = active.find (e.pitch);
                if (it != active.end())
                    active.erase (it);
            }
            lastT = e.t;
        }

        return map;
    }

    /** MIDI note number active at time t, or -1. */
    int pitchAt (double t) const
    {
        if (segs.empty() || t < segs.front().start || t >= segs.back().end)
            return -1;

        auto it = std::upper_bound (segs.begin(), segs.end(), t,
                                    [] (double v, const MelodySegment& s) { return v < s.start; });
        if (it == segs.begin())
            return -1;
        --it;
        return (t < it->end) ? it->pitch : -1;
    }

    bool empty() const noexcept { return segs.empty(); }
    int  numSegments() const noexcept { return (int) segs.size(); }
    double lengthSeconds() const noexcept { return segs.empty() ? 0.0 : segs.back().end; }
    const std::vector<MelodySegment>& segments() const noexcept { return segs; }

private:
    void append (double s, double e, int pitch)
    {
        if (! segs.empty() && segs.back().pitch == pitch && std::abs (segs.back().end - s) < 1.0e-9)
            segs.back().end = e;
        else
            segs.push_back ({ s, e, pitch });
    }

    std::vector<MelodySegment> segs;
};

} // namespace voxtune
