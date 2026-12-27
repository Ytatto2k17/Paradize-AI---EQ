// Interfaz: curva interactiva, analizador FFT y controles de la banda elegida.
#pragma once

namespace ui {
const juce::Colour bg { 0xff070b1a }, panel { 0xff0e1730 }, blue { 0xff22d3ff }, violet { 0xff9b5cff }, text { 0xffdbe9ff };

struct Neon : juce::LookAndFeel_V4 {
    Neon() {
        setColour(juce::Slider::textBoxTextColourId, text);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::ComboBox::backgroundColourId, panel);
        setColour(juce::PopupMenu::backgroundColourId, panel);
    }
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override {
        auto r = juce::Rectangle<int>(x, y, w, h).toFloat().reduced(5);
        const float rad = juce::jmin(r.getWidth(), r.getHeight()) * 0.5f, ang = a0 + pos * (a1 - a0);
        const auto c = r.getCentre();
        juce::Path arc; arc.addCentredArc(c.x, c.y, rad, rad, 0, a0, ang, true);
        g.setColour(blue.withAlpha(0.25f)); g.strokePath(arc, juce::PathStrokeType(7));
        g.setColour(blue); g.strokePath(arc, juce::PathStrokeType(2.5f));
        const float k = rad - 7;
        g.setGradientFill({ juce::Colour(0xffaab6c8), c.x - k, c.y - k, juce::Colour(0xff1b2336), c.x + k, c.y + k, false });
        g.fillEllipse(c.x - k, c.y - k, 2 * k, 2 * k);
        g.setColour(juce::Colours::white);
        g.drawLine({ c.getPointOnCircumference(k * 0.4f, ang), c.getPointOnCircumference(k * 0.9f, ang) }, 2.5f);
    }
};

class Graph : public juce::Component, private juce::Timer {
public:
    std::function<void(int)> onSelect;
    int selected = 0;
    explicit Graph(Processor& pr) : proc(pr) { startTimerHz(30); spectrum.fill(-90.0f); }

    void paint(juce::Graphics& g) override {
        g.fillAll(bg);
        const float w = (float) getWidth(), h = (float) getHeight();
        g.setFont(juce::FontOptions(12));
        for (float f : { 20.f, 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f, 20000.f }) {
            g.setColour(panel.brighter(0.3f)); g.drawVerticalLine((int) xOf(f), 0, h);
            g.setColour(text.withAlpha(0.6f));
            g.drawText(f < 1000 ? juce::String((int) f) : juce::String((int) f / 1000) + "k", (int) xOf(f) + 3, (int) h - 16, 36, 14, juce::Justification::left);
        }
        for (int db = -18; db <= 18; db += 6) {
            g.setColour(panel.brighter(db == 0 ? 0.9f : 0.3f)); g.drawHorizontalLine((int) yOf((float) db), 0, w);
            g.setColour(text.withAlpha(0.6f)); g.drawText(juce::String(db), 3, (int) yOf((float) db) - 14, 30, 14, juce::Justification::left);
        }
        const double fs = rate();
        juce::Path spec; spec.startNewSubPath(0, h);
        for (int x = 0; x <= getWidth(); x += 2) {
            const int bin = juce::jlimit(1, size / 2 - 1, (int) (freqAt((float) x) * size / fs));
            spec.lineTo((float) x, juce::jmap(juce::jlimit(-90.f, 0.f, spectrum[(size_t) bin]), -90.f, 0.f, h, h * 0.2f));
        }
        spec.lineTo(w, h); spec.closeSubPath();
        g.setGradientFill({ violet.withAlpha(0.55f), 0, h * 0.3f, blue.withAlpha(0.05f), 0, h, false });
        g.fillPath(spec);

        for (auto& s : proc.found) {   // regiones senaladas por el asistente
            const float x0 = xOf((float) s.band.freq / 1.26f), x1 = xOf((float) s.band.freq * 1.26f);
            g.setColour(juce::Colour(0xffff7a3d).withAlpha(0.16f)); g.fillRect(x0, 0.0f, x1 - x0, h);
        }
        juce::Path curve;
        for (int x = 0; x <= getWidth(); x += 2) {
            double db = 0;
            for (int b = 0; b < pz::kBands; ++b) {
                const auto p = proc.params(b);
                if (p.on) db += 20 * std::log10(std::abs(pz::response(p, juce::jmin((double) freqAt((float) x), 0.49 * fs), fs, proc.dyn[b].load())) + 1e-9);
            }
            const float y = yOf((float) juce::jlimit(-30.0, 30.0, db));
            if (x == 0) curve.startNewSubPath(0, y); else curve.lineTo((float) x, y);
        }
        g.setColour(blue.withAlpha(0.25f)); g.strokePath(curve, juce::PathStrokeType(8));
        g.setColour(blue); g.strokePath(curve, juce::PathStrokeType(2));

        for (int b = 0; b < pz::kBands; ++b) {
            const auto p = proc.params(b);
            if (! p.on) continue;
            const auto pt = node(p);
            g.setColour(b == selected ? juce::Colours::white : violet);
            g.drawEllipse(pt.x - 9, pt.y - 9, 18, 18, 2); g.fillEllipse(pt.x - 4, pt.y - 4, 8, 8);
            g.drawText(juce::String(b + 1), (int) pt.x - 12, (int) pt.y - 26, 24, 14, juce::Justification::centred);
        }
        g.setColour(text.withAlpha(0.5f));
        g.drawText(juce::String::fromUTF8("Doble clic: nueva banda. Clic derecho: quitar. Rueda: Q."), getLocalBounds().reduced(8), juce::Justification::topRight);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        const int b = hit(e.position);
        if (b < 0) return;
        if (e.mods.isPopupMenu()) { set(b, "on", 0); return; }
        select(b); dragging = b; gesture(true);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragging < 0) return;
        write(dragging, "freq", freqAt(e.position.x));
        write(dragging, "gain", juce::jlimit(-18.f, 18.f, dbAt(e.position.y)));
    }
    void mouseUp(const juce::MouseEvent&) override { if (dragging >= 0) gesture(false); dragging = -1; }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (hit(e.position) >= 0) return;
        for (int b = 0; b < pz::kBands; ++b)
            if (! proc.params(b).on) {
                set(b, "freq", freqAt(e.position.x)); set(b, "gain", juce::jlimit(-18.f, 18.f, dbAt(e.position.y)));
                set(b, "on", 1); select(b); return;
            }
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& d) override {
        const int b = hit(e.position);
        if (b >= 0) set(b, "q", (float) proc.params(b).q * std::pow(2.0f, d.deltaY));
    }
