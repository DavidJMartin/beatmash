#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "beat_rearranger/Hash.h"

namespace {
const juce::StringArray kGridNames { "1/4", "1/8", "1/16" };
constexpr int kGridSteps[] = { 1, 2, 4 };
constexpr int kOverviewBins = 1200;
constexpr double kTransportFadeSeconds = 0.005;
} // namespace

BeatRearrangerProcessor::BeatRearrangerProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "BeatRearranger", createLayout())
{
    formats.registerBasicFormats();
    startTimerHz(30);
}

BeatRearrangerProcessor::~BeatRearrangerProcessor() { stopTimer(); }

juce::AudioProcessorValueTreeState::ParameterLayout BeatRearrangerProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    const auto twoDecimals = AudioParameterFloatAttributes().withStringFromValueFunction(
        [](float v, int) { return String(v, 2); });
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "mash", 1 }, "Mash", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterChoice>(ParameterID { "grid", 1 }, "Grid", kGridNames, 1));
    layout.add(std::make_unique<AudioParameterInt>(ParameterID { "bars", 1 }, "Loop bars", 1, 32, 4));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "fade", 1 }, "Fade",
                                                     NormalisableRange<float>(1.0f, 5.0f, 0.1f), 3.0f,
                                                     AudioParameterFloatAttributes().withLabel("ms")));
    layout.add(std::make_unique<AudioParameterChoice>(ParameterID { "mode", 1 }, "Slice mode", StringArray { "Sections", "Hits" }, 0));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "phase", 1 }, "Phase", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "length", 1 }, "Length", NormalisableRange<float>(0.0f, 1.0f), 1.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "spread", 1 }, "Spread", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "density", 1 }, "Density", NormalisableRange<float>(0.0f, 1.0f), 0.5f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "snap", 1 }, "Snap", NormalisableRange<float>(0.0f, 1.0f), 0.5f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "seek", 1 }, "Seek", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "smooth", 1 }, "Smooth", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "repeat", 1 }, "Repeat", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "room", 1 }, "Room", NormalisableRange<float>(0.0f, 1.0f), 0.0f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "autogain", 1 }, "Auto-gain", NormalisableRange<float>(0.0f, 1.0f), 0.4f, twoDecimals));
    layout.add(std::make_unique<AudioParameterFloat>(ParameterID { "gain", 1 }, "Gain",
                                                     NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f,
                                                     AudioParameterFloatAttributes().withLabel("dB")));
    return layout;
}

bool BeatRearrangerProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void BeatRearrangerProcessor::prepareToPlay(double sampleRate, int)
{
    gainSmoothed.reset(sampleRate, 0.02);
    gainSmoothed.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(apvts.getRawParameterValue("gain")->load()));
    transportGain = 0.0f;
    wasPlaying = false;
}

BuildKey BeatRearrangerProcessor::currentKey() const
{
    BuildKey k;
    k.seed = seed.load();
    k.mash = apvts.getRawParameterValue("mash")->load();
    k.stepsPerBeat = kGridSteps[juce::jlimit(0, 2, int(apvts.getRawParameterValue("grid")->load()))];
    k.bars = int(apvts.getRawParameterValue("bars")->load());
    k.fadeMs = apvts.getRawParameterValue("fade")->load();
    k.mode = int(apvts.getRawParameterValue("mode")->load());
    k.phase = apvts.getRawParameterValue("phase")->load();
    k.length = apvts.getRawParameterValue("length")->load();
    k.spread = apvts.getRawParameterValue("spread")->load();
    k.density = apvts.getRawParameterValue("density")->load();
    k.snap = apvts.getRawParameterValue("snap")->load();
    k.seek = apvts.getRawParameterValue("seek")->load();
    k.smooth = apvts.getRawParameterValue("smooth")->load();
    k.repeat = apvts.getRawParameterValue("repeat")->load();
    k.room = apvts.getRawParameterValue("room")->load();
    k.autoGain = apvts.getRawParameterValue("autogain")->load();
    k.loopVersion = loopVersion.load();
    return k;
}

