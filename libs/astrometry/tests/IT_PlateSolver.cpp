#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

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

int main() {
    const fs::path db_dir(ASTAP_DATABASE_DIR);
    const fs::path images_dir(DPOT_IMAGES_DIR);

    if (db_dir.empty() || !fs::exists(db_dir)) {
        std::printf("SKIPPED: falta catalogo ASTAP d80 en ASTAP_DATABASE_DIR (%s)\n",
                    db_dir.string().c_str());
        return 77;
    }

    if (images_dir.empty() || !fs::exists(images_dir)) {
        std::printf("SKIPPED: falta carpeta de imagenes en DPOT_IMAGES_DIR (%s)\n",
                    images_dir.string().c_str());
        return 77;
    }

    // Buscar primer PNG disponible en DPOT_IMAGES_DIR
    fs::path sample_png;
    for (const auto& entry : fs::recursive_directory_iterator(images_dir)) {
        if (entry.is_regular_file() &&
            (entry.path().extension() == ".PNG" || entry.path().extension() == ".png")) {
            sample_png = entry.path();
            break;
        }
    }

    if (sample_png.empty()) {
        std::printf("SKIPPED: no se encontraron imagenes PNG en %s\n", images_dir.string().c_str());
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

    PlateSolveRequest req{};
    req.fov_height_deg = 2.25; // Campo vertical RASA en SFEL
    const PlateSolveOutcome res = plate_solver->solve(frame, req);
    if (res.status != AstroStatus::Ok) {
        std::printf("FAIL: PlateSolver::solve fallo (%s)\n", res.message.c_str());
        return 1;
    }

    // Encadenar centro óptico hacia HorizontalSolver
    HorizontalSolver hor_solver(dpot::pointing::sfelSite());
    const EopSample eop0{61341.0, 0.144251, 0.318440, -0.0517904};
    const EopSample eop1{61342.0, 0.142830, 0.318192, -0.0526037};
    const dpot::common::UtcTime utc{2026, 10, 28, 19, 12, 0.0};

    if (hor_solver.prepareFrame(utc, eop0, eop1) != AstroStatus::Ok) {
        std::printf("FAIL: HorizontalSolver::prepareFrame fallo\n");
        return 1;
    }

    const double cx = (frame.width - 1.0) * 0.5;
    const double cy = (frame.height - 1.0) * 0.5;
    const HorizontalOutcome hor = plate_solver->pixelToHorizontal(cx, cy, hor_solver);
    if (hor.status != AstroStatus::Ok) {
        std::printf("FAIL: pixelToHorizontal fallo (%s)\n", hor.message);
        return 1;
    }

    std::printf("IT_PlateSolver: OK | %s -> Az=%.4f deg, El=%.4f deg (escala=%.3f \"/px, %.1f ms)\n",
                sample_png.filename().string().c_str(),
                hor.coords.azimuth_deg,
                hor.coords.elevation_deg,
                plate_solver->arcsecPerPixel(),
                res.metrics.total_ms);
    return 0;
}