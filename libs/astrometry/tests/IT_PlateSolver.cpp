#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "degoras/astrometry/astrometry.hpp"
#include "io/png_io.h"
#include "pointing/horizon.h"

namespace fs = std::filesystem;
using namespace degoras::astrometry;

#ifndef ASTAP_DATABASE_DIR
#define ASTAP_DATABASE_DIR ""
#endif

#ifndef DPOT_IMAGES_DIR
#define DPOT_IMAGES_DIR ""
#endif

namespace {

fs::path findFirstPng(const fs::path& dir) {
    std::vector<fs::path> pngs;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file() &&
            (entry.path().extension() == ".PNG" || entry.path().extension() == ".png")) {
            pngs.push_back(entry.path());
        }
    }
    std::sort(pngs.begin(), pngs.end());
    return pngs.empty() ? fs::path{} : pngs.front();
}

} // namespace

int main() {
    const fs::path db_dir(ASTAP_DATABASE_DIR);
    const fs::path images_dir(DPOT_IMAGES_DIR);

    if (db_dir.empty() || !fs::exists(db_dir)) {
        std::printf("SKIPPED: falta catalogo ASTAP d80 en ASTAP_DATABASE_DIR (%s)\n",
                    db_dir.string().c_str());
        return 77;
    }

    // Serie concreta de la RASA-8 del 28/10/2026: MATAR
    const fs::path matar_dir = images_dir / "RASA-8_ASI2600MMPRO" / "MATAR";
    if (images_dir.empty() || !fs::exists(matar_dir)) {
        std::printf("SKIPPED: falta carpeta de imagenes RASA/MATAR (%s)\n",
                    matar_dir.string().c_str());
        return 77;
    }

    const fs::path sample_png = findFirstPng(matar_dir);
    if (sample_png.empty()) {
        std::printf("SKIPPED: no se encontraron imagenes PNG en %s\n", matar_dir.string().c_str());
        return 77;
    }

    dpot::common::Frame frame;
    std::string io_error;
    if (!dpot::io::loadFrame(sample_png.string(), frame, &io_error)) {
        std::printf("FAIL: no se pudo cargar el fotograma %s (%s)\n",
                    sample_png.string().c_str(), io_error.c_str());
        return 1;
    }

    PlateSolverConfig cfg{};
    cfg.database_dir = db_dir.string();
    std::unique_ptr<PlateSolver> plate_solver;
    std::string err_msg;
    if (PlateSolver::open(cfg, plate_solver, &err_msg) != AstroStatus::Ok || !plate_solver) {
        std::printf("FAIL: PlateSolver::open fallo: %s\n", err_msg.c_str());
        return 1;
    }

    // Coordenadas J2000 de Matar (eta Peg): RA = 22h 43m 00.1s (340.7505 deg), Dec = +30d 13m 16.5s (+30.2212 deg)
    CatalogStar matar_j2000{};
    matar_j2000.ra_icrs_deg = 340.7505;
    matar_j2000.dec_icrs_deg = 30.2212;

    PlateSolveRequest req{};
    req.fov_height_deg = 2.25; // Campo vertical RASA en SFEL
    req.hint_position = matar_j2000;
    req.search_radius_deg = 5.0;
    req.allow_blind = false;

    const PlateSolveOutcome res = plate_solver->solve(frame, req);
    if (res.status != AstroStatus::Ok) {
        std::printf("FAIL: PlateSolver::solve (hinted MATAR) fallo (%s)\n", res.message.c_str());
        return 1;
    }

    // Verificar escala frente a la calibrada (1.9325"/px)
    const double scale = plate_solver->arcsecPerPixel();
    if (std::abs(scale - 1.9325) > 0.05) {
        std::printf("FAIL: escala fuera de tolerancia: %.4f \"/px (esperado ~1.9325)\n", scale);
        return 1;
    }

    // Verificar que el centro del fotograma está cerca de las coordenadas J2000 de Matar
    const double cx = (frame.width - 1.0) * 0.5;
    const double cy = (frame.height - 1.0) * 0.5;
    const SkyPointOutcome center_sky = plate_solver->pixelToSky(cx, cy);
    if (center_sky.status != AstroStatus::Ok) {
        std::printf("FAIL: pixelToSky en el centro fallo (%s)\n", center_sky.message);
        return 1;
    }

    const double dra = std::abs(center_sky.sky.ra_icrs_deg - matar_j2000.ra_icrs_deg);
    const double ddec = std::abs(center_sky.sky.dec_icrs_deg - matar_j2000.dec_icrs_deg);
    if (dra > 1.0 || ddec > 1.0) {
        std::printf("FAIL: centro demasiado lejos de Matar (dRA=%.3f deg, dDec=%.3f deg)\n", dra, ddec);
        return 1;
    }

    std::printf("IT_PlateSolver: OK | %s -> RA=%.4f deg, Dec=%.4f deg (escala=%.4f \"/px, solve=%.1f ms, total=%.1f ms)\n",
                sample_png.filename().string().c_str(),
                center_sky.sky.ra_icrs_deg,
                center_sky.sky.dec_icrs_deg,
                scale,
                res.metrics.solve_ms,
                res.metrics.total_ms);
    return 0;
}