#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

//==============================================================================
// Presets (only the values that differ from the defaults are listed)
//==============================================================================
namespace
{
    struct PresetValue { const char* id; float value; };
    struct Preset      { const char* name; std::vector<PresetValue> values; };

    // Parameters that a preset resets before applying its own values
    // (key / scale / target / MIDI settings are never touched by presets)
    const char* const kPresetResetIds[] =
    {
        "retune", "amount", "tolerance", "mix",
        "hpf", "gate", "deess", "eqLow", "eqMud", "eqPres", "eqAir",
        "compThresh", "compRatio", "compAttack", "compRelease", "compMakeup", "sat",
        "double", "revMix", "revDecay", "revPre", "revTone",
        "dlyMix", "dlyTime", "dlyFb", "gain"
    };

    const std::vector<Preset>& getPresets()
    {
        static const std::vector<Preset> presets =
        {
            { "Init", {} },

            { "Natural Polish", {
                { "retune", 80 }, { "amount", 70 }, { "tolerance", 15 },
                { "hpf", 80 }, { "eqAir", 1.5f },
                { "compRatio", 2.0f }, { "compThresh", -16 }, { "compMakeup", 2 },
                { "revMix", 8 }, { "revDecay", 40 } } },

            { "Pop Vocal", {
                { "retune", 20 }, { "amount", 100 }, { "tolerance", 5 },
                { "hpf", 100 }, { "gate", -55 }, { "deess", 40 },
                { "eqMud", -2.5f }, { "eqPres", 2.0f }, { "eqAir", 3.0f },
                { "compRatio", 3.5f }, { "compThresh", -20 }, { "compAttack", 8 }, { "compRelease", 90 }, { "compMakeup", 4 },
                { "sat", 15 }, { "double", 20 },
                { "revMix", 14 }, { "revDecay", 45 }, { "dlyMix", 8 }, { "dlyTime", 1 }, { "dlyFb", 25 } } },

            { "Trap Tune", {
                { "retune", 0 }, { "amount", 100 }, { "tolerance", 0 },
                { "hpf", 110 }, { "deess", 35 },
                { "eqLow", -1.0f }, { "eqPres", 2.5f }, { "eqAir", 2.0f },
                { "compRatio", 4.0f }, { "compThresh", -22 }, { "compAttack", 5 }, { "compRelease", 70 }, { "compMakeup", 5 },
                { "sat", 20 }, { "double", 30 },
                { "revMix", 18 }, { "revDecay", 60 }, { "revPre", 30 },
                { "dlyMix", 15 }, { "dlyTime", 4 }, { "dlyFb", 40 } } },

            { "Rock Vocal", {
                { "retune", 40 }, { "amount", 85 }, { "tolerance", 8 },
                { "hpf", 90 }, { "eqLow", 1.0f }, { "eqMud", -2.0f }, { "eqPres", 3.0f },
                { "compRatio", 4.0f }, { "compThresh", -22 }, { "compAttack", 4 }, { "compRelease", 80 }, { "compMakeup", 5 },
                { "sat", 35 }, { "double", 10 }, { "revMix", 8 }, { "revDecay", 35 } } },

            { "Ballad", {
                { "retune", 120 }, { "amount", 80 }, { "tolerance", 10 },
                { "hpf", 80 }, { "eqLow", 1.0f }, { "eqMud", -1.0f }, { "eqAir", 2.0f },
                { "compRatio", 2.5f }, { "compThresh", -18 }, { "compAttack", 15 }, { "compRelease", 150 }, { "compMakeup", 3 },
                { "double", 15 },
                { "revMix", 25 }, { "revDecay", 70 }, { "revPre", 35 }, { "revTone", 60 },
                { "dlyMix", 8 }, { "dlyTime", 3 }, { "dlyFb", 30 } } },

            { "Voice-over (no tuning)", {
                { "amount", 0 },
                { "hpf", 90 }, { "gate", -52 }, { "deess", 30 },
                { "eqLow", 2.0f }, { "eqMud", -2.0f }, { "eqPres", 2.0f },
                { "compRatio", 3.5f }, { "compThresh", -20 }, { "compMakeup", 5 }, { "sat", 10 } } },
        };
        return presets;
    }

    juce::String percentText (float v, int) { return juce::String (juce::roundToInt (v)); }
}

//==============================================================================
VoxTuneAudioProcessor::VoxTuneAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter ("bypass"));
}