private:
    static constexpr int size = 4096;
    Processor& proc;
    int dragging = -1;
    juce::dsp::FFT fft { 12 };
    juce::dsp::WindowingFunction<float> window { (size_t) size, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, size> history {};
    std::array<float, size * 2> work {};
    std::array<float, size / 2> spectrum {};

    double rate() const { return proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0; }
    float xOf(float f) const { return std::log(f / 20.f) / std::log(1000.f) * (float) getWidth(); }
    float freqAt(float x) const { return 20.f * std::pow(1000.f, x / (float) getWidth()); }
    float yOf(float db) const { return (float) getHeight() * (0.5f - db / 40.f); }
    float dbAt(float y) const { return (0.5f - y / (float) getHeight()) * 40.f; }
    juce::Point<float> node(const pz::BandParams& p) const { return { xOf((float) p.freq), yOf((float) p.gain) }; }
    int hit(juce::Point<float> at) const {
        for (int b = 0; b < pz::kBands; ++b)
            if (proc.params(b).on && node(proc.params(b)).getDistanceFrom(at) < 12) return b;
        return -1;
    }
    void write(int b, const char* n, float v) { auto* p = proc.state.getParameter(pid(b, n)); p->setValueNotifyingHost(p->convertTo0to1(v)); }
    void set(int b, const char* n, float v) {
        auto* p = proc.state.getParameter(pid(b, n)); p->beginChangeGesture(); write(b, n, v); p->endChangeGesture();
    }
    void gesture(bool begin) {
        for (auto* n : { "freq", "gain" }) {
            auto* p = proc.state.getParameter(pid(dragging, n));
            if (begin) p->beginChangeGesture(); else p->endChangeGesture();
        }
    }
    void select(int b) { selected = b; if (onSelect) onSelect(b); }
    void timerCallback() override {
        const int ready = proc.fifo.getNumReady();
        if (ready > 0) {
            const auto s = proc.fifo.read(ready);
            auto push = [this](int start, int n) {
                n = juce::jmin(n, size);
                std::copy(history.begin() + n, history.end(), history.begin());
                std::copy(proc.fifoData + start, proc.fifoData + start + n, history.end() - n);
            };
            if (s.blockSize1 > 0) push(s.startIndex1, s.blockSize1);
            if (s.blockSize2 > 0) push(s.startIndex2, s.blockSize2);
        } else history.fill(0);
        work.fill(0); std::copy(history.begin(), history.end(), work.begin());
        window.multiplyWithWindowingTable(work.data(), (size_t) size);
        fft.performFrequencyOnlyForwardTransform(work.data());
        for (size_t i = 0; i < spectrum.size(); ++i)
            spectrum[i] = juce::jmax(spectrum[i] - 1.5f, juce::Decibels::gainToDecibels(work[i] * 4.0f / size, -90.0f));
        repaint();
    }
};
}

