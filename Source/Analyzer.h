// Análisis por reglas sobre el espectro promedio. No es un modelo entrenado.
#pragma once
#include "EQEngine.h"
#include <string>
#include <vector>

namespace pz {
enum Profile { General, Vocal, Bass, Drums };

class Spectrum {
public:
    static constexpr int N = 4096;
    double fs = 48000;
    int frames = 0;
    void reset(double rate) { fs = rate; frames = fill = 0; power.assign(N / 2, 0.0); buf.assign(N, 0.0f); }
    void push(float x) {
        buf[(size_t) fill++] = x;
        if (fill < N) return;
        analyse();
        std::copy(buf.begin() + N / 2, buf.end(), buf.begin()); fill = N / 2;
    }
    // energía (dB, aprox. dBFS RMS) entre lo y hi
    double level(double lo, double hi) const {
        const double a = std::max(1.0, lo * N / fs), b = std::min(N / 2 - 1.0, hi * N / fs);
        double sum = 0;
        for (int i = (int) a; i <= (int) b; ++i) sum += power[(size_t) i] * std::max(0.0, std::min(b, i + 0.5) - std::max(a, i - 0.5));
        return 10 * std::log10(sum + 1e-14);
    }
    double bin(int i) const { return power[(size_t) i]; }
private:
    std::vector<double> power = std::vector<double>(N / 2, 0.0);
    std::vector<float> buf = std::vector<float>(N, 0.0f);
    int fill = 0;
    void analyse() {
        double rms = 0; for (float v : buf) rms += (double) v * v;
        if (rms / N < 1e-6) return;                       // ignora silencios (< -60 dBFS)
        std::vector<std::complex<double>> a(N);
        for (int i = 0; i < N; ++i) a[(size_t) i] = buf[(size_t) i] * (0.5 - 0.5 * std::cos(2 * kPi * i / N));
        for (int i = 1, j = 0; i < N; ++i) {
            int bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;
            if (i < j) std::swap(a[(size_t) i], a[(size_t) j]);
        }
        for (int len = 2; len <= N; len <<= 1) {
            const std::complex<double> w = std::polar(1.0, -2 * kPi / len);
            for (int i = 0; i < N; i += len) {
                std::complex<double> u = 1.0;
                for (int k = 0; k < len / 2; ++k, u *= w) {
                    const auto x = a[(size_t) (i + k)], y = a[(size_t) (i + k + len / 2)] * u;
                    a[(size_t) (i + k)] = x + y; a[(size_t) (i + k + len / 2)] = x - y;
                }
            }
        }
        const double k = std::max(1.0 / ++frames, 0.03), norm = 1.0 / (0.09375 * N * (double) N); // 2/(N * suma w^2)
        for (int i = 0; i < N / 2; ++i) power[(size_t) i] += k * (std::norm(a[(size_t) i]) * norm * 0.5 - power[(size_t) i]);
    }
};

struct Suggestion { int kind; std::string text; BandParams band; double strength; };

inline BandParams bell(double f, double gain, double q) { BandParams b; b.on = true; b.freq = f; b.gain = gain; b.q = q; return b; }

inline std::vector<Suggestion> analyse(const Spectrum& s, int profile) {
    std::vector<Suggestion> out;
    if (s.frames < 40) return out;
    // 1) inclinación propia de la señal en tercios de octava (ruido rosa = plano)
    std::vector<double> f, y;
    for (double c = 80; c <= 10500; c *= std::pow(2.0, 1.0 / 3)) { f.push_back(c); y.push_back(s.level(c / 1.122, c * 1.122)); }
    double sx = 0, sy = 0, sxx = 0, sxy = 0; const double n = (double) f.size();
    for (size_t i = 0; i < f.size(); ++i) { const double x = std::log2(f[i]); sx += x; sy += y[i]; sxx += x * x; sxy += x * y[i]; }
    const double m = (n * sxy - sx * sy) / (n * sxx - sx * sx), c0 = (sy - m * sx) / n;
    auto excess = [&](double lo, double hi) {
        double sum = 0; int cnt = 0;
        for (size_t i = 0; i < f.size(); ++i) if (f[i] >= lo && f[i] <= hi) { sum += y[i] - m * std::log2(f[i]) - c0; ++cnt; }
        return cnt ? sum / cnt : 0.0;
    };
    struct Region { int kind; const char* name; double lo, hi; bool dyn; };
    const Region regions[] = { { 0, "Exceso de graves", 80, 160, false }, { 1, "Acumulacion (barro)", 200, 450, false },
        { 2, "Zona nasal", 700, 1300, false }, { 3, "Dureza", 2500, 4600, true }, { 4, "Posible sibilancia", 5500, 9500, true } };
    for (const auto& r : regions) {
        if ((profile == Bass && (r.kind == 0 || r.kind == 4)) || (profile == Drums && r.kind == 0)) continue;
        const double e = excess(r.lo, r.hi);
        if (e < 3.5) continue;
        BandParams b = bell(std::sqrt(r.lo * r.hi), -std::min(4.0, e * 0.6), 1.2);
        if (r.dyn) { b.dynamic = true; b.range = b.gain; b.gain = 0; b.threshold = std::clamp(s.level(r.lo, r.hi) + 3, -60.0, 0.0); b.attackMs = 3; b.releaseMs = 80; }
        out.push_back({ r.kind, r.name, b, e });
    }
    if (profile == Vocal && excess(2000, 5000) < -4)
        out.push_back({ 5, "Falta de presencia", bell(3200, 2.0, 0.9), -excess(2000, 5000) });
    // 2) resonancia estrecha: pico muy por encima de la mediana de su entorno
    double best = 0, bestF = 0;
    for (int i = (int) (150 * s.N / s.fs); i < (int) (10000 * s.N / s.fs); ++i) {
        if (s.bin(i) < s.bin(i - 1) || s.bin(i) < s.bin(i + 1)) continue;
        const int lo = std::max(1, (int) (i * 0.8)), hi = std::max(i + 6, (int) (i * 1.25));
        std::vector<double> near; for (int j = lo; j <= hi; ++j) near.push_back(s.bin(j));
        std::nth_element(near.begin(), near.begin() + (long) near.size() / 2, near.end());
        const double prom = 10 * std::log10((s.bin(i) + 1e-20) / (near[near.size() / 2] + 1e-20));
        if (prom > best) { best = prom; bestF = i * s.fs / s.N; }
    }
    if (best > 12) out.push_back({ 6, "Resonancia o tono fijo", bell(bestF, -std::min(5.0, best * 0.25), 7), best });
    return out;
}

// s = esta pista; ref = pista prioritaria (sidechain). Se sugiere recortar en ESTA pista.
inline std::vector<Suggestion> masking(const Spectrum& s, const Spectrum& ref) {
    std::vector<Suggestion> out;
    if (s.frames < 40 || ref.frames < 40) return out;
    std::vector<double> f, a, b; double maxA = -200, maxB = -200;
    for (double c = 63; c <= 10000; c *= std::pow(2.0, 1.0 / 3)) {
        f.push_back(c); a.push_back(s.level(c / 1.122, c * 1.122)); b.push_back(ref.level(c / 1.122, c * 1.122));
        maxA = std::max(maxA, a.back()); maxB = std::max(maxB, b.back());
    }
    double best = 0; size_t at = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        const double score = std::min(a[i] - maxA, b[i] - maxB) + 9;   // ambas cerca de su máximo
        if (score > best && a[i] > b[i] - 9) { best = score; at = i; }
    }
    if (best > 0) out.push_back({ 7, "Conflicto con la pista sidechain", bell(f[at], -std::min(3.5, best * 0.4), 1.4), best });
    return out;
}
}
