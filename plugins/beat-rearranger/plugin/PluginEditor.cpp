#include "PluginEditor.h"

namespace {
const juce::Colour kBg { 0xff16171a };
const juce::Colour kPanel { 0xff202226 };
const juce::Colour kText { 0xffd8d8d2 };
const juce::Colour kDim { 0xff7c7f86 };
const juce::Colour kAccent { 0xffe0894a };
const juce::Colour kWave { 0xffb9c0c8 };

bool isAudioFile(const juce::String& path)
{
    return juce::File(path).hasFileExtension("wav;aif;aiff;flac;mp3;m4a;caf");
}
} // namespace

void LoopView::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(r, 6.0f);
    if (dragHover)
    {
        g.setColour(kAccent);
        g.drawRoundedRectangle(r.reduced(1.0f), 6.0f, 2.0f);
    }

    const auto state = proc.getPlayState();
    if (!state || !state->loop)
    {
        g.setColour(kDim);
        g.setFont(juce::FontOptions(15.0f));
        g.drawText("Drop a drum loop here", r, juce::Justification::centred);
        return;
    }

    const auto& arr = state->arrangement;
    const double total = arr.shape.totalBeats();
    const auto inner = r.reduced(8.0f, 10.0f);
    auto xOf = [&](double beat) { return inner.getX() + float(beat / total) * inner.getWidth(); };

    // Moved slots, tinted by how far they moved.
    const bool hitsMode = arr.params.mode == beat_rearranger::SliceMode::Hits;
    for (size_t i = 0; i < arr.slots.size(); ++i)
    {
        const auto& d = arr.slots[i];
        if (d.kind == beat_rearranger::MoveKind::None && d.chunkShift == 0)
            continue;
        const float alpha = juce::jlimit(0.12f, 0.45f, float(d.distance / 6.5) * 0.45f);
        g.setColour(kAccent.withAlpha(alpha));
        // A slot runs to the next one (hits mode: the next onset, wrapping to the loop end).
        double end = d.destStart + 1.0 / arr.params.stepsPerBeat;
        if (hitsMode)
            end = i + 1 < arr.slots.size() ? arr.slots[i + 1].destStart : total;
        const float x0 = xOf(d.destStart), x1 = xOf(end);
        g.fillRect(juce::Rectangle<float>(x0, inner.getY(), x1 - x0, inner.getHeight()));
    }
    // Silent gaps.
    for (const auto& s : arr.segments)
    {
        if (!s.silent)
            continue;
        g.setColour(juce::Colours::black.withAlpha(0.35f));
        g.fillRect(juce::Rectangle<float>(xOf(s.start), inner.getY(), xOf(s.end) - xOf(s.start), inner.getHeight()));
    }

    // Grid: bars strong, beats medium, slots faint.
    const int slotsPerBeat = hitsMode ? 1 : arr.params.stepsPerBeat;
    for (int i = 0; i <= int(total) * slotsPerBeat; ++i)
    {
        const double beat = double(i) / slotsPerBeat;
        const bool isBar = i % (slotsPerBeat * arr.shape.beatsPerBar) == 0;
        const bool isBeat = i % slotsPerBeat == 0;
        g.setColour(kText.withAlpha(isBar ? 0.35f : isBeat ? 0.14f : 0.05f));
        g.drawVerticalLine(juce::roundToInt(xOf(beat)), inner.getY(), inner.getBottom());
    }

    // Detected hits: ticks along the top, brighter for louder hits.
    if (state->analysis && state->analysis->numFrames > 0)
    {
        const double fpb = double(state->analysis->numFrames) / total;
        for (const auto& h : state->analysis->hits)
        {
            g.setColour(kAccent.withAlpha(0.35f + 0.65f * h.loudnessRank));
            const float x = xOf(std::fmod(h.onset / fpb, total));
            g.fillRect(juce::Rectangle<float>(x - 0.5f, r.getY() + 2.0f, 1.5f, 7.0f));
        }
    }

    // Waveform.
    if (!state->overview.empty())
    {
        g.setColour(kWave);
        const float mid = inner.getCentreY();
        const float half = inner.getHeight() * 0.48f;
        const int bins = int(state->overview.size());
        const int w = juce::roundToInt(inner.getWidth());
        for (int x = 0; x < w; ++x)
        {
            const int b0 = x * bins / w, b1 = std::max(b0 + 1, (x + 1) * bins / w);
            float peak = 0.0f;
            for (int b = b0; b < b1 && b < bins; ++b)
                peak = std::max(peak, state->overview[size_t(b)]);
            const float h = std::sqrt(std::min(1.0f, peak)) * half; // sqrt: quiet tails stay visible
            g.drawVerticalLine(juce::roundToInt(inner.getX()) + x, mid - h, mid + h);
        }
    }

    // Playhead.
    if (proc.isTransportPlaying())
    {
        double b = std::fmod(proc.getPlayheadBeat(), total);
        if (b < 0)
            b += total;
        g.setColour(kAccent);
        g.drawVerticalLine(juce::roundToInt(xOf(b)), r.getY() + 2.0f, r.getBottom() - 2.0f);
    }
}

