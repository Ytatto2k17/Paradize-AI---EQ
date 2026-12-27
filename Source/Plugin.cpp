#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Analyzer.h"

using APVTS = juce::AudioProcessorValueTreeState;
static juce::String pid(int band, const char* name) { return "b" + juce::String(band + 1) + "_" + name; }

static APVTS::ParameterLayout makeLayout() {
    APVTS::ParameterLayout out;
    auto id = [](const juce::String& s) { return juce::ParameterID { s, 1 }; };
    auto num = [&](const juce::String& s, float lo, float hi, float def, float centre = 0) {
        juce::NormalisableRange<float> r(lo, hi);
        if (centre > 0) r.setSkewForCentre(centre);
        out.add(std::make_unique<juce::AudioParameterFloat>(id(s), s, r, def));
    };
    for (int b = 0; b < pz::kBands; ++b) {
        auto flag = [&](const char* n) { out.add(std::make_unique<juce::AudioParameterBool>(id(pid(b, n)), pid(b, n), false)); };
        auto pick = [&](const char* n, juce::StringArray c) { out.add(std::make_unique<juce::AudioParameterChoice>(id(pid(b, n)), pid(b, n), c, 0)); };
        flag("on"); flag("dyn"); flag("rms");
        pick("type", { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch", "Band Pass", "Tilt" });
        pick("slope", { "12 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct" });
        pick("route", { "Stereo", "Left", "Right", "Mid", "Side" });
        num(pid(b, "freq"), 10, 22000, 1000, 640);
        num(pid(b, "gain"), -18, 18, 0);
        num(pid(b, "q"), 0.1f, 18, 0.707f, 1);
        num(pid(b, "thr"), -60, 0, -24);
        num(pid(b, "range"), -18, 18, -6);
        num(pid(b, "knee"), 0.1f, 24, 6);
        num(pid(b, "atk"), 0.1f, 200, 10, 15);
        num(pid(b, "rel"), 5, 2000, 120, 150);
    }
    num("output", -18, 18, 0);
    return out;
}

class Processor : public juce::AudioProcessor, private juce::Timer {
public:
    APVTS state;
    std::atomic<float> dyn[pz::kBands] {};
    juce::AbstractFifo fifo { 8192 };
    float fifoData[8192] {};

    Processor() : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo(), true)
                                                  .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)
                                                  .withOutput("Out", juce::AudioChannelSet::stereo(), true)),
                  state(*this, nullptr, "PARADIZEAI", makeLayout()) {
        for (int b = 0; b < pz::kBands; ++b) {
            const char* names[] = { "on", "dyn", "rms", "type", "slope", "route", "freq", "gain", "q", "thr", "range", "knee", "atk", "rel" };
            for (int i = 0; i < 14; ++i) raw[b][i] = state.getRawParameterValue(pid(b, names[i]));
        }
        out = state.getRawParameterValue("output");
        inSpec.reset(48000); side.reset(48000); startTimerHz(20);
    }
    ~Processor() override { stopTimer(); }
    // --- asistente (todo en el hilo de mensajes) ---
    std::vector<pz::Suggestion> found;
    int ignored = 0;
    int prop(const char* n, int def) const { return (int) state.state.getProperty(n, def); }
    void setProp(const char* n, int v) { state.state.setProperty(n, v, nullptr); }
    void rescan() { ignored = 0; found.clear(); resetRequest = true; }
    void write(int b, const char* n, float v) {
        auto* p = state.getParameter(pid(b, n));
        p->beginChangeGesture(); p->setValueNotifyingHost(p->convertTo0to1(v)); p->endChangeGesture();
    }
    // usa solo bandas libres; recuerda cual creo para poder revertir
    void apply(const pz::Suggestion& s, bool gradual) {
        const auto key = "ai" + juce::String(s.kind);
        int b = state.state.getProperty(key, -1);
        const bool fresh = b < 0;
        if (fresh) { for (b = pz::kBands - 1; b >= 0 && params(b).on; --b) {} if (b < 0) return; }
        const float amount = (float) prop("intensity", 60) / 100.0f;
        const float goal = (float) (s.band.dynamic ? s.band.range : s.band.gain) * amount;
        const char* target = s.band.dynamic ? "range" : "gain";
        const float old = fresh ? 0.0f : state.getRawParameterValue(pid(b, target))->load();
        if (fresh) {
            write(b, "type", 0); write(b, "route", 0); write(b, "gain", 0); write(b, "dyn", s.band.dynamic);
            write(b, "thr", (float) s.band.threshold); write(b, "atk", (float) s.band.attackMs); write(b, "rel", (float) s.band.releaseMs);
            state.state.setProperty(key, b, nullptr);
        }
        write(b, "freq", (float) s.band.freq); write(b, "q", (float) s.band.q);
        write(b, target, gradual ? old + 0.25f * (goal - old) : goal);
        write(b, "on", 1);
    }
    void revert() {
        for (int k = 0; k < 8; ++k) {
            const auto key = "ai" + juce::String(k);
            const int b = state.state.getProperty(key, -1);
            if (b >= 0) { write(b, "on", 0); state.state.removeProperty(key, nullptr); }
        }
        setProp("mode", 0);
    }
    void compare() {   // enciende/apaga las bandas creadas por el asistente
        for (int k = 0; k < 8; ++k) {
            const int b = state.state.getProperty("ai" + juce::String(k), -1);
            if (b >= 0) write(b, "on", params(b).on ? 0.0f : 1.0f);
        }
    }
    pz::BandParams params(int b) const {
        auto v = [&](int i) { return raw[b][i]->load(); };
        pz::BandParams p;
        p.on = v(0) > 0.5f; p.dynamic = v(1) > 0.5f; p.rms = v(2) > 0.5f;
        p.type = (int) v(3); p.slope = (int) v(4); p.route = (int) v(5);
        p.freq = v(6); p.gain = v(7); p.q = v(8); p.threshold = v(9);
        p.range = v(10); p.knee = v(11); p.attackMs = v(12); p.releaseMs = v(13);
        return p;
    }
    void prepareToPlay(double fs, int) override {
        engine.prepare(fs); level.reset(fs, 0.02); resetRequest = true;
        level.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(out->load()));
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto o = l.getMainOutputChannelSet();
        return o == l.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override {
        juce::ScopedNoDenormals noDenormals;
        auto io = getBusBuffer(buffer, true, 0);
        const int n = buffer.getNumSamples();
        juce::AudioBuffer<float> sc;
        if (getBus(true, 1) != nullptr && getBus(true, 1)->isEnabled()) sc = getBusBuffer(buffer, true, 1);
        {   // captura ANTES del EQ: el analisis no se realimenta de sus propias correcciones
            const auto w = capture.write(juce::jmin(n, capture.getFreeSpace()));
            auto copy = [&](int start, int count, int from) {
                for (int i = 0; i < count; ++i) {
                    mainData[start + i] = io.getSample(0, from + i);
                    sideData[start + i] = sc.getNumChannels() > 0 ? sc.getSample(0, from + i) : 0.0f;
                }
            };
            copy(w.startIndex1, w.blockSize1, 0); copy(w.startIndex2, w.blockSize2, w.blockSize1);
        }
        for (int b = 0; b < pz::kBands; ++b) engine.bands[(size_t) b].set(params(b));
        float* r = io.getNumChannels() > 1 ? io.getWritePointer(1) : nullptr;
        engine.process(io.getWritePointer(0), r, n);
        level.setTargetValue(juce::Decibels::decibelsToGain(out->load()));
        level.applyGain(io, n);
        for (int b = 0; b < pz::kBands; ++b) dyn[b] = engine.bands[(size_t) b].dynamicGain();
        const auto scope = fifo.write(juce::jmin(n, fifo.getFreeSpace()));
        const float* src = io.getReadPointer(0);
        if (scope.blockSize1 > 0) juce::FloatVectorOperations::copy(fifoData + scope.startIndex1, src, scope.blockSize1);
        if (scope.blockSize2 > 0) juce::FloatVectorOperations::copy(fifoData + scope.startIndex2, src + scope.blockSize1, scope.blockSize2);
    }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Paradize AI EQ"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.5; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& d) override {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary(*xml, d);
    }
    void setStateInformation(const void* d, int size) override {
        if (auto xml = getXmlFromBinary(d, size))
            if (xml->hasTagName(state.state.getType())) state.replaceState(juce::ValueTree::fromXml(*xml));
    }