struct Assistant : juce::Component, private juce::Timer {
    Processor& proc;
    juce::ComboBox mode, profile;
    juce::Slider intensity { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::TextButton accept[5], ignore[5], rescan { "RESCAN MIX" }, ab { "A/B" }, undo { "REVERTIR" };
    std::vector<pz::Suggestion> shown;
    explicit Assistant(Processor& p) : proc(p) {
        mode.addItemList({ "AI Analyze", "AI Assist", "AI Auto EQ" }, 1);
        profile.addItemList({ "General", "Voz", "Bajo", juce::String::fromUTF8("Batería") }, 1);
        mode.setSelectedId(proc.prop("mode", 0) + 1); profile.setSelectedId(proc.prop("profile", 1) + 1);
        mode.onChange = [this] { proc.setProp("mode", mode.getSelectedId() - 1); };
        profile.onChange = [this] { proc.setProp("profile", profile.getSelectedId() - 1); };
        intensity.setRange(0, 100, 1); intensity.setValue(proc.prop("intensity", 60));
        intensity.setTextValueSuffix(" %"); intensity.onValueChange = [this] { proc.setProp("intensity", (int) intensity.getValue()); };
        rescan.onClick = [this] { proc.rescan(); };
        ab.onClick = [this] { proc.compare(); };
        undo.onClick = [this] { proc.revert(); mode.setSelectedId(1, juce::dontSendNotification); };
        for (auto* c : std::initializer_list<juce::Component*> { &mode, &profile, &intensity, &rescan, &ab, &undo }) addAndMakeVisible(c);
        for (int i = 0; i < 5; ++i) {
            accept[i].setButtonText("APLICAR"); ignore[i].setButtonText("IGNORAR");
            addChildComponent(accept[i]); addChildComponent(ignore[i]);
            accept[i].onClick = [this, i] { if (i < (int) shown.size()) proc.apply(shown[(size_t) i], false); };
            ignore[i].onClick = [this, i] { if (i < (int) shown.size()) proc.ignored |= 1 << shown[(size_t) i].kind; };
        }
        startTimerHz(4);
    }
    void timerCallback() override {
        shown.clear();
        for (auto& s : proc.found) if ((proc.ignored & (1 << s.kind)) == 0 && shown.size() < 5) shown.push_back(s);
        for (int i = 0; i < 5; ++i) {
            const bool v = i < (int) shown.size() && proc.prop("mode", 0) == 1;
            accept[i].setVisible(v); ignore[i].setVisible(v);
        }
        repaint();
    }
    void resized() override {
        auto r = getLocalBounds().reduced(8); r.removeFromTop(22);
        mode.setBounds(r.removeFromTop(26)); r.removeFromTop(4);
        profile.setBounds(r.removeFromTop(26)); intensity.setBounds(r.removeFromTop(26));
        auto bottom = r.removeFromBottom(28); const int w = bottom.getWidth() / 3;
        rescan.setBounds(bottom.removeFromLeft(w)); ab.setBounds(bottom.removeFromLeft(w)); undo.setBounds(bottom);
        const int h = r.getHeight() / 5;
        for (int i = 0; i < 5; ++i) {
            auto row = r.removeFromTop(h).removeFromBottom(22);
            accept[i].setBounds(row.removeFromLeft(row.getWidth() / 2).reduced(2, 0)); ignore[i].setBounds(row.reduced(2, 0));
        }
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(ui::bg);
        g.setColour(ui::blue); g.setFont(juce::FontOptions(15, juce::Font::bold));
        g.drawText("AI MIX ASSISTANT", 8, 6, getWidth() - 16, 20, juce::Justification::left);
        auto r = getLocalBounds().reduced(8); r.removeFromTop(104); r.removeFromBottom(28);
        const int h = r.getHeight() / 5;
        g.setFont(juce::FontOptions(12)); g.setColour(ui::text);
        if (shown.empty()) g.drawFittedText(juce::String::fromUTF8("Reproduce audio unos segundos. Para buscar conflictos, envía la pista prioritaria al sidechain."), r.removeFromTop(h * 2), juce::Justification::centred, 5);
        for (auto& s : shown) {
            const auto v = s.band.dynamic ? s.band.range : s.band.gain;
            g.drawFittedText(juce::String(s.text) + "\n" + juce::String((int) s.band.freq) + " Hz, " + juce::String(v, 1) + " dB, Q "
                + juce::String(s.band.q, 1) + (s.band.dynamic ? juce::String::fromUTF8(" (dinámica)") : juce::String())
                + "\nEvidencia: " + juce::String(s.strength, 1) + " dB", r.removeFromTop(h).withTrimmedBottom(22), juce::Justification::centredLeft, 3);
        }
    }
};

class Editor : public juce::AudioProcessorEditor {
public:
    explicit Editor(Processor& pr) : AudioProcessorEditor(pr), proc(pr), graph(pr), assistant(pr) {
        setLookAndFeel(&look);
        addAndMakeVisible(graph);
        addAndMakeVisible(assistant);
        const char* labels[] = { "Freq", "Gain", "Q", "Threshold", "Range", "Knee", "Attack", "Release", "Salida" };
        for (int i = 0; i < 9; ++i) {
            auto& k = knobs[(size_t) i];
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 72, 18);
            addAndMakeVisible(k);
            names[(size_t) i].setText(labels[i], juce::dontSendNotification);
            names[(size_t) i].setJustificationType(juce::Justification::centred);
            addAndMakeVisible(names[(size_t) i]);
        }
        for (int i = 0; i < 3; ++i) {
            auto* c = dynamic_cast<juce::AudioParameterChoice*>(proc.state.getParameter(pid(0, choiceIds[i])));
            combos[(size_t) i].addItemList(c->choices, 1); addAndMakeVisible(combos[(size_t) i]);
        }
        toggles[0].setButtonText("Activa"); toggles[1].setButtonText(juce::String::fromUTF8("Dinámica")); toggles[2].setButtonText("RMS");
        for (auto& t : toggles) addAndMakeVisible(t);
        graph.onSelect = [this](int b) { bind(b); };
        bind(0);
        setResizable(true, true); setResizeLimits(900, 550, 1500, 900);
        setSize((int) proc.state.state.getProperty("w", 1200), (int) proc.state.state.getProperty("h", 720));
    }
    ~Editor() override { setLookAndFeel(nullptr); }
    void paint(juce::Graphics& g) override {
        g.fillAll(ui::panel);
        g.setFont(juce::FontOptions(24, juce::Font::bold));
        g.setColour(ui::blue);
        g.drawText("PARADIZE AI EQ v1.0", 16, 0, 400, 46, juce::Justification::centredLeft);
        g.setColour(ui::violet);
        g.drawText("Banda " + juce::String(graph.selected + 1), getWidth() - 180, 0, 164, 46, juce::Justification::centredRight);
    }
    void resized() override {
        auto r = getLocalBounds().reduced(10);
        r.removeFromTop(40);
        auto bottom = r.removeFromBottom(150);
        assistant.setBounds(r.removeFromRight(280));
        graph.setBounds(r);
        proc.setProp("w", getWidth()); proc.setProp("h", getHeight());
        auto row = bottom.removeFromTop(34).reduced(0, 4);
        for (auto& t : toggles) t.setBounds(row.removeFromLeft(110));
        for (auto& c : combos) c.setBounds(row.removeFromLeft(150).reduced(4, 0));
        const int w = bottom.getWidth() / 9;
        for (size_t i = 0; i < knobs.size(); ++i) {
            auto cell = bottom.removeFromLeft(w);
            names[i].setBounds(cell.removeFromTop(18)); knobs[i].setBounds(cell);
        }
    }
private:
    void bind(int b) {
        const char* ids[] = { "freq", "gain", "q", "thr", "range", "knee", "atk", "rel" };
        const char* flags[] = { "on", "dyn", "rms" };
        sa.clear(); ca.clear(); ba.clear();
        for (int i = 0; i < 9; ++i)
            sa.push_back(std::make_unique<APVTS::SliderAttachment>(proc.state, i < 8 ? pid(b, ids[i]) : juce::String("output"), knobs[(size_t) i]));
        for (int i = 0; i < 3; ++i) {
            ca.push_back(std::make_unique<APVTS::ComboBoxAttachment>(proc.state, pid(b, choiceIds[i]), combos[(size_t) i]));
            ba.push_back(std::make_unique<APVTS::ButtonAttachment>(proc.state, pid(b, flags[i]), toggles[(size_t) i]));
        }
        for (auto& k : knobs) k.setNumDecimalPlacesToDisplay(2);
        repaint();
    }
    static constexpr const char* choiceIds[3] = { "type", "slope", "route" };
    Processor& proc;
    ui::Neon look;
    ui::Graph graph;
    Assistant assistant;
    std::array<juce::Slider, 9> knobs;
    std::array<juce::Label, 9> names;
    std::array<juce::ComboBox, 3> combos;
    std::array<juce::ToggleButton, 3> toggles;
    std::vector<std::unique_ptr<APVTS::SliderAttachment>> sa;
    std::vector<std::unique_ptr<APVTS::ComboBoxAttachment>> ca;
    std::vector<std::unique_ptr<APVTS::ButtonAttachment>> ba;
};