BeatRearrangerEditor::BeatRearrangerEditor(BeatRearrangerProcessor& p) : AudioProcessorEditor(&p), proc(p), loopView(p)
{
    lnf.setColour(juce::Slider::rotarySliderFillColourId, kAccent);
    lnf.setColour(juce::Slider::rotarySliderOutlineColourId, kPanel.brighter(0.15f));
    lnf.setColour(juce::Slider::thumbColourId, kAccent);
    lnf.setColour(juce::Slider::textBoxTextColourId, kText);
    lnf.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    lnf.setColour(juce::Label::textColourId, kText);
    lnf.setColour(juce::TextButton::buttonColourId, kPanel.brighter(0.08f));
    lnf.setColour(juce::TextButton::textColourOffId, kText);
    lnf.setColour(juce::ComboBox::backgroundColourId, kPanel.brighter(0.08f));
    lnf.setColour(juce::ComboBox::textColourId, kText);
    lnf.setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    lnf.setColour(juce::PopupMenu::backgroundColourId, kPanel);
    setLookAndFeel(&lnf);

    addAndMakeVisible(loopView);
    addAndMakeVisible(loadButton);
    loadButton.onClick = [this] { browse(); };

    auto setupKnob = [this](juce::Slider& s, juce::Label& l, const juce::String& text, int textBoxW) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, textBoxW, 18);
        addAndMakeVisible(s);
        l.setText(text, juce::dontSendNotification);
        l.setJustificationType(juce::Justification::centred);
        l.setColour(juce::Label::textColourId, kDim);
        addAndMakeVisible(l);
    };
    setupKnob(mash, mashLabel, "MASH", 70);
    setupKnob(bars, barsLabel, "LOOP BARS", 50);
    setupKnob(fade, fadeLabel, "FADE", 60);
    setupKnob(gain, gainLabel, "GAIN", 60);
    setupKnob(phase, phaseLabel, "PHASE", 60);
    setupKnob(length, lengthLabel, "LENGTH", 60);
    setupKnob(spread, spreadLabel, "SPREAD", 60);
    setupKnob(density, densityLabel, "DENSITY", 60);
    setupKnob(snap, snapLabel, "SNAP", 60);
    setupKnob(seek, seekLabel, "SEEK", 60);
    setupKnob(smooth, smoothLabel, "SMOOTH", 60);
    setupKnob(repeat, repeatLabel, "REPEAT", 60);
    setupKnob(room, roomLabel, "ROOM", 60);
    setupKnob(autoGain, autoGainLabel, "AUTO-GAIN", 60);

    mode.addItemList({ "Sections", "Hits" }, 1);
    addAndMakeVisible(mode);
    modeLabel.setText("SLICE", juce::dontSendNotification);
    modeLabel.setJustificationType(juce::Justification::centred);
    modeLabel.setColour(juce::Label::textColourId, kDim);
    addAndMakeVisible(modeLabel);

    grid.addItemList({ "1/4", "1/8", "1/16" }, 1);
    addAndMakeVisible(grid);
    gridLabel.setText("GRID", juce::dontSendNotification);
    gridLabel.setJustificationType(juce::Justification::centred);
    gridLabel.setColour(juce::Label::textColourId, kDim);
    addAndMakeVisible(gridLabel);

    mashAtt = std::make_unique<SliderAttachment>(proc.apvts, "mash", mash);
    barsAtt = std::make_unique<SliderAttachment>(proc.apvts, "bars", bars);
    fadeAtt = std::make_unique<SliderAttachment>(proc.apvts, "fade", fade);
    gainAtt = std::make_unique<SliderAttachment>(proc.apvts, "gain", gain);
    gridAtt = std::make_unique<ComboAttachment>(proc.apvts, "grid", grid);
    modeAtt = std::make_unique<ComboAttachment>(proc.apvts, "mode", mode);
    phaseAtt = std::make_unique<SliderAttachment>(proc.apvts, "phase", phase);
    lengthAtt = std::make_unique<SliderAttachment>(proc.apvts, "length", length);
    spreadAtt = std::make_unique<SliderAttachment>(proc.apvts, "spread", spread);
    densityAtt = std::make_unique<SliderAttachment>(proc.apvts, "density", density);
    snapAtt = std::make_unique<SliderAttachment>(proc.apvts, "snap", snap);
    seekAtt = std::make_unique<SliderAttachment>(proc.apvts, "seek", seek);
    smoothAtt = std::make_unique<SliderAttachment>(proc.apvts, "smooth", smooth);
    repeatAtt = std::make_unique<SliderAttachment>(proc.apvts, "repeat", repeat);
    roomAtt = std::make_unique<SliderAttachment>(proc.apvts, "room", room);
    autoGainAtt = std::make_unique<SliderAttachment>(proc.apvts, "autogain", autoGain);
    mode.onChange = [this] { updateModeControls(); };
    updateModeControls();

    seedLabel.setText("SEED", juce::dontSendNotification);
    seedLabel.setJustificationType(juce::Justification::centred);
    seedLabel.setColour(juce::Label::textColourId, kDim);
    addAndMakeVisible(seedLabel);
    seedValue.setEditable(true);
    seedValue.setJustificationType(juce::Justification::centred);
    seedValue.setColour(juce::Label::backgroundColourId, kPanel.brighter(0.08f));
    seedValue.onTextChange = [this] {
        const auto v = seedValue.getText().trim();
        if (v.containsOnly("0123456789") && v.isNotEmpty())
            proc.setSeed(uint64_t(v.getLargeIntValue()));
        shownSeed = 0; // force refresh
    };
    addAndMakeVisible(seedValue);
    addAndMakeVisible(rerollButton);
    rerollButton.onClick = [this] { proc.reroll(); };

    renderBarsSlider.setSliderStyle(juce::Slider::IncDecButtons);
    renderBarsSlider.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 36, 22);
    renderBarsSlider.setRange(1, 64, 1);
    renderBarsSlider.setValue(proc.renderBars, juce::dontSendNotification);
    renderBarsSlider.onValueChange = [this] { proc.renderBars = int(renderBarsSlider.getValue()); };
    addAndMakeVisible(renderBarsSlider);
    renderBarsLabel.setText("bars", juce::dontSendNotification);
    renderBarsLabel.setColour(juce::Label::textColourId, kDim);
    addAndMakeVisible(renderBarsLabel);
    addAndMakeVisible(renderButton);
    renderButton.onClick = [this] { doRender(); };
    addAndMakeVisible(revealButton);
    revealButton.onClick = [this] {
        if (lastRender.existsAsFile())
            lastRender.revealToUser();
    };
    revealButton.setEnabled(false);

    status.setColour(juce::Label::textColourId, kDim);
    status.setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(status);
    const auto f = proc.getLoadedFile();
    setStatus(f.existsAsFile() ? f.getFileName() : juce::String("No loop loaded"));

    setSize(900, 470);
    startTimerHz(30);
}

