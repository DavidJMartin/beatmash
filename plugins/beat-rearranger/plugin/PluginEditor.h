#pragma once

#include "PluginProcessor.h"

#include <juce_audio_utils/juce_audio_utils.h>

// Waveform of the rearranged loop, the slot grid, moved slots tinted, and the playhead.
class LoopView : public juce::Component
{
public:
    explicit LoopView(BeatRearrangerProcessor& p) : proc(p) {}
    void paint(juce::Graphics& g) override;
    bool dragHover = false;

private:
    BeatRearrangerProcessor& proc;
};

class BeatRearrangerEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit BeatRearrangerEditor(BeatRearrangerProcessor&);
    ~BeatRearrangerEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray& files, int, int) override;

private:
    void timerCallback() override;
    void browse();
    void doRender();
    void setStatus(const juce::String& text) { status.setText(text, juce::dontSendNotification); }

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    BeatRearrangerProcessor& proc;
    juce::LookAndFeel_V4 lnf;

    LoopView loopView;
    juce::TextButton loadButton { "Load..." };

    void updateModeControls();

    juce::Slider mash, bars, fade, gain;
    juce::Label mashLabel, barsLabel, fadeLabel, gainLabel, gridLabel, seedLabel, modeLabel;
    juce::ComboBox grid, mode;
    std::unique_ptr<SliderAttachment> mashAtt, barsAtt, fadeAtt, gainAtt;
    std::unique_ptr<ComboAttachment> gridAtt, modeAtt;

    // Hits mode.
    juce::Slider density, phase, length, spread, snap, seek, autoGain, smooth, repeat, room;
    juce::Label densityLabel, phaseLabel, lengthLabel, spreadLabel, snapLabel, seekLabel, autoGainLabel, smoothLabel, repeatLabel, roomLabel;
    std::unique_ptr<SliderAttachment> densityAtt, phaseAtt, lengthAtt, spreadAtt, snapAtt, seekAtt, autoGainAtt, smoothAtt, repeatAtt, roomAtt;

    juce::Label seedValue;
    juce::TextButton rerollButton { "Reroll" };

    juce::Slider renderBarsSlider;
    juce::Label renderBarsLabel;
    juce::TextButton renderButton { "Render" };
    juce::TextButton revealButton { "Show" };
    juce::File lastRender;

    juce::Label status;
    std::unique_ptr<juce::FileChooser> chooser;
    uint64_t shownSeed = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BeatRearrangerEditor)
};