VoxTuneAudioProcessor::~VoxTuneAudioProcessor()
{
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout VoxTuneAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    const auto addFloat = [&params] (const char* id, const char* name, float lo, float hi, float step,
                                     float def, const char* label, float skew = 1.0f,
                                     std::function<juce::String (float, int)> text = nullptr)
    {
        auto attrs = juce::AudioParameterFloatAttributes().withLabel (label);
        if (text) attrs = attrs.withStringFromValueFunction (text);
        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (lo, hi, step, skew), def, attrs));
    };

    const auto addChoice = [&params] (const char* id, const char* name, const juce::StringArray& items, int def)
    {
        params.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def));
    };

    const auto addBool = [&params] (const char* id, const char* name, bool def)
    {
        params.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def));
    };

    // ---- pitch -------------------------------------------------------------------
    addChoice ("target", "Target", { "Scale", "MIDI Input", "MIDI File", "Learned" }, 0);

    juce::StringArray keys { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    addChoice ("key", "Key", keys, 0);

    int numScales = 0;
    const voxtune::ScaleInfo* scales = voxtune::getScaleTable (numScales);
    juce::StringArray scaleNames;
    for (int i = 0; i < numScales; ++i)
        scaleNames.add (scales[i].name);
    addChoice ("scale", "Scale", scaleNames, 1);

    addFloat ("retune",    "Retune Speed",       0.0f, 400.0f, 0.1f, 25.0f, "ms", 0.4f);
    addFloat ("amount",    "Correction Amount",  0.0f, 100.0f, 0.1f, 100.0f, "%");
    addFloat ("tolerance", "Tolerance",          0.0f, 50.0f,  0.5f, 0.0f,  "ct");
    addFloat ("mix",       "Pitch Mix",          0.0f, 100.0f, 0.1f, 100.0f, "%");
    params.push_back (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "transpose", 1 }, "Transpose", -12, 12, 0));
    addBool ("formant", "Preserve Formants", true);
    addBool ("octave",  "Octave Match",      true);

    juce::StringArray tracks { "All tracks" };
    for (int i = 1; i <= 32; ++i) tracks.add ("Track " + juce::String (i));
    addChoice ("midiTrack", "MIDI Track", tracks, 0);
    addFloat ("midiOffset", "MIDI Offset", -500.0f, 500.0f, 1.0f, 0.0f, "ms");

    // timing quantization (onset nudge to the beat grid of the host transport)
    addBool  ("timOn", "Timing Quantize", false);
    addFloat ("timStrength", "Timing Strength", 0.0f, 100.0f, 0.5f, 75.0f, "%", 1.0f, percentText);
    addFloat ("timMax", "Timing Range", 5.0f, 35.0f, 0.5f, 30.0f, "ms");
    addChoice ("timGrid", "Timing Grid", { "1/4", "1/8", "1/16" }, 1);

    // ---- tone ----------------------------------------------------------------------
    addFloat ("hpf",  "High-pass",     20.0f, 300.0f, 1.0f, 80.0f, "Hz", 0.4f);
    addFloat ("gate", "Gate",          -80.0f, -20.0f, 0.5f, -80.0f, "dB", 1.0f,
              [] (float v, int) { return v <= -79.5f ? juce::String ("Off") : juce::String (v, 1); });
    addFloat ("deess",   "De-esser",   0.0f, 100.0f, 0.5f, 0.0f, "%", 1.0f, percentText);
    addFloat ("eqLow",   "EQ Low",     -12.0f, 12.0f, 0.1f, 0.0f, "dB");
    addFloat ("eqMud",   "EQ Mud",     -12.0f, 12.0f, 0.1f, 0.0f, "dB");
    addFloat ("eqPres",  "EQ Presence", -12.0f, 12.0f, 0.1f, 0.0f, "dB");
    addFloat ("eqAir",   "EQ Air",     -12.0f, 12.0f, 0.1f, 0.0f, "dB");
    addFloat ("compThresh",  "Comp Threshold", -40.0f, 0.0f, 0.5f, -18.0f, "dB");
    addFloat ("compRatio",   "Comp Ratio",     1.0f, 10.0f, 0.1f, 1.0f, ":1", 1.0f,
              [] (float v, int) { return v < 1.05f ? juce::String ("Off") : juce::String (v, 1); });
    addFloat ("compAttack",  "Comp Attack",    0.5f, 50.0f, 0.1f, 10.0f, "ms", 0.5f);
    addFloat ("compRelease", "Comp Release",   20.0f, 500.0f, 1.0f, 100.0f, "ms", 0.5f);
    addFloat ("compMakeup",  "Comp Makeup",    0.0f, 18.0f, 0.1f, 0.0f, "dB");
    addFloat ("sat",     "Saturation", 0.0f, 100.0f, 0.5f, 0.0f, "%", 1.0f, percentText);

    // ---- fx -------------------------------------------------------------------------
    addFloat ("double",  "Doubler",    0.0f, 100.0f, 0.5f, 0.0f, "%", 1.0f, percentText);
    addFloat ("revMix",  "Reverb Mix", 0.0f, 100.0f, 0.5f, 0.0f, "%", 1.0f, percentText);
    addFloat ("revDecay", "Reverb Decay", 0.0f, 100.0f, 0.5f, 50.0f, "%", 1.0f, percentText);
    addFloat ("revPre",  "Reverb Pre-delay", 0.0f, 100.0f, 0.5f, 20.0f, "ms");
    addFloat ("revTone", "Reverb Damping",   0.0f, 100.0f, 0.5f, 50.0f, "%", 1.0f, percentText);
    addFloat ("dlyMix",  "Delay Mix",  0.0f, 100.0f, 0.5f, 0.0f, "%", 1.0f, percentText);
    addChoice ("dlyTime", "Delay Time", { "1/16", "1/8", "1/8 dotted", "1/4", "1/4 dotted", "1/2" }, 1);
    addFloat ("dlyFb",   "Delay Feedback", 0.0f, 90.0f, 0.5f, 30.0f, "%", 1.0f, percentText);
    addFloat ("gain",    "Output Gain", -12.0f, 12.0f, 0.1f, 0.0f, "dB");
    addBool  ("bypass",  "Bypass", false);

    return { params.begin(), params.end() };
}