std::shared_ptr<const PlayState> BeatRearrangerProcessor::build(const BuildKey& key, std::shared_ptr<const beat_rearranger::Loop> l,
                                                          std::shared_ptr<const beat_rearranger::Analysis> an,
                                                          const juce::String& name, bool withOverview) const
{
    auto s = std::make_shared<PlayState>();
    s->loop = std::move(l);
    s->analysis = std::move(an);
    s->loopName = name;
    beat_rearranger::Params p;
    p.seed = key.seed;
    p.mash = key.mash;
    p.stepsPerBeat = key.stepsPerBeat;
    p.mode = key.mode == 1 ? beat_rearranger::SliceMode::Hits : beat_rearranger::SliceMode::Sections;
    p.phase = key.phase;
    p.length = key.length;
    p.spread = key.spread;
    p.density = key.density;
    p.snap = key.snap;
    p.seek = key.seek;
    p.smooth = key.smooth;
    p.repeat = key.repeat;
    p.room = key.room;
    p.autoGain = key.autoGain;
    beat_rearranger::LoopShape shape;
    shape.bars = key.bars;
    s->arrangement = beat_rearranger::buildArrangement(p, shape, {}, s->analysis.get());
    s->renderSettings.fadeMs = key.fadeMs;
    if (s->loop)
        beat_rearranger::addRoom(*s->loop, s->arrangement, s->renderSettings);

    if (withOverview && s->loop && s->loop->numFrames() > 0)
    {
        // One pass of the rearranged loop at its own tempo, reduced to peaks.
        const auto frames = int(s->loop->numFrames());
        const double total = shape.totalBeats();
        const double bpm = total * 60.0 / s->loop->seconds();
        std::vector<float> tmpL(static_cast<size_t>(frames)), tmpR(static_cast<size_t>(frames));
        float* ptrs[2] = { tmpL.data(), tmpR.data() };
        beat_rearranger::render(*s->loop, s->arrangement, 0.0, total / frames, bpm, ptrs, 2, frames, s->renderSettings);
        s->overview.assign(kOverviewBins, 0.0f);
        for (int i = 0; i < frames; ++i)
        {
            const int bin = int(int64_t(i) * kOverviewBins / frames);
            s->overview[size_t(bin)] = std::max(s->overview[size_t(bin)], std::max(std::abs(tmpL[size_t(i)]), std::abs(tmpR[size_t(i)])));
        }
    }
    return s;
}

void BeatRearrangerProcessor::publish(std::shared_ptr<const PlayState> state, const BuildKey& key)
{
    const juce::SpinLock::ScopedLockType lock(stateLock);
    published = state;
    publishedKey = key;
    graveyard.push_back(std::move(state));
}

std::shared_ptr<const PlayState> BeatRearrangerProcessor::getPlayState() const
{
    const juce::SpinLock::ScopedLockType lock(stateLock);
    return published;
}

void BeatRearrangerProcessor::timerCallback()
{
    const BuildKey key = currentKey();
    bool needsBuild;
    {
        const juce::SpinLock::ScopedLockType lock(stateLock);
        needsBuild = !(key == publishedKey) || published == nullptr;
        // Free states nobody else holds any more (the audio thread has moved on).
        graveyard.erase(std::remove_if(graveyard.begin(), graveyard.end(),
                                       [this](const auto& s) { return s.use_count() == 1 && s != published; }),
                        graveyard.end());
    }
    if (needsBuild && loop)
        publish(build(key, loop, analysis, loopName, true), key);
}

void BeatRearrangerProcessor::renderBlock(const PlayState& s, float* const* out, int numCh, int numFrames, double startBeat, double bpm)
{
    const double beatsPerFrame = bpm / 60.0 / getSampleRate();
    beat_rearranger::render(*s.loop, s.arrangement, startBeat, beatsPerFrame, bpm, out, numCh, numFrames, s.renderSettings);
}

void BeatRearrangerProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    const int numFrames = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    buffer.clear();

    BuildKey stateKey;
    {
        const juce::SpinLock::ScopedTryLockType lock(stateLock);
        if (lock.isLocked())
        {
            if (published != audioState)
                audioState = published; // the graveyard still holds the old one
            stateKey = publishedKey;
        }
    }

    // Offline bounces run faster than the timer: rebuild here so automation is followed
    // and the bounce matches the settings at each block.
    if (isNonRealtime() && audioState && audioState->loop)
    {
        BuildKey k = currentKey();
        k.loopVersion = stateKey.loopVersion;
        if (!(k == stateKey))
        {
            auto s = build(k, audioState->loop, audioState->analysis, audioState->loopName, false);
            publish(s, k);
            audioState = s;
        }
    }

    bool playing = false;
    double ppq = 0.0, bpm = 0.0;
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto p = pos->getPpqPosition())
                ppq = *p;
            else
                playing = false;
            if (auto b = pos->getBpm())
                bpm = *b;
        }
    }
    if (bpm > 0)
        lastBpm.store(bpm);
    else
        bpm = 120.0;
    transportPlaying.store(playing);

    if (!audioState || !audioState->loop || numCh == 0)
    {
        wasPlaying = playing;
        return;
    }

    const float step = float(1.0 / (kTransportFadeSeconds * getSampleRate()));
    float* const* out = buffer.getArrayOfWritePointers();

    if (playing)
    {
        if (!wasPlaying)
            transportGain = 0.0f;
        renderBlock(*audioState, out, numCh, numFrames, ppq, bpm);
        tailBeat = ppq + numFrames * bpm / 60.0 / getSampleRate();
        tailBpm = bpm;
        playheadBeat.store(ppq);
    }
    else if (transportGain > 0.0f)
    {
        // Let the sound fade out over a few ms after stop instead of cutting it.
        renderBlock(*audioState, out, numCh, numFrames, tailBeat, tailBpm);
        tailBeat += numFrames * tailBpm / 60.0 / getSampleRate();
    }
    else
    {
        wasPlaying = false;
        return;
    }
    wasPlaying = playing;

    gainSmoothed.setTargetValue(juce::Decibels::decibelsToGain(apvts.getRawParameterValue("gain")->load()));
    for (int i = 0; i < numFrames; ++i)
    {
        const float g = transportGain * gainSmoothed.getNextValue();
        for (int ch = 0; ch < numCh; ++ch)
            out[ch][i] *= g;
        transportGain = playing ? std::min(1.0f, transportGain + step) : std::max(0.0f, transportGain - step);
    }
}

bool BeatRearrangerProcessor::loadFile(const juce::File& file, juce::String& error, bool guessLength)
{
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader)
    {
        error = "Can't read " + file.getFileName();
        return false;
    }
    const auto frames = reader->lengthInSamples;
    if (frames < 64 || reader->sampleRate <= 0 || frames > int64_t(reader->sampleRate * 600))
    {
        error = "Loop must be between a few ms and 10 minutes long";
        return false;
    }
    const int nch = juce::jlimit(1, 2, int(reader->numChannels));
    juce::AudioBuffer<float> buf(nch, int(frames));
    reader->read(&buf, 0, int(frames), 0, true, nch > 1);

    auto l = std::make_shared<beat_rearranger::Loop>();
    l->sampleRate = reader->sampleRate;
    l->channels.resize(size_t(nch));
    for (int ch = 0; ch < nch; ++ch)
        l->channels[size_t(ch)].assign(buf.getReadPointer(ch), buf.getReadPointer(ch) + frames);

    analysis = std::make_shared<const beat_rearranger::Analysis>(beat_rearranger::analyse(*l));
    loop = std::move(l);
    loadedFile = file;
    loopName = file.getFileNameWithoutExtension();
    if (guessLength)
    {
        const double bpm = lastBpm.load() > 0 ? lastBpm.load() : 120.0;
        const int bars = beat_rearranger::guessBars(loop->seconds(), bpm);
        if (auto* p = apvts.getParameter("bars"))
            p->setValueNotifyingHost(p->convertTo0to1(float(bars)));
    }
    ++loopVersion;
    timerCallback(); // build now rather than on the next tick
    return true;
}

void BeatRearrangerProcessor::setSeed(uint64_t newSeed)
{
    seed.store(newSeed);
    timerCallback();
}

void BeatRearrangerProcessor::reroll()
{
    // Choosing a new seed is the one place randomness is fine: everything after it is
    // a pure function of the seed.
    setSeed(beat_rearranger::splitmix64(seed.load() ^ uint64_t(juce::Time::getHighResolutionTicks())) & 0xFFFFFFFFull);
}

