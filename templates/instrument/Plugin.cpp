// The whole plugin in one file. The window is JUCE's generic one, which shows a control for every
// parameter, so adding a knob only takes a line in parameters().

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

struct Sound : juce::SynthesiserSound
{
    bool appliesToNote(int) override { return true; }
    bool appliesToChannel(int) override { return true; }
};

// One note: a sine with an attack and a release.
class Voice : public juce::SynthesiserVoice
{
public:
    Voice(std::atomic<float>& attackMs, std::atomic<float>& releaseMs) : attack(attackMs), release(releaseMs) {}

    bool canPlaySound(juce::SynthesiserSound* sound) override { return dynamic_cast<Sound*>(sound) != nullptr; }

    void startNote(int note, float velocity, juce::SynthesiserSound*, int) override
    {
        phase = 0.0;
        step = juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(note) / getSampleRate();
        level = velocity * 0.25f;
        envelope.setSampleRate(getSampleRate());
        envelope.setParameters({ attack.load() * 0.001f, 0.0f, 1.0f, release.load() * 0.001f });
        envelope.reset();
        envelope.noteOn();
    }

    void stopNote(float, bool allowTailOff) override
    {
        if (allowTailOff)
        {
            envelope.noteOff();
            return;
        }
        envelope.reset();
        clearCurrentNote();
    }

    void renderNextBlock(juce::AudioBuffer<float>& buffer, int start, int count) override
    {
        if (! isVoiceActive())
            return;

        for (int i = start; i < start + count; ++i)
        {
            const float sample = (float) std::sin(phase) * level * envelope.getNextSample();
            phase += step;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.addSample(ch, i, sample);
        }

        if (! envelope.isActive())
            clearCurrentNote();
    }

    void pitchWheelMoved(int) override {}
    void controllerMoved(int, int) override {}

private:
    std::atomic<float>& attack;
    std::atomic<float>& release;
    juce::ADSR envelope;
    double phase = 0.0, step = 0.0;
    float level = 0.0f;
};

class __TARGET__Processor : public juce::AudioProcessor
{
public:
    __TARGET__Processor()
        : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo()))
    {
        synth.addSound(new Sound());
        for (int i = 0; i < 8; ++i)
            synth.addVoice(new Voice(*state.getRawParameterValue("attack"), *state.getRawParameterValue("release")));
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout parameters()
    {
        using Float = juce::AudioParameterFloat;
        juce::AudioProcessorValueTreeState::ParameterLayout layout;
        layout.add(std::make_unique<Float>(juce::ParameterID { "attack", 1 }, "Attack (ms)", 1.0f, 2000.0f, 5.0f));
        layout.add(std::make_unique<Float>(juce::ParameterID { "release", 1 }, "Release (ms)", 5.0f, 5000.0f, 200.0f));
        return layout;
    }

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        const auto out = layouts.getMainOutputChannelSet();
        return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
    }

    void prepareToPlay(double sampleRate, int) override { synth.setCurrentPlaybackSampleRate(sampleRate); }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();
        synth.renderNextBlock(buffer, midi, 0, buffer.getNumSamples());
    }

    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor(*this); }
    bool hasEditor() const override { return true; }

    void getStateInformation(juce::MemoryBlock& data) override
    {
        if (auto xml = state.copyState().createXml())
            copyXmlToBinary(*xml, data);
    }

    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size))
            state.replaceState(juce::ValueTree::fromXml(*xml));
    }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void releaseResources() override {}

private:
    juce::AudioProcessorValueTreeState state { *this, nullptr, "state", parameters() };
    juce::Synthesiser synth;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(__TARGET__Processor)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new __TARGET__Processor(); }