//==============================================================================
void VoxTuneAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    engine.prepare (sampleRate);
    chain.prepare (sampleRate);
    timing.prepare (sampleRate, 2);
    setLatencySamples (engine.getLatencySamples() + chain.getLatencySamples() + timing.getLatencySamples());

    queueHead = queueTail = 0;
    heldNotes.fill (false);
    delayedNote = -1;
    sampleCounter = 0;

    // sidechain capture buffer for LEARN (up to 3 minutes of mono audio)
    learning.store (false);
    learnWriting.store (false);
    learnStartSet.store (false);
    learnWritePos.store (0);
    learnBuf.assign ((size_t) juce::jmax (1, (int) (sampleRate * 180.0)), 0.0f);

    live.detectedHz.store (0.0f);
    live.detectionMidi.store (0.0f);
    live.outMidi.store (0.0f);
    live.targetMidi.store (0.0f);
    live.confidence.store (0.0f);
    live.inputRms.store (0.0f);
    live.compReduction.store (0.0f);
    live.deessReduction.store (0.0f);
    live.outputPeak.store (0.0f);
    live.voiced.store (false);
    live.externalActive.store (false);
    live.timingShiftMs.store (0.0f);
}

void VoxTuneAudioProcessor::releaseResources()
{
    engine.reset();
    chain.reset();
    timing.reset();
}