juce::File BeatRearrangerProcessor::renderToFile(int bars, juce::String& error, juce::File dir)
{
    // Build from the knobs as they are right now rather than using the last published
    // state: that one is rebuilt on a timer and can lag the knobs, which rendered an older
    // arrangement (e.g. the plain loop) under the current settings' file name.
    if (!loop)
    {
        error = "Load a loop first";
        return {};
    }
    const BuildKey key = currentKey();
    const auto state = build(key, loop, analysis, loopName, false);
    const double total = state->arrangement.shape.totalBeats();
    const double bpm = lastBpm.load() > 0 ? lastBpm.load() : total * 60.0 / state->loop->seconds();
    const double sr = getSampleRate() > 0 ? getSampleRate() : state->loop->sampleRate;
    const int beatsPerBar = state->arrangement.shape.beatsPerBar;
    const auto frames = int(std::lround(bars * beatsPerBar * 60.0 / bpm * sr));

    juce::AudioBuffer<float> buf(2, frames);
    beat_rearranger::render(*state->loop, state->arrangement, 0.0, bpm / 60.0 / sr, bpm, buf.getArrayOfWritePointers(), 2,
                     frames, state->renderSettings);
    buf.applyGain(juce::Decibels::decibelsToGain(apvts.getRawParameterValue("gain")->load()));

    if (dir == juce::File())
        dir = juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Beat Rearranger");
    if (!dir.createDirectory())
    {
        error = "Can't create " + dir.getFullPathName();
        return {};
    }
    auto pct = [](double v) { return juce::String(juce::roundToInt(v * 100)); };
    const auto mode = state->arrangement.params.mode;
    const bool hitsMode = mode == beat_rearranger::SliceMode::Hits;
    const juce::String grid = "g" + juce::String(key.stepsPerBeat * 4);
    const juce::String slicing = hitsMode ? juce::String("hits_p") + pct(key.phase) + "_l" + pct(key.length) + "_sp" + pct(key.spread) + "_d" + pct(key.density) + "_sn" + pct(key.snap) + (key.seek > 0 ? "_sk" + pct(key.seek) : juce::String())
                                          : grid;
    const juce::String name = state->loopName + "_s" + juce::String(juce::int64(key.seed)) + "_m" + pct(key.mash) + "_"
                              + slicing + (key.smooth > 0 ? "_sm" + pct(key.smooth) : juce::String())
                              + (key.repeat > 0 ? "_rp" + pct(key.repeat) : juce::String())
                              + (key.room > 0 ? "_rm" + pct(key.room) : juce::String()) + "_" + juce::String(bars) + "bars_" + juce::String(juce::roundToInt(bpm)) + "bpm";
    const auto file = dir.getNonexistentChildFile(name, ".wav", false);

    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(file);
    if (static_cast<juce::FileOutputStream*>(stream.get())->failedToOpen())
    {
        error = "Can't write " + file.getFullPathName();
        return {};
    }
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions {}
                                                  .withSampleRate(sr)
                                                  .withNumChannels(2)
                                                  .withBitsPerSample(24));
    if (!writer || !writer->writeFromAudioSampleBuffer(buf, 0, frames))
    {
        error = "Writing the WAV failed";
        return {};
    }
    return file;
}

void BeatRearrangerProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty("seed", juce::String::toHexString(juce::int64(seed.load())), nullptr);
    state.setProperty("file", loadedFile.getFullPathName(), nullptr);
    state.setProperty("renderBars", renderBars, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void BeatRearrangerProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml)
        return;
    auto state = juce::ValueTree::fromXml(*xml);
    if (!state.isValid() || !state.hasType(apvts.state.getType()))
        return;
    apvts.replaceState(state);
    seed.store(uint64_t(state.getProperty("seed").toString().getHexValue64()));
    renderBars = int(state.getProperty("renderBars", 8));
    const juce::File f(state.getProperty("file").toString());
    juce::String err;
    if (f.existsAsFile())
        loadFile(f, err, false);
}

juce::AudioProcessorEditor* BeatRearrangerProcessor::createEditor() { return new BeatRearrangerEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BeatRearrangerProcessor(); }
