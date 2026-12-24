// Headless smoke test of the plugin processor: load a loop, play it through processBlock
// with a fake host transport, check it matches the engine, and round-trip saved state.
// Usage: beat_rearranger_plugin_smoke <loop.wav>

#include "../plugin/PluginProcessor.h"

#include "beat_rearranger/WavIO.h"

#include <cstdio>

namespace {

struct FakePlayHead : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setPpqPosition(ppq);
        info.setBpm(bpm);
        info.setIsPlaying(playing);
        return info;
    }
};

int failures = 0;
void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: %s <loop.wav>\n", argv[0]);
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI juceInit;
    const juce::File file = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    const double sr = 48000.0; // differs from the file's rate: exercises varispeed/resampling
    const int block = 512;
    BeatRearrangerProcessor proc;
    FakePlayHead head;
    head.bpm = 132.0;
    proc.setPlayHead(&head);
    proc.setPlayConfigDetails(0, 2, sr, block);
    proc.prepareToPlay(sr, block);

    // Fake a host tempo report so the bar guess uses it.
    {
        juce::AudioBuffer<float> b(2, block);
        juce::MidiBuffer m;
        head.playing = false;
        proc.processBlock(b, m);
    }

    juce::String err;
    check(proc.loadFile(file, err), "loads the loop");
    check(int(proc.apvts.getRawParameterValue("bars")->load()) == 4, "guesses 4 bars");
    auto state = proc.getPlayState();
    check(state && state->loop && state->arrangement.isIdentity(), "mash 0 builds an identity arrangement");

    // Mash 0, play from bar 2: output should equal the engine rendering of the same beats.
    head.playing = true;
    head.ppq = 4.0;
    std::vector<float> got;
    for (int i = 0; i < 40; ++i)
    {
        juce::AudioBuffer<float> b(2, block);
        juce::MidiBuffer m;
        proc.processBlock(b, m);
        got.insert(got.end(), b.getReadPointer(0), b.getReadPointer(0) + block);
        head.ppq += block * head.bpm / 60.0 / sr;
    }
    std::vector<float> want(got.size()), wantR(got.size());
    float* ptrs[2] = { want.data(), wantR.data() };
    beat_rearranger::render(*state->loop, state->arrangement, 4.0, head.bpm / 60.0 / sr, head.bpm, ptrs, 2, int(got.size()),
                     state->renderSettings);
    double maxErr = 0;
    const int fadeFrames = int(0.005 * sr) + 1; // transport fade-in at the start
    for (size_t i = size_t(fadeFrames); i < got.size(); ++i)
        maxErr = std::max(maxErr, double(std::abs(got[i] - want[i])));
    check(maxErr < 1e-5, "processBlock matches the engine after the start fade");
    check(std::abs(got[0]) < 1e-6, "starts from silence (transport fade-in)");

    // Change mash and seed, let the timer rebuild, check state round-trips.
    proc.apvts.getParameter("mash")->setValueNotifyingHost(0.7f);
    proc.setSeed(4242);
    state = proc.getPlayState();
    check(state && !state->arrangement.isIdentity() && state->arrangement.params.seed == 4242,
          "mash 0.7 + seed 4242 builds a rearrangement");

    juce::MemoryBlock saved;
    proc.getStateInformation(saved);
    BeatRearrangerProcessor proc2;
    proc2.setStateInformation(saved.getData(), int(saved.getSize()));
    auto s2 = proc2.getPlayState();
    check(s2 && s2->loop && proc2.getSeed() == 4242, "state restores the loop and seed");
    {
        bool same = s2 && s2->arrangement.segments.size() == state->arrangement.segments.size();
        for (size_t i = 0; same && i < state->arrangement.segments.size(); ++i)
            same = std::abs(s2->arrangement.segments[i].start - state->arrangement.segments[i].start) < 1e-12
                   && std::abs(s2->arrangement.segments[i].srcOffset - state->arrangement.segments[i].srcOffset) < 1e-12;
        check(same, "restored arrangement is identical");
    }

    // Offline (non-realtime) rendering follows parameter changes immediately.
    proc.setNonRealtime(true);
    proc.apvts.getParameter("mash")->setValueNotifyingHost(0.3f);
    {
        juce::AudioBuffer<float> b(2, block);
        juce::MidiBuffer m;
        proc.processBlock(b, m);
    }
    state = proc.getPlayState();
    check(state && std::abs(state->arrangement.params.mash - 0.3) < 1e-6, "offline block rebuilds on parameter change");

    // Render button.
    auto out = proc.renderToFile(2, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
    check(out.existsAsFile(), ("renders a WAV: " + out.getFullPathName() + " " + err).toRawUTF8());
    if (out.existsAsFile())
    {
        beat_rearranger::Loop l;
        std::string e;
        const bool ok = beat_rearranger::readWav(out.getFullPathName().toStdString(), l, e);
        const double expectSeconds = 2 * 4 * 60.0 / head.bpm;
        check(ok && std::abs(l.seconds() - expectSeconds) < 0.001, "render is 2 bars long at the host tempo");
        out.deleteFile();
    }

    // Render content: turn Mash up the way the knob does (parameter change only, no
    // rebuild in between: the timer may not have ticked), press Render straight away,
    // and check the WAV is the rearrangement for those settings, not the plain loop.
    proc.setNonRealtime(false);
    proc.apvts.getParameter("mash")->setValueNotifyingHost(1.0f);
    out = proc.renderToFile(4, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
    if (out.existsAsFile())
    {
        beat_rearranger::Loop rendered;
        std::string e;
        beat_rearranger::readWav(out.getFullPathName().toStdString(), rendered, e);
        out.deleteFile();

        // What mash 1 should sound like, and what the plain loop sounds like, at the same tempo and rate.
        const auto src = proc.getPlayState()->loop;
        beat_rearranger::Params p;
        p.seed = proc.getSeed();
        p.mash = 1.0;
        p.stepsPerBeat = 2;
        beat_rearranger::LoopShape shape;
        shape.bars = int(proc.apvts.getRawParameterValue("bars")->load());
        const auto mashed = beat_rearranger::buildArrangement(p, shape, {}, state->analysis.get());
        p.mash = 0.0;
        const auto plain = beat_rearranger::buildArrangement(p, shape, {}, state->analysis.get());
        const int n = int(rendered.numFrames());
        std::vector<float> wantM(static_cast<size_t>(n)), wantP(static_cast<size_t>(n)), scratchR(static_cast<size_t>(n));
        float* pm[2] = { wantM.data(), scratchR.data() };
        float* pp[2] = { wantP.data(), scratchR.data() };
        const double bpf = head.bpm / 60.0 / rendered.sampleRate;
        beat_rearranger::RenderSettings rs;
        rs.fadeMs = proc.apvts.getRawParameterValue("fade")->load();
        beat_rearranger::render(*src, mashed, 0.0, bpf, head.bpm, pm, 2, n, rs);
        beat_rearranger::render(*src, plain, 0.0, bpf, head.bpm, pp, 2, n, rs);
        double errM = 0, errP = 0;
        for (int i = 0; i < n; ++i)
        {
            const float v = rendered.channels[0][size_t(i)];
            errM = std::max(errM, double(std::abs(v - wantM[size_t(i)])));
            errP = std::max(errP, double(std::abs(v - wantP[size_t(i)])));
        }
        std::printf("      render vs mash-1 engine: max err %.5f, vs plain loop: max err %.5f\n", errM, errP);
        check(errM < 1e-3, "rendered WAV is the mash 1 rearrangement");
        check(errP > 0.05, "rendered WAV is not the plain loop");
        check(out.getFileName().contains("_m100_"), "file name records mash 100");
    }
    else
        check(false, ("render at mash 1 failed: " + err).toRawUTF8());

    // Hits mode through the plugin: parameters reach the arrangement, render is named for it.
    proc.apvts.getParameter("mode")->setValueNotifyingHost(1.0f);
    proc.apvts.getParameter("phase")->setValueNotifyingHost(0.8f);
    proc.apvts.getParameter("length")->setValueNotifyingHost(0.5f);
    proc.setSeed(proc.getSeed()); // force a rebuild (the timer isn't running here)
    state = proc.getPlayState();
    check(state && state->analysis && !state->analysis->hits.empty(), "analysis found hits on load");
    check(state && state->arrangement.params.mode == beat_rearranger::SliceMode::Hits
              && std::abs(state->arrangement.params.phase - 0.8) < 1e-6,
          "hits-mode parameters reach the arrangement");
    out = proc.renderToFile(1, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
    check(out.getFileName().contains("_hits_p80_l50_"), ("hits render is named for its settings: " + out.getFileName()).toRawUTF8());
    out.deleteFile();

    // Density reaches the arrangement and adds hits.
    {
        const size_t before = state ? state->arrangement.slots.size() : 0;
        proc.apvts.getParameter("density")->setValueNotifyingHost(0.9f);
        proc.setSeed(proc.getSeed());
        state = proc.getPlayState();
        check(state && std::abs(state->arrangement.params.density - 0.9) < 1e-6 && state->arrangement.slots.size() > before,
              "density 0.9 reaches the arrangement and adds hits");
        out = proc.renderToFile(1, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
        check(out.getFileName().contains("_d90_"), ("render name records density: " + out.getFileName()).toRawUTF8());
        check(state && std::abs(state->arrangement.params.snap - 0.5) < 1e-6 && std::abs(state->arrangement.params.autoGain - 0.4) < 1e-6,
              "snap and auto-gain defaults reach the arrangement");
        check(out.getFileName().contains("_sn50_"), ("render name records snap: " + out.getFileName()).toRawUTF8());
        check(state && state->arrangement.params.seek == 0.0, "seek defaults to off");
        check(state && state->arrangement.params.smooth == 0.0 && state->arrangement.maxRing == 0.0, "smooth defaults to off");
        out.deleteFile();
        proc.apvts.getParameter("smooth")->setValueNotifyingHost(1.0f);
        out = proc.renderToFile(1, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
        state = proc.getPlayState();
        proc.setSeed(proc.getSeed());
        state = proc.getPlayState();
        check(state && state->arrangement.maxRing > 0.0, "smooth 1 reaches the arrangement and rings slices");
        check(out.getFileName().contains("_sm100_"), ("render name records smooth: " + out.getFileName()).toRawUTF8());
        out.deleteFile();
        proc.apvts.getParameter("smooth")->setValueNotifyingHost(0.0f);
        check(!state->arrangement.room && state->arrangement.params.repeat == 0.0, "repeat and room default to off");
        for (const char* id : { "repeat", "room" })
            proc.apvts.getParameter(id)->setValueNotifyingHost(0.5f);
        out = proc.renderToFile(1, err, juce::File::getCurrentWorkingDirectory().getChildFile("build/smoke-renders"));
        check(out.getFileName().contains("_rp50_rm50_"), ("render name records repeat, room: " + out.getFileName()).toRawUTF8());
        out.deleteFile();
        proc.setSeed(proc.getSeed());
        state = proc.getPlayState();
        check(state && state->arrangement.room && state->arrangement.params.repeat > 0.4,
              "repeat and room reach the arrangement");
        for (const char* id : { "repeat", "room" })
            proc.apvts.getParameter(id)->setValueNotifyingHost(0.0f);
        proc.setSeed(proc.getSeed());
    }

    // The editor builds, lays out and paints without crashing, in both modes.
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(proc.createEditor());
        juce::Image img(juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true);
        juce::Graphics g(img);
        editor->paintEntireComponent(g, false);
        // Save a picture of the hits-mode editor for eyeballing the layout.
        {
            juce::File png = juce::File::getCurrentWorkingDirectory().getChildFile("build/editor-hits.png");
            png.deleteFile();
            juce::FileOutputStream os(png);
            juce::PNGImageFormat().writeImageToStream(img, os);
        }
        proc.apvts.getParameter("mode")->setValueNotifyingHost(0.0f);
        proc.setSeed(proc.getSeed());
        editor->paintEntireComponent(g, false);
        check(editor->getWidth() > 0, "editor paints in both modes");
    }

    std::printf(failures == 0 ? "plugin smoke test passed\n" : "%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