private:
    pz::Engine engine;
    std::atomic<float>* raw[pz::kBands][14] {};
    std::atomic<float>* out = nullptr;
    juce::SmoothedValue<float> level;
    juce::AbstractFifo capture { 65536 };
    float mainData[65536] {}, sideData[65536] {};
    pz::Spectrum inSpec, side;
    std::atomic<bool> resetRequest { true };
    int tick = 0;
    void timerCallback() override {
        if (resetRequest.exchange(false)) {
            const double fs = getSampleRate() > 0 ? getSampleRate() : 48000.0;
            inSpec.reset(fs); side.reset(fs); capture.read(capture.getNumReady()); return;
        }
        {
            const auto s = capture.read(capture.getNumReady());
            auto feed = [&](int start, int count) {
                for (int i = start; i < start + count; ++i) { inSpec.push(mainData[i]); side.push(sideData[i]); }
            };
            feed(s.startIndex1, s.blockSize1); feed(s.startIndex2, s.blockSize2);
        }
        if (++tick % 40 != 0) return;   // cada 2 s
        found = pz::analyse(inSpec, prop("profile", 1));
        for (auto& m : pz::masking(inSpec, side)) found.insert(found.begin(), m);
        if (prop("mode", 0) == 2)
            for (auto& s : found) if ((ignored & (1 << s.kind)) == 0) apply(s, true);
    }
};

#include "Editor.h"
juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