bool VoxTuneAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainIn  = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainIn != mainOut)
        return false;

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    // optional sidechain input bus (the minus for LEARN)
    if (layouts.inputBuses.size() > 1)
    {
        const auto side = layouts.getChannelSet (true, 1);
        if (! side.isDisabled() && side != juce::AudioChannelSet::mono() && side != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

//==============================================================================
void VoxTuneAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int numInputChannels  = getMainBusNumInputChannels();
    const int numOutputChannels = getMainBusNumOutputChannels();
    const int numSamples        = buffer.getNumSamples();

    if (numSamples <= 0)
        return;

    for (int i = numInputChannels; i < numOutputChannels; ++i)
        buffer.clear (i, 0, numSamples);

    if (numInputChannels < 1)
        return;

    const auto fetch = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };

    // ---- parameters ------------------------------------------------------------------
    const bool bypass = bypassParam != nullptr && bypassParam->get();
    const int  targetMode = juce::roundToInt (fetch ("target"));          // 0 scale, 1 MIDI in, 2 MIDI file

    voxtune::EngineParams ep;
    ep.retuneMs         = fetch ("retune");
    ep.amount           = fetch ("amount") * 0.01f;
    ep.toleranceCents   = fetch ("tolerance");
    ep.mix              = fetch ("mix") * 0.01f;
    ep.gainDb           = 0.0f;
    ep.transpose        = juce::roundToInt (fetch ("transpose"));
    ep.key              = juce::roundToInt (fetch ("key"));
    ep.scale            = juce::roundToInt (fetch ("scale"));
    ep.bypass           = bypass;
    ep.preserveFormants = fetch ("formant") > 0.5f;
    ep.targetSource     = targetMode == 0 ? 0 : 1;
    ep.octaveMatch      = fetch ("octave") > 0.5f;

    // host info
    double bpm = 120.0, hostTime = 0.0, ppq = 0.0;
    bool playing = false, haveTime = false, havePpq = false;
    if (auto* ph = getPlayHead())
    {
        if (const auto pos = ph->getPosition())
        {
            if (const auto b = pos->getBpm())  bpm = *b;
            playing = pos->getIsPlaying();
            if (const auto t = pos->getTimeInSeconds()) { hostTime = *t; haveTime = true; }
            if (const auto q = pos->getPpqPosition())   { ppq = *q; havePpq = true; }
        }
    }

    // ---- LEARN: capture the sidechain (the minus) while the transport plays -----------
    if (learning.load (std::memory_order_relaxed))
    {
        learnWriting.store (true, std::memory_order_relaxed);

        const bool transportAllows = ! haveTime || playing;

        if (transportAllows && ! learnStartSet.load (std::memory_order_relaxed))
        {
            learnStartHostTime.store (hostTime, std::memory_order_relaxed);
            learnStartSample.store (sampleCounter, std::memory_order_relaxed);
            learnStartSet.store (true, std::memory_order_relaxed);
        }

        if (transportAllows)
        {
            const auto side = getBusBuffer (buffer, true, 1);
            const int nSide = side.getNumChannels();
            int pos = learnWritePos.load (std::memory_order_relaxed);
            const int cap = (int) learnBuf.size();

            for (int i = 0; i < numSamples && pos < cap; ++i)
            {
                float m = 0.0f;
                for (int c = 0; c < nSide; ++c)
                    m += side.getSample (c, i);
                if (nSide > 0)
                    m /= (float) nSide;
                learnBuf[(size_t) pos++] = m;
            }

            learnWritePos.store (pos, std::memory_order_relaxed);
            if (pos >= cap)
                learning.store (false, std::memory_order_relaxed);
        }

        learnWriting.store (false, std::memory_order_relaxed);
    }

    voxtune::ChainParams cp;
    cp.hpfHz         = fetch ("hpf");
    cp.gateThreshDb  = fetch ("gate");
    cp.deess         = fetch ("deess") * 0.01f;
    cp.eqLowDb       = fetch ("eqLow");
    cp.eqMudDb       = fetch ("eqMud");
    cp.eqPresDb      = fetch ("eqPres");
    cp.eqAirDb       = fetch ("eqAir");
    cp.compThreshDb  = fetch ("compThresh");
    cp.compRatio     = fetch ("compRatio");
    cp.compAttackMs  = fetch ("compAttack");
    cp.compReleaseMs = fetch ("compRelease");
    cp.compMakeupDb  = fetch ("compMakeup");
    cp.saturation    = fetch ("sat") * 0.01f;
    cp.doubler       = fetch ("double") * 0.01f;
    cp.revMix        = fetch ("revMix") * 0.01f;
    cp.revDecay      = fetch ("revDecay") * 0.01f;
    cp.revPreMs      = fetch ("revPre");
    cp.revTone       = fetch ("revTone") * 0.01f;
    cp.dlyMix        = fetch ("dlyMix") * 0.01f;
    cp.dlyDivision   = juce::roundToInt (fetch ("dlyTime"));
    cp.dlyFeedback   = fetch ("dlyFb") * 0.01f;
    cp.bpm           = bpm;
    cp.outGainDb     = fetch ("gain");
    cp.bypass        = bypass;

    const float midiOffsetSec = fetch ("midiOffset") * 0.001f;

    const int numCh = juce::jmin (2, numInputChannels);
    float* ptrs[2] = { buffer.getWritePointer (0), numCh > 1 ? buffer.getWritePointer (1) : nullptr };

    // ---- pre chain (high-pass, gate) --------------------------------------------------
    chain.processPre (ptrs, numCh, numSamples, cp);

    // ---- timing quantization: nudge note onsets to the beat grid of the transport -------
    {
        voxtune::TimingParams tp;
        tp.enabled      = fetch ("timOn") > 0.5f;
        tp.strength     = fetch ("timStrength") * 0.01f;
        tp.maxShiftMs   = fetch ("timMax");

        const int gridIx = juce::roundToInt (fetch ("timGrid"));
        tp.beatsPerStep = gridIx == 0 ? 1.0f : (gridIx == 1 ? 0.5f : 0.25f);

        tp.playing      = playing;
        tp.hasTransport = havePpq;
        tp.bpm          = bpm;
        tp.ppq          = ppq;

        timing.process (ptrs, numCh, numSamples, tp);
    }

    // ---- live MIDI input -> delayed note events -------------------------------------
    const int analysisDelay = engine.getAnalysisDelaySamples();

    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();

        if (msg.isNoteOn())                                   heldNotes[(size_t) msg.getNoteNumber()] = true;
        else if (msg.isNoteOff())                             heldNotes[(size_t) msg.getNoteNumber()] = false;
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())  heldNotes.fill (false);
        else                                                  continue;

        int effective = -1;
        for (int k = 127; k >= 0; --k)
            if (heldNotes[(size_t) k]) { effective = k; break; }

        if (queueTail - queueHead >= kQueueSize)
            ++queueHead;

        auto& ev = eventQueue[(size_t) (queueTail % kQueueSize)];
        ev.time = sampleCounter + meta.samplePosition + analysisDelay;
        ev.note = effective;
        ++queueTail;
    }

    // ---- melody from MIDI file / LEARN (try-lock swap) ---------------------------------
    {
        const juce::SpinLock::ScopedTryLockType lock (melodyLock);
        if (lock.isLocked())
        {
            audioMelody  = melody;
            audioLearned = learnedMap;
        }
    }

    // ---- pitch engine in small chunks so that the target note follows the music -----------
    const double sr = engine.getSampleRate();
    constexpr int chunk = 64;
    float lastExt = -1.0f;

    for (int start = 0; start < numSamples; start += chunk)
    {
        const int len = juce::jmin (chunk, numSamples - start);
        const int64_t tAbs = sampleCounter + start;

        while (queueHead < queueTail && eventQueue[(size_t) (queueHead % kQueueSize)].time <= tAbs)
        {
            delayedNote = eventQueue[(size_t) (queueHead % kQueueSize)].note;
            ++queueHead;
        }

        float ext = -1.0f;
        if (targetMode == 1)
        {
            if (delayedNote >= 0) ext = (float) delayedNote;
        }
        else if (targetMode == 2 && audioMelody != nullptr && playing && haveTime)
        {
            const double t = hostTime + (double) (start - analysisDelay) / sr + (double) midiOffsetSec;
            const int pitch = audioMelody->pitchAt (t);
            if (pitch >= 0) ext = (float) pitch;
        }
        else if (targetMode == 3 && audioLearned != nullptr)
        {
            // learned map time 0 = the moment the sidechain capture started
            double t = -1.0e9;
            if (haveTime)
            {
                if (playing)
                    t = hostTime + (double) (start - analysisDelay) / sr + (double) midiOffsetSec
                        - learnStartHostTime.load (std::memory_order_relaxed);
            }
            else
            {
                t = (double) (tAbs - learnStartSample.load (std::memory_order_relaxed)) / sr + (double) midiOffsetSec;
            }

            if (t >= 0.0)
            {
                const int pitch = audioLearned->pitchAt (t);
                if (pitch >= 0) ext = (float) pitch;
            }
        }

        ep.externalMidi = ext;
        lastExt = ext;

        const float* inP[2]  = { ptrs[0] + start, numCh > 1 ? ptrs[1] + start : nullptr };
        float*       outP[2] = { ptrs[0] + start, numCh > 1 ? ptrs[1] + start : nullptr };
        engine.processBlock (inP, outP, numCh, len, ep);
    }

    sampleCounter += numSamples;
    juce::ignoreUnused (lastExt);

    // ---- post chain (de-esser ... limiter) --------------------------------------------
    chain.processPost (ptrs, numCh, numSamples, cp);

    // ---- publish values for the editor -----------------------------------------------
    const auto snap = engine.getSnapshot();
    live.detectedHz.store (snap.detectedHz);
    live.detectionMidi.store (snap.detectionMidi);
    live.outMidi.store (snap.outMidi);
    live.targetMidi.store (snap.targetMidi);
    live.confidence.store (snap.confidence);
    live.inputRms.store (snap.inputRms);
    live.voiced.store (snap.voiced);
    live.externalActive.store (snap.externalActive);
    live.compReduction.store (chain.getCompressorReductionDb());
    live.deessReduction.store (chain.getDeEsserReductionDb());
    live.outputPeak.store (chain.getOutputPeak());
    live.timingShiftMs.store (timing.getLastShiftMs());
}

