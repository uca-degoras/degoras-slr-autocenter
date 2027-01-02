// bench_timing.hpp - Medición del coste por fotograma (solo cuenta lo que envuelve `solve`).
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <numeric>
#include <ostream>
#include <vector>

namespace bench {

using Clock = std::chrono::steady_clock;

// Una medida: un solve de una imagen en una ronda.
struct Sample {
    std::size_t image_index;
    std::size_t round;
    double ms;
    bool ok;   // el solve resolvió la imagen
};

struct Stats {
    std::size_t count = 0;      // medidas usadas en las estadísticas
    std::size_t failures = 0;   // solves que no resolvieron (sobre todas las medidas)
    double mean_ms = 0.0;       // coste por fotograma
    double median_ms = 0.0;
    double min_ms = 0.0;
    double max_ms = 0.0;
    double stddev_ms = 0.0;
    double fps = 0.0;           // 1000 / mean_ms
};

// Ejecuta `solve(item)` sobre cada elemento, `warmup_rounds` rondas descartadas y `rounds` rondas medidas.
// `solve` debe devolver algo convertible a bool (true = resuelto).
// Todo lo que no sea la llamada (cargar imágenes, crear el índice...) debe hacerse ANTES, fuera de esta función.
template <typename Item, typename Solve>
std::vector<Sample> measure(const std::vector<Item>& items, Solve&& solve,
                            std::size_t warmup_rounds, std::size_t rounds) {
    std::vector<Sample> samples;
    samples.reserve(items.size() * rounds);
    for (std::size_t r = 0; r < warmup_rounds + rounds; ++r) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto t0 = Clock::now();
            const bool ok = static_cast<bool>(solve(items[i]));
            const auto t1 = Clock::now();
            if (r >= warmup_rounds) {
                samples.push_back({i, r - warmup_rounds,
                                   std::chrono::duration<double, std::milli>(t1 - t0).count(), ok});
            }
        }
    }
    return samples;
}

// Estadísticas. Con only_ok = true los solves fallidos no entran en la media (sí se cuentan en `failures`).
inline Stats summarize(const std::vector<Sample>& samples, bool only_ok = true) {
    Stats s;
    std::vector<double> v;
    v.reserve(samples.size());
    for (const auto& x : samples) {
        if (!x.ok) ++s.failures;
        if (!only_ok || x.ok) v.push_back(x.ms);
    }
    s.count = v.size();
    if (v.empty()) return s;

    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    s.min_ms = v.front();
    s.max_ms = v.back();
    s.mean_ms = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(n);
    s.median_ms = (n % 2 == 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);

    double acc = 0.0;
    for (double x : v) acc += (x - s.mean_ms) * (x - s.mean_ms);
    s.stddev_ms = n > 1 ? std::sqrt(acc / static_cast<double>(n - 1)) : 0.0;
    s.fps = s.mean_ms > 0.0 ? 1000.0 / s.mean_ms : 0.0;
    return s;
}

inline void print_report(std::ostream& os, const char* label, const Stats& s) {
    os << std::fixed << std::setprecision(3)
       << "== " << label << " ==\n"
       << "medidas usadas        : " << s.count << "\n"
       << "solves fallidos       : " << s.failures << "\n"
       << "coste por fotograma   : " << s.mean_ms << " ms (media)\n"
       << "mediana               : " << s.median_ms << " ms\n"
       << "min - max             : " << s.min_ms << " - " << s.max_ms << " ms\n"
       << "desviacion tipica     : " << s.stddev_ms << " ms\n"
       << "fotogramas por segundo: " << std::setprecision(1) << s.fps << "\n";
}

}  // namespace bench