BeatRearrangerEditor::~BeatRearrangerEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void BeatRearrangerEditor::paint(juce::Graphics& g)
{
    g.fillAll(kBg);
    g.setColour(kText);
    g.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    g.drawText("beat rearranger", 16, 10, 200, 24, juce::Justification::centredLeft);
}

void BeatRearrangerEditor::resized()
{
    auto r = getLocalBounds().reduced(16, 10);
    auto top = r.removeFromTop(26);
    loadButton.setBounds(top.removeFromRight(80));
    r.removeFromTop(8);
    loopView.setBounds(r.removeFromTop(150));
    r.removeFromTop(10);

    auto bottom = r.removeFromBottom(24);
    status.setBounds(bottom);
    r.removeFromBottom(4);

    auto knob = [](juce::Rectangle<int>& row, juce::Slider& s, juce::Label& l, int w) {
        auto col = row.removeFromLeft(w);
        l.setBounds(col.removeFromTop(16));
        s.setBounds(col);
        row.removeFromLeft(6);
    };
    auto combo = [](juce::Rectangle<int>& col, juce::Label& l, juce::Component& c) {
        l.setBounds(col.removeFromTop(16));
        c.setBounds(col.removeFromTop(24).reduced(4, 0));
        col.removeFromTop(8);
    };

    // Left: mash, big, spanning both rows. Right: render column.
    knob(r, mash, mashLabel, 120);
    auto renderCol = r.removeFromRight(130).reduced(4, 0);
    renderCol.removeFromTop(16);
    auto row = renderCol.removeFromTop(24);
    renderBarsSlider.setBounds(row.removeFromLeft(90));
    renderBarsLabel.setBounds(row);
    renderCol.removeFromTop(8);
    renderButton.setBounds(renderCol.removeFromTop(28));
    renderCol.removeFromTop(6);
    revealButton.setBounds(renderCol.removeFromTop(24));

    // Middle, two rows: what works in both modes on top, hits-mode knobs below.
    auto row1 = r.removeFromTop(r.getHeight() / 2 - 4);
    r.removeFromTop(8);
    auto row2 = r;
    {
        auto col = row1.removeFromLeft(90);
        combo(col, modeLabel, mode);
        combo(col, gridLabel, grid);
        row1.removeFromLeft(6);
    }
    knob(row1, bars, barsLabel, 70);
    knob(row1, repeat, repeatLabel, 64);
    knob(row1, smooth, smoothLabel, 64);
    knob(row1, room, roomLabel, 64);
    row1.removeFromLeft(12);
    knob(row1, fade, fadeLabel, 64);
    knob(row1, gain, gainLabel, 64);
    {
        auto col = row2.removeFromLeft(90);
        seedLabel.setBounds(col.removeFromTop(16));
        seedValue.setBounds(col.removeFromTop(24).reduced(4, 0));
        col.removeFromTop(4);
        rerollButton.setBounds(col.removeFromTop(24).reduced(4, 0));
        row2.removeFromLeft(6);
    }
    knob(row2, density, densityLabel, 64);
    knob(row2, phase, phaseLabel, 64);
    knob(row2, length, lengthLabel, 64);
    knob(row2, spread, spreadLabel, 64);
    knob(row2, snap, snapLabel, 64);
    knob(row2, seek, seekLabel, 64);
    knob(row2, autoGain, autoGainLabel, 64);
}

