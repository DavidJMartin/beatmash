// The whole plugin in one file. The window is JUCE's generic one, which shows a control for every
// parameter, so adding a knob only takes a line in parameters().

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

class __TARGET__Processor : public juce::AudioProcessor
{
public:
    __TARGET__Processor()
        : AudioProcessor(BusesProperties()
                             .withInput("Input", juce::AudioChannelSet::stereo())
                             .withOutput("Output", juce::AudioChannelSet::stereo()))
    {
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout parameters()
    {
        using Float = juce::AudioParameterFloat;
        juce::AudioProcessorValueTreeState::ParameterLayout layout;
        layout.add(std::make_unique<Float>(juce::ParameterID { "gain", 1 }, "Gain (dB)", -60.0f, 12.0f, 0.0f));
        return layout;
    }

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        const auto out = layouts.getMainOutputChannelSet();
        return out == layouts.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void prepareToPlay(double sampleRate, int) override
    {
        gain.reset(sampleRate, 0.02);
        gain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(gainDb.load()));
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        gain.setTargetValue(juce::Decibels::decibelsToGain(gainDb.load()));

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float g = gain.getNextValue();
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.getWritePointer(ch)[i] *= g;
        }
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
    bool acceptsMidi() const override { return false; }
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
    std::atomic<float>& gainDb = *state.getRawParameterValue("gain");
    juce::SmoothedValue<float> gain;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(__TARGET__Processor)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new __TARGET__Processor(); }
