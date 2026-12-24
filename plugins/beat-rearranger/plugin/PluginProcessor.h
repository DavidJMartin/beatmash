#pragma once

#include "beat_rearranger/Room.h"
#include "beat_rearranger/Analysis.h"
#include "beat_rearranger/Arrangement.h"
#include "beat_rearranger/Loop.h"
#include "beat_rearranger/Renderer.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <memory>

// Everything the audio thread needs, built on the message thread and swapped in whole.
struct PlayState
{
    std::shared_ptr<const beat_rearranger::Loop> loop;
    std::shared_ptr<const beat_rearranger::Analysis> analysis; // onsets and per-hit features
    beat_rearranger::Arrangement arrangement;
    beat_rearranger::RenderSettings renderSettings;
    std::vector<float> overview; // peak per bin of one pass of the rearranged loop
    juce::String loopName;
};

// The inputs an arrangement is built from. A change to any of them means a rebuild.
struct BuildKey
{
    uint64_t seed = 1;
    double mash = 0;
    int stepsPerBeat = 2;
    int bars = 4;
    double fadeMs = 3;
    int mode = 0; // 0 sections, 1 hits
    double phase = 0, length = 1, spread = 0, autoGain = 0.4, density = 0.5, snap = 0.5, seek = 0, smooth = 0, repeat = 0, room = 0;
    int loopVersion = 0;
    bool operator==(const BuildKey&) const = default;
};

class BeatRearrangerProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    BeatRearrangerProcessor();
    ~BeatRearrangerProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // --- Message-thread API (editor) ---------------------------------------
    // guessLength: set the bars parameter from the file length and host tempo.
    bool loadFile(const juce::File& file, juce::String& error, bool guessLength = true);
    juce::File getLoadedFile() const { return loadedFile; }
    uint64_t getSeed() const { return seed.load(); }
    void setSeed(uint64_t newSeed);
    void reroll();
    // Bounces `bars` bars from bar 1 at the host tempo (or the loop's own tempo when the
    // host hasn't reported one) to a 24-bit WAV in ~/Music/Beat Rearranger.
    juce::File renderToFile(int bars, juce::String& error, juce::File dir = {});
    std::shared_ptr<const PlayState> getPlayState() const;
    double getLastBpm() const { return lastBpm.load(); }
    double getPlayheadBeat() const { return playheadBeat.load(); }
    bool isTransportPlaying() const { return transportPlaying.load(); }

    juce::AudioProcessorValueTreeState apvts;
    int renderBars = 8;

private:
    void timerCallback() override;
    BuildKey currentKey() const;
    std::shared_ptr<const PlayState> build(const BuildKey& key, std::shared_ptr<const beat_rearranger::Loop> loop,
                                           std::shared_ptr<const beat_rearranger::Analysis> analysis,
                                           const juce::String& name, bool withOverview) const;
    void publish(std::shared_ptr<const PlayState> state, const BuildKey& key);
    void renderBlock(const PlayState& s, float* const* out, int numCh, int numFrames, double startBeat, double bpm);

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    juce::AudioFormatManager formats;
    juce::File loadedFile;
    std::shared_ptr<const beat_rearranger::Loop> loop; // message thread
    std::shared_ptr<const beat_rearranger::Analysis> analysis; // message thread, analysed on load
    juce::String loopName;
    std::atomic<int> loopVersion { 0 };
    std::atomic<uint64_t> seed { 1 };

    // Published state: written under the lock on the message thread, read with a
    // try-lock on the audio thread. Old states sit in the graveyard until only the
    // graveyard holds them, so nothing is ever freed on the audio thread.
    mutable juce::SpinLock stateLock;
    std::shared_ptr<const PlayState> published;
    BuildKey publishedKey;
    std::vector<std::shared_ptr<const PlayState>> graveyard;

    // Audio thread.
    std::shared_ptr<const PlayState> audioState;
    juce::SmoothedValue<float> gainSmoothed;
    bool wasPlaying = false;
    float transportGain = 0.0f;
    double tailBeat = 0.0;
    double tailBpm = 120.0;

    std::atomic<double> lastBpm { 0.0 };
    std::atomic<double> playheadBeat { 0.0 };
    std::atomic<bool> transportPlaying { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BeatRearrangerProcessor)
};
