#include "degoras/astrometry/horizontal_solver.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "catalog/fk5.h"
#include "common/utc_time.h"
#include "io/capture_time.h"
#include "pointing/horizon.h"

#ifndef DPOT_CATALOGS_DIR
#define DPOT_CATALOGS_DIR "."
#endif

#ifndef DPOT_IMAGES_DIR
#define DPOT_IMAGES_DIR "."
#endif

namespace fs = std::filesystem;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;

struct TargetSpec {
    const char* name;
    const char* folder_token;
    int fk5_number;
};

// Estrellas FK5 de las series del 28/10/2026 (contexto §3):
// Polaris = FK5 907, Matar (eta Peg) = FK5 857, Altair (alpha Aql) = FK5 745, FK5 1481 = FK5 1481
constexpr TargetSpec kTargets[] = {
    {"Polaris (alpha UMi)", "polaris", 907},
    {"Matar (eta Peg)",     "matar",   857},
    {"Altair (alpha Aql)",  "altair",  745},
    {"FK5 1481",            "1481",    1481},
};

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

fs::path findSamplePngForTarget(const fs::path& images_root, const std::string& token) {
    const std::string low_token = toLower(token);
    std::vector<fs::path> matches;

    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(images_root, ec)) {
        if (ec || !entry.is_regular_file()) {
            continue;
        }
        const auto ext = toLower(entry.path().extension().string());
        if (ext != ".png") {
            continue;
        }
        const auto full_low = toLower(entry.path().string());
        if (full_low.find(low_token) != std::string::npos) {
            matches.push_back(entry.path());
        }
    }

    if (matches.empty()) {
        return {};
    }
    std::sort(matches.begin(), matches.end());
    // Tomar el fotograma central de la primera serie encontrada para esa estrella
    return matches[matches.size() / 2];
}

double wrapDeltaDeg(double a_deg, double b_deg) {
    double d = std::fmod(a_deg - b_deg + 540.0, 360.0) - 180.0;
    return d;
}

} // namespace