void BeatRearrangerEditor::updateModeControls()
{
    const bool hits = mode.getSelectedItemIndex() == 1;
    const bool usesGrid = !hits;
    for (juce::Component* c : { (juce::Component*) &density, (juce::Component*) &densityLabel, (juce::Component*) &snap, (juce::Component*) &snapLabel, (juce::Component*) &seek, (juce::Component*) &seekLabel, (juce::Component*) &phase, (juce::Component*) &length, (juce::Component*) &spread,
                                (juce::Component*) &autoGain, (juce::Component*) &phaseLabel, (juce::Component*) &lengthLabel,
                                (juce::Component*) &spreadLabel, (juce::Component*) &autoGainLabel })
        c->setAlpha(hits ? 1.0f : 0.35f);
    grid.setAlpha(usesGrid ? 1.0f : 0.35f);
    gridLabel.setAlpha(usesGrid ? 1.0f : 0.35f);
}

void BeatRearrangerEditor::timerCallback()
{
    loopView.repaint();
    const auto s = proc.getSeed();
    if (s != shownSeed && !seedValue.isBeingEdited())
    {
        shownSeed = s;
        seedValue.setText(juce::String(juce::int64(s)), juce::dontSendNotification);
    }
}

bool BeatRearrangerEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    return files.size() == 1 && isAudioFile(files[0]);
}

void BeatRearrangerEditor::fileDragEnter(const juce::StringArray&, int, int)
{
    loopView.dragHover = true;
    loopView.repaint();
}

void BeatRearrangerEditor::fileDragExit(const juce::StringArray&)
{
    loopView.dragHover = false;
    loopView.repaint();
}

void BeatRearrangerEditor::filesDropped(const juce::StringArray& files, int, int)
{
    loopView.dragHover = false;
    juce::String err;
    if (proc.loadFile(juce::File(files[0]), err))
        setStatus(juce::File(files[0]).getFileName());
    else
        setStatus(err);
}

void BeatRearrangerEditor::browse()
{
    chooser = std::make_unique<juce::FileChooser>("Load a drum loop", proc.getLoadedFile(), "*.wav;*.aif;*.aiff;*.flac;*.mp3");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& fc) {
                             const auto f = fc.getResult();
                             if (!f.existsAsFile())
                                 return;
                             juce::String err;
                             setStatus(proc.loadFile(f, err) ? f.getFileName() : err);
                         });
}

void BeatRearrangerEditor::doRender()
{
    juce::String err;
    const auto f = proc.renderToFile(proc.renderBars, err);
    if (f.existsAsFile())
    {
        lastRender = f;
        revealButton.setEnabled(true);
        setStatus("Rendered " + f.getFileName());
    }
    else
        setStatus(err);
}