//==============================================================================
// Presets
//==============================================================================
int VoxTuneAudioProcessor::getNumPrograms()
{
    return (int) getPresets().size();
}

const juce::String VoxTuneAudioProcessor::getProgramName (int index)
{
    const auto& p = getPresets();
    return (index >= 0 && index < (int) p.size()) ? juce::String (p[(size_t) index].name) : juce::String();
}

void VoxTuneAudioProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= getNumPrograms())
        return;

    currentProgram = index;
    applyPreset (index);
}

void VoxTuneAudioProcessor::applyPreset (int index)
{
    const auto& preset = getPresets()[(size_t) index];

    const auto set = [this] (const char* id, float normalised)
    {
        if (auto* p = apvts.getParameter (id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
            p->endChangeGesture();
        }
    };

    for (const char* id : kPresetResetIds)
        if (auto* p = apvts.getParameter (id))
            set (id, p->getDefaultValue());

    for (const auto& v : preset.values)
        if (auto* p = apvts.getParameter (v.id))
            set (v.id, p->convertTo0to1 (v.value));
}

//==============================================================================
// MIDI file handling
//==============================================================================
bool VoxTuneAudioProcessor::loadMidiFile (const juce::File& file)
{
    trackNotes.clear();
    midiInfo = {};
    midiInfo.name = file.getFileName();

    juce::FileInputStream in (file);
    juce::MidiFile mf;

    if (! in.openedOk() || ! mf.readFrom (in))
    {
        midiInfo.missing = true;
        rebuildMelody();
        return false;
    }

    mf.convertTimestampTicksToSeconds();

    for (int t = 0; t < mf.getNumTracks(); ++t)
    {
        juce::MidiMessageSequence seq (*mf.getTrack (t));
        seq.updateMatchedPairs();

        std::vector<voxtune::MelodyNote> notes;
        for (int i = 0; i < seq.getNumEvents(); ++i)
        {
            auto* ev = seq.getEventPointer (i);
            if (! ev->message.isNoteOn() || ev->noteOffObject == nullptr)
                continue;
            if (ev->message.getChannel() == 10)         // GM drums
                continue;

            notes.push_back ({ ev->message.getTimeStamp(),
                               ev->noteOffObject->message.getTimeStamp(),
                               ev->message.getNoteNumber() });
        }
        trackNotes.push_back (std::move (notes));
    }

    midiInfo.loaded = true;
    midiInfo.numTracks = (int) trackNotes.size();
    apvts.state.setProperty ("midiPath", file.getFullPathName(), nullptr);

    lastTrackSelection = -1;
    rebuildMelody();
    return true;
}

void VoxTuneAudioProcessor::clearMidiFile()
{
    trackNotes.clear();
    midiInfo = {};
    apvts.state.removeProperty ("midiPath", nullptr);
    rebuildMelody();
}

void VoxTuneAudioProcessor::rebuildMelodyIfTrackChanged()
{
    const int sel = juce::roundToInt (apvts.getRawParameterValue ("midiTrack")->load());
    if (sel != lastTrackSelection)
        rebuildMelody();
}

void VoxTuneAudioProcessor::rebuildMelody()
{
    const int sel = juce::roundToInt (apvts.getRawParameterValue ("midiTrack")->load());
    lastTrackSelection = sel;

    std::vector<voxtune::MelodyNote> notes;
    if (sel == 0)
    {
        for (const auto& t : trackNotes)
            notes.insert (notes.end(), t.begin(), t.end());
    }
    else if (sel - 1 < (int) trackNotes.size())
    {
        notes = trackNotes[(size_t) (sel - 1)];
    }

    auto map = std::make_shared<const voxtune::MelodyMap> (voxtune::MelodyMap::fromNotes (notes));

    midiInfo.numNotes = (int) notes.size();
    midiInfo.seconds  = map->lengthSeconds();

    {
        const juce::SpinLock::ScopedLockType lock (melodyLock);
        if (melody != nullptr)
            retiredMelodies.push_back (melody);      // never free a map the audio thread might still hold
        melody = map;
    }
}

//==============================================================================
// LEARN from the sidechain (the minus)
//==============================================================================
juce::String VoxTuneAudioProcessor::serialiseNotes (const std::vector<voxtune::MelodyNote>& notes)
{
    juce::String s;
    for (const auto& n : notes)
        s << juce::String (n.start, 3) << "," << juce::String (n.end, 3) << "," << n.pitch << ";";
    return s;
}

std::vector<voxtune::MelodyNote> VoxTuneAudioProcessor::parseNotes (const juce::String& text)
{
    std::vector<voxtune::MelodyNote> notes;

    juce::StringArray items;
    items.addTokens (text, ";", "");
    items.removeEmptyStrings();

    for (const auto& it : items)
    {
        juce::StringArray parts;
        parts.addTokens (it, ",", "");
        if (parts.size() == 3)
        {
            voxtune::MelodyNote n;
            n.start = parts[0].getDoubleValue();
            n.end   = parts[1].getDoubleValue();
            n.pitch = parts[2].getIntValue();
            if (n.end > n.start && n.pitch >= 0 && n.pitch <= 127)
                notes.push_back (n);
        }
    }
    return notes;
}

void VoxTuneAudioProcessor::installLearnedMelody (std::shared_ptr<const voxtune::MelodyMap> map,
                                                  double startHostTime, int64_t startSample)
{
    {
        const juce::SpinLock::ScopedLockType lock (melodyLock);
        if (learnedMap != nullptr)
            retiredMelodies.push_back (learnedMap);   // keep the old map alive for the audio thread
        learnedMap = std::move (map);
    }

    learnStartHostTime.store (startHostTime);
    learnStartSample.store (startSample);
}

bool VoxTuneAudioProcessor::isSupportedMinusFile (const juce::String& pathOrName)
{
    return pathOrName.endsWithIgnoreCase (".mp3")  || pathOrName.endsWithIgnoreCase (".wav")
        || pathOrName.endsWithIgnoreCase (".flac") || pathOrName.endsWithIgnoreCase (".aiff")
        || pathOrName.endsWithIgnoreCase (".aif")  || pathOrName.endsWithIgnoreCase (".ogg");
}

bool VoxTuneAudioProcessor::loadMinusFile (const juce::File& file)
{
    if (! file.existsAsFile())
    {
        learnSummary = "Minus: file not found";
        return false;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
    {
        learnSummary = "Minus: cannot read " + file.getFileName();
        return false;
    }

    const double sr = reader->sampleRate;
    const int64_t maxLen = (int64_t) (sr * 900.0);              // analyse at most 15 minutes
    const int64_t len = std::min<int64_t> ((int64_t) reader->lengthInSamples, maxLen);

    std::vector<float> mono ((size_t) len, 0.0f);

    const int readChunk = 1 << 16;
    juce::AudioBuffer<float> block (2, readChunk);
    const int nch = juce::jmin (2, (int) reader->numChannels);

    int64_t pos = 0;
    while (pos < len)
    {
        const int n = (int) std::min<int64_t> ((int64_t) readChunk, len - pos);
        block.clear();

        if (! reader->read (&block, 0, n, pos, true, true))
            break;

        for (int i = 0; i < n; ++i)
        {
            float m = 0.0f;
            for (int c = 0; c < nch; ++c)
                m += block.getSample (c, i);
            mono[(size_t) (pos + i)] = nch > 0 ? m / (float) nch : 0.0f;
        }

        pos += n;
    }

    reader.reset();

    if (pos < (int64_t) (0.5 * sr))
    {
        learnSummary = "Minus too short: " + file.getFileName();
        return false;
    }

    const auto res = voxtune::extractMelodyFromAudio (mono.data(), (int) pos, sr, 65.0f, 1000.0f);

    auto map = std::make_shared<const voxtune::MelodyMap> (voxtune::MelodyMap::fromNotes (res.notes));
    installLearnedMelody (map, 0.0, 0);                        // file time 0 = host timeline 0

    static const char* const keyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    juce::String keyText;

    if (res.keyConfidence > 0.35f)
    {
        if (auto* pk = apvts.getParameter ("key"))
            pk->setValueNotifyingHost (pk->convertTo0to1 ((float) res.key));
        if (auto* ps = apvts.getParameter ("scale"))
            ps->setValueNotifyingHost (ps->convertTo0to1 ((float) res.scaleIndex));

        keyText = juce::String ("  -  ") + keyNames[res.key] + (res.scaleIndex == 1 ? " major" : " minor");
    }

    if (auto* pt = apvts.getParameter ("target"))
        pt->setValueNotifyingHost (pt->convertTo0to1 (3.0f));     // "Learned"

    learnSummary = "Minus: " + file.getFileNameWithoutExtension()
                   + "  -  " + juce::String ((int) res.notes.size()) + " notes  -  "
                   + juce::String (pos / sr, 1) + " s" + keyText;

    apvts.state.setProperty ("learnedNotes", serialiseNotes (res.notes), nullptr);
    apvts.state.setProperty ("learnedStart", 0.0, nullptr);
    apvts.state.setProperty ("learnedStartSample", (juce::int64) 0, nullptr);
    apvts.state.setProperty ("minusName", file.getFileName(), nullptr);

    return true;
}

void VoxTuneAudioProcessor::startLearn()
{
    if (learnBuf.empty())
        learnBuf.assign ((size_t) juce::jmax (1, (int) (engine.getSampleRate() * 180.0)), 0.0f);

    learnWritePos.store (0);
    learnStartSet.store (false);
    learnSummary = {};
    learning.store (true);
}

float VoxTuneAudioProcessor::getLearnSeconds() const noexcept
{
    const double sr = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    return (float) ((double) learnWritePos.load() / sr);
}

int VoxTuneAudioProcessor::getLearnedNoteCount() const
{
    return learnedMap != nullptr ? learnedMap->numSegments() : 0;
}

void VoxTuneAudioProcessor::stopLearnAndAnalyze()
{
    learning.store (false);

    // wait until the audio thread has left the capture section
    for (int i = 0; i < 300 && learnWriting.load(); ++i)
        juce::Thread::sleep (1);

    const double sr = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
    const int n = juce::jlimit (0, (int) learnBuf.size(), learnWritePos.load());

    if (n < (int) (0.5 * sr))
    {
        learnSummary = "Nothing captured - route the minus to the sidechain, press LEARN and play";
        return;
    }

    const auto res = voxtune::extractMelodyFromAudio (learnBuf.data(), n, sr, 65.0f, 1000.0f);

    auto map = std::make_shared<const voxtune::MelodyMap> (voxtune::MelodyMap::fromNotes (res.notes));
    installLearnedMelody (map, learnStartHostTime.load(), learnStartSample.load());

    static const char* const keyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    juce::String keyText;

    if (res.keyConfidence > 0.35f)
    {
        if (auto* pk = apvts.getParameter ("key"))
            pk->setValueNotifyingHost (pk->convertTo0to1 ((float) res.key));
        if (auto* ps = apvts.getParameter ("scale"))
            ps->setValueNotifyingHost (ps->convertTo0to1 ((float) res.scaleIndex));

        keyText = juce::String ("  -  ") + keyNames[res.key] + (res.scaleIndex == 1 ? " major" : " minor");
    }

    // switch the target to the learned melody
    if (auto* pt = apvts.getParameter ("target"))
        pt->setValueNotifyingHost (pt->convertTo0to1 (3.0f));

    learnSummary = juce::String ((int) res.notes.size()) + " notes  -  " + juce::String (n / sr, 1) + " s" + keyText;

    apvts.state.setProperty ("learnedNotes", serialiseNotes (res.notes), nullptr);
    apvts.state.setProperty ("learnedStart", (double) learnStartHostTime.load(), nullptr);
    apvts.state.setProperty ("learnedStartSample", (juce::int64) learnStartSample.load(), nullptr);
}

//==============================================================================
juce::AudioProcessorEditor* VoxTuneAudioProcessor::createEditor()
{
    return new VoxTuneAudioProcessorEditor (*this);
}

//==============================================================================
void VoxTuneAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto state = apvts.copyState(); state.isValid())
        if (const auto xml = state.createXml())
            copyXmlToBinary (*xml, destData);
}

void VoxTuneAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (const auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));

            const auto path = apvts.state.getProperty ("midiPath").toString();
            if (path.isNotEmpty())
                loadMidiFile (juce::File (path));

            const auto learned = apvts.state.getProperty ("learnedNotes").toString();
            if (learned.isNotEmpty())
            {
                const auto notes = parseNotes (learned);
                if (! notes.empty())
                {
                    installLearnedMelody (std::make_shared<const voxtune::MelodyMap> (voxtune::MelodyMap::fromNotes (notes)),
                                          (double) apvts.state.getProperty ("learnedStart", 0.0),
                                          (int64_t) (juce::int64) apvts.state.getProperty ("learnedStartSample", (juce::int64) 0));
                    const auto minusName = apvts.state.getProperty ("minusName").toString();
                    learnSummary = (minusName.isNotEmpty() ? "Minus: " + minusName + "  -  " : juce::String())
                                   + juce::String ((int) notes.size()) + " notes (session)";
                }
            }
        }
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VoxTuneAudioProcessor();
}