int main() {
    const fs::path catalogs_dir(DPOT_CATALOGS_DIR);
    const fs::path images_dir(DPOT_IMAGES_DIR);

    if (catalogs_dir.empty() || !fs::exists(catalogs_dir)) {
    std::printf("SKIPPED: falta catalogo FK5 en DPOT_CATALOGS_DIR (%s)\n",
                catalogs_dir.string().c_str());
        return 77;
    }

    const bool use_fallback_time = images_dir.empty() || !fs::exists(images_dir);
    if (use_fallback_time) {
        std::printf("INFO: sin DPOT_IMAGES_DIR; usando hora UTC de respaldo (2026-10-28T19:15:00Z)\n");
    }

    std::vector<dpot::catalog::Fk5Star> fk5_stars;
    std::string fk5_error;
    if (!dpot::catalog::readFk5(catalogs_dir.string(), fk5_stars, &fk5_error)) {
        std::printf("SKIPPED: no se pudo cargar el catalogo FK5 (%s)\n", fk5_error.c_str());
        return 77;
    }

    const auto site = dpot::pointing::sfelSite();

    // Tabla EOP IERS para la sesion del 28/10/2026 (contexto §9)
    const degoras::astrometry::EopSample eop_oct28{61341.0, 0.144251, 0.318440, -0.0517904};
    const degoras::astrometry::EopSample eop_oct29{61342.0, 0.142830, 0.318192, -0.0526037};

    degoras::astrometry::HorizontalSolver solver_std(site);
    // Atmósfera estándar (SUPUESTO mientras no exista registro meteorológico de estación)
    solver_std.setWeather(degoras::astrometry::WeatherSample{false, 1013.25, 15.0, 50.0});

    degoras::astrometry::HorizontalSolver solver_no_atm(site);
    // Presión prácticamente nula (~0 hPa) para validar geometría celeste sin refracción (Paso A)
    solver_no_atm.setWeather(degoras::astrometry::WeatherSample{true, 1.0e-6, 15.0, 0.0});

    std::printf("\n=== Comparacion SuperNOVAS 1.8.0 vs dpot::pointing::toHorizon (Sesion 28/10/2026) ===\n");
    std::printf("| Estrella | UTC (frame_times) | Az dpot (deg) | El dpot (deg) | Az SN std (deg) | El SN std (deg) | dAz*cosEl sin atm (\") | dEl sin atm (\") | dEl atm (\") |\n");
    std::printf("|---|---|---|---|---|---|---|---|---|\n");

    int evaluated = 0;
    double total_us = 0.0;
    int bench_iters = 0;

    for (const auto& target : kTargets) {
        const auto* fk5 = dpot::catalog::findFk5(fk5_stars, target.fk5_number);
        if (!fk5) {
            std::fprintf(stderr, "ERROR: no se encontro FK5 %d en el catalogo\n", target.fk5_number);
            return 1;
        }

        const fs::path png_path = findSamplePngForTarget(images_dir, target.folder_token);
        dpot::common::UtcTime utc{};
        if (!png_path.empty()) {
            const auto src = dpot::io::captureTime(png_path.string(), utc);
            if (src == dpot::io::TimeSource::NONE) {
                std::fprintf(stderr, "ERROR: captureTime fallo para %s\n", png_path.string().c_str());
                return 1;
            }
        } else {
            // Si falta una serie concreta en images/, usar instante representativo de la sesion 28/10
            utc = dpot::common::UtcTime{2026, 10, 28, 19, 15, 0.0};
        }

        // 1. Referencia dpot::pointing::toHorizon (aplica movimiento propio lineal + precesion IAU 1976 + GMST)
        const double years = dpot::common::julianYearsSinceJ2000(utc);
        const auto j2000_moved = dpot::catalog::positionAt(*fk5, years);
        const auto dpot_hor = dpot::pointing::toHorizon(j2000_moved, utc, site);
        const double az_dpot_deg = dpot_hor.azimuth * kRadToDeg;
        const double el_dpot_deg = dpot_hor.elevation * kRadToDeg;

        // 2. SuperNOVAS con posicion base J2000.0 (el movimiento propio lo propaga SuperNOVAS)
        const auto cat_star = degoras::astrometry::fromFk5Star(*fk5);

        if (solver_std.prepareFrame(utc, eop_oct28, eop_oct29) != degoras::astrometry::AstroStatus::Ok) {
            std::fprintf(stderr, "ERROR: prepareFrame (std) fallo\n");
            return 1;
        }
        const auto out_std = solver_std.catalogToHorizontal(cat_star);
        if (out_std.status != degoras::astrometry::AstroStatus::Ok) {
            std::fprintf(stderr, "ERROR: catalogToHorizontal (std) fallo: %s\n", out_std.message);
            return 1;
        }

        if (solver_no_atm.prepareFrame(utc, eop_oct28, eop_oct29) != degoras::astrometry::AstroStatus::Ok) {
            std::fprintf(stderr, "ERROR: prepareFrame (no_atm) fallo\n");
            return 1;
        }
        const auto out_no_atm = solver_no_atm.catalogToHorizontal(cat_star);
        if (out_no_atm.status != degoras::astrometry::AstroStatus::Ok) {
            std::fprintf(stderr, "ERROR: catalogToHorizontal (no_atm) fallo: %s\n", out_no_atm.message);
            return 1;
        }

        // Paso A: Diferencias sin atmosfera (nutacion + aberracion + movimiento del polo + UT1-UTC)
        const double cos_el = std::cos(out_no_atm.coords.elevation_deg * kPi / 180.0);
        const double daz_cosel_no_atm_arcsec =
            wrapDeltaDeg(out_no_atm.coords.azimuth_deg, az_dpot_deg) * cos_el * 3600.0;
        const double del_no_atm_arcsec =
            (out_no_atm.coords.elevation_deg - el_dpot_deg) * 3600.0;

        // Paso B: Efecto puro de la refraccion atmosferica (estandar vs sin atmosfera)
        const double del_atm_arcsec =
            (out_std.coords.elevation_deg - out_no_atm.coords.elevation_deg) * 3600.0;

        std::printf("| %s | %s | %.6f | %.6f | %.6f | %.6f | %+.2f | %+.2f | %+.2f |\n",
                    target.name,
                    dpot::common::toIso(utc).c_str(),
                    az_dpot_deg,
                    el_dpot_deg,
                    out_std.coords.azimuth_deg,
                    out_std.coords.elevation_deg,
                    daz_cosel_no_atm_arcsec,
                    del_no_atm_arcsec,
                    del_atm_arcsec);

        // Criterio Paso A: sin atmosfera, la diferencia geometrica (nutacion <=17", aberracion <=20") <= 40"
        if (std::fabs(daz_cosel_no_atm_arcsec) > 40.0 || std::fabs(del_no_atm_arcsec) > 40.0) {
            std::fprintf(stderr, "ERROR: Paso A excede 40\" para %s (dAz*cosEl=%.2f\", dEl=%.2f\")\n",
                         target.name, daz_cosel_no_atm_arcsec, del_no_atm_arcsec);
            return 1;
        }

        // Criterio Paso B: si esta por encima del horizonte, la refraccion debe elevar la imagen (> 0")
        if (out_no_atm.coords.elevation_deg > 1.0 && del_atm_arcsec <= 0.0) {
            std::fprintf(stderr, "ERROR: Paso B refraccion no positiva para %s (dEl_atm=%.2f\")\n",
                         target.name, del_atm_arcsec);
            return 1;
        }

        // Benchmark de rendimiento (1000 evaluaciones)
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) {
            (void)solver_std.prepareFrame(utc, eop_oct28, eop_oct29);
            (void)solver_std.catalogToHorizontal(cat_star);
        }
        const auto t1 = std::chrono::steady_clock::now();
        total_us += std::chrono::duration<double, std::micro>(t1 - t0).count();
        bench_iters += 1000;
        ++evaluated;
    }

    const double mean_us = (bench_iters > 0) ? (total_us / static_cast<double>(bench_iters)) : 0.0;
    std::printf("\nEstrellas evaluadas: %d | Coste medio por fotograma (prepareFrame + catalogToHorizontal): %.2f us (%.4f ms)\n\n",
                evaluated, mean_us, mean_us / 1000.0);

    return (evaluated > 0) ? 0 : 77;
}