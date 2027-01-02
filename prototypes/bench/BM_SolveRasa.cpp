/** @file BM_SolveRasa.cpp
 *  @brief Mide SOLO el tiempo de solver::solve() sobre el primer fotograma de cada objetivo RASA-8, a ciegas.
 *         Fuera de la medición: abrir el solver (base D80 + índice) y leer el PNG.
 *         Uso: BM_SolveRasa [rondas]   (por defecto 20; 2 rondas de calentamiento descartadas)
 *         Salida: estadísticas por objetivo y globales.
 */

// C++ INCLUDES
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "io/png_io.h"
#include "solve/solver.h"

#include "bench_timing.hpp"

using namespace dpot;
namespace fs = std::filesystem;

namespace
{

#define BM_CHECK(x)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::fprintf(stderr, "BM_CHECK fallido: %s (%s:%d)\n", #x, __FILE__, __LINE__);                            \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

bool dataPresent(const std::string& path, const char* what)
{
    if (fs::exists(path))
        return true;
    std::fprintf(stderr, "Falta %s: %s\n", what, path.c_str());
    return false;
}

std::string firstPng(const fs::path& dir)
{
    std::vector<std::string> pngs;
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (e.path().extension() == ".PNG" || e.path().extension() == ".png")
            pngs.push_back(e.path().string());
    std::sort(pngs.begin(), pngs.end());
    return pngs.empty() ? "" : pngs.front();
}

} // namespace

int main(int argc, char** argv)
{
    const std::size_t warmupRounds = 2;
    const std::size_t rounds = argc > 1 ? static_cast<std::size_t>(std::stoul(argv[1])) : 20;

    const std::string data = DPOT_DATA_DIR;
    const fs::path images = fs::path(data) / "images" / "RASA-8_ASI2600MMPRO";
    const std::string d80 = data + "/databases/d80";
    if (!dataPresent(images.string(), "las imagenes RASA") || !dataPresent(d80 + "/d80_0101.1476", "la base D80"))
        return 77;   // como los IT_*: sin datos, se da por omitido

    // --- FUERA de la medición: abrir el solver (carga la base de datos y el índice) ---
    solve::SolverConfig config;
    config.databaseDir = d80;
    config.indexFile = data + "/index/d80.idx";
    std::unique_ptr<solve::Solver> solver;
    std::string message;
    BM_CHECK(solve::Solver::open(config, solver, &message) == solve::Status::OK);

    solve::SolveRequest request;          // sin posición ni radio: a ciegas
    request.fovHeightDeg = 2.25;

    std::vector<bench::Sample> all;       // medidas de pared de todos los objetivos
    std::vector<double> libMs;            // metrics.totalMs de la librería, para comparar

    for (const char* folder : {"ALTAIR", "FK51481", "MATAR", "POLARIS"})
    {
        // --- FUERA de la medición: leer el PNG ---
        const std::string png = firstPng(images / folder);
        BM_CHECK(!png.empty());
        common::Frame frame;
        BM_CHECK(io::loadFrame(png, frame));

        std::vector<bench::Sample> own;   // medidas de este objetivo
        for (std::size_t r = 0; r < warmupRounds + rounds; ++r)
        {
            // --- DENTRO de la medición: solo la llamada al solve ---
            const auto t0 = bench::Clock::now();
            const solve::SolveResult res = solver->solve(frame, request);
            const auto t1 = bench::Clock::now();

            if (r < warmupRounds)
                continue;                 // calentamiento: no se guarda
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            const bool ok = res.status == solve::Status::OK;
            own.push_back({0, r - warmupRounds, ms, ok});
            all.push_back({all.size(), r - warmupRounds, ms, ok});
            libMs.push_back(res.metrics.totalMs);
        }
        bench::print_report(std::cout, folder, bench::summarize(own));
    }

    bench::print_report(std::cout, "TOTAL (coste por fotograma)", bench::summarize(all));

    // Comparación con la medida de la propia librería (metrics.totalMs).
    double libMean = 0.0;
    for (double v : libMs)
        libMean += v;
    libMean = libMs.empty() ? 0.0 : libMean / static_cast<double>(libMs.size());
    std::printf("metrics.totalMs de la libreria (media): %.3f ms\n", libMean);

    return bench::summarize(all).failures == 0 ? 0 : 1;
}
