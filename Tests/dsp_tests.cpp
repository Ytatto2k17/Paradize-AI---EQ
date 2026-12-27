#include "../Source/Analyzer.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
using namespace pz;
static int fails = 0;
static void check(bool ok, const char* n, double v = 0) { std::printf("%s %s (%.1f)\n", ok ? "OK   " : "FALLO", n, v); fails += !ok; }
static double noise() { return std::rand() / (double) RAND_MAX * 2 - 1; }
static float pink() {
    static double a, b, c; const double w = noise();
    a = 0.99765 * a + w * 0.099046; b = 0.963 * b + w * 0.2965164; c = 0.57 * c + w * 1.0526913;
    return (float) (0.05 * (a + b + c + w * 0.1848));
}
static const Suggestion* find(const std::vector<Suggestion>& v, int k) { for (auto& s : v) if (s.kind == k) return &s; return nullptr; }
static Spectrum run(const BandParams* eq, double toneHz = 0, double fs = 48000) {
    Spectrum s; s.reset(fs); auto e = std::make_unique<Engine>(); e->prepare(fs); if (eq) e->bands[0].set(*eq);
    for (int i = 0; i < (int) fs * 6; ++i) {
        float x = pink(); if (toneHz > 0) x += (float) (0.08 * std::sin(2 * kPi * toneHz * i / fs));
        e->process(&x, nullptr, 1); s.push(x);
    }
    return s;
}
int main() {
    for (double fs : { 44100.0, 96000.0 }) { auto r = analyse(run(nullptr, 0, fs), Vocal); check(r.empty(), "ruido rosa sin falsos avisos", (double) r.size()); }
    BandParams mud = bell(300, 10, 1); auto sm = run(&mud); auto r = analyse(sm, Vocal);
    const auto* x = find(r, 1); check(x && x->band.gain < 0, "detecta acumulacion a 300 Hz", x ? x->band.gain : 0);
    r = analyse(run(nullptr, 2000), General);
    x = find(r, 6); check(x && std::abs(x->band.freq - 2000) < 25, "detecta resonancia a 2 kHz", x ? x->band.freq : 0);
    BandParams lowOnly; lowOnly.on = true; lowOnly.type = HighCut; lowOnly.slope = 3; lowOnly.freq = 250;
    BandParams highOnly = lowOnly; highOnly.type = LowCut; highOnly.freq = 3000;
    BandParams mid = bell(1000, 15, 2);
    auto m1 = run(&mid), m2 = run(&mid), lo = run(&lowOnly), hi = run(&highOnly);
    auto c = masking(m1, m2); check(!c.empty() && c[0].band.freq > 750 && c[0].band.freq < 1350, "detecta conflicto en medios", c.empty() ? 0 : c[0].band.freq);
    check(masking(lo, hi).empty(), "pistas separadas sin conflicto");
    Spectrum z; z.reset(48000); for (int i = 0; i < 300000; ++i) z.push(0); check(analyse(z, Vocal).empty(), "silencio sin avisos");
    std::printf("%d fallos\n", fails); return fails != 0;
}
