/*
    AudioToMelody - "learn from minus": extracts the lead melody and the key from a
    mono mix of a backing track. No JUCE dependency.

    Method:
      STFT (Hann, ~85 ms window, 75 % overlap)
        -> harmonic salience per candidate note (36..84) = weighted sum of the
           strongest spectral peaks around harmonics 1..8
        -> Viterbi decoding over time (note changes pay a fixed penalty)
        -> note segmentation + min-duration / gap merging
      Key: chroma (60..2000 Hz, squared magnitude) correlated with the
           Krumhansl-Kessler major / minor profiles for all 12 tonics.
*/
#pragma once

#include <vector>

#include "MelodyMap.h"

namespace voxtune
{

struct MelodyExtractionResult
{
    std::vector<MelodyNote> notes;        // detected melody (times in seconds from the start of the audio)
    int   key         = 0;                // 0 = C ... 11 = B
    int   scaleIndex  = 1;                // index in the scale table: 1 = Major, 2 = Minor
    float keyConfidence    = 0.0f;        // 0..1 correlation of the best key with the profile
    float voicedFraction   = 0.0f;        // share of frames that are melody notes (0..1)
};

/** Extracts the melody line and the key from a mono signal (backing track). */
MelodyExtractionResult extractMelodyFromAudio (const float* mono, int numSamples, double sampleRate,
                                                float minHz = 65.0f, float maxHz = 1000.0f);

} // namespace voxtune
