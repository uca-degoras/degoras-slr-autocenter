#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "common/angles.h"
#include "degoras/astrometry/horizontal_solver.hpp"
#include "degoras/astrometry/plate_solver.hpp"
#include "pointing/horizon.h"

namespace fs = std::filesystem;
using namespace degoras::astrometry;

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::printf("FAIL [UT_PlateSolver:%d]: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

// Construye un WCS gnomónico puro (TAN) sin rotación con los valores de la RASA-8 + ASI2600MM (6248x4176, 1.9325"/px)
dpot::wcs::Wcs makeSyntheticRasaWcs(double ra_deg, double dec_deg, int width, int height) {
    dpot::wcs::Wcs wcs{};
    wcs.ra0 = ra_deg * dpot::common::kDegToRad;
    wcs.dec0 = dec_deg * dpot::common::kDegToRad;
    wcs.width = width;
    wcs.height = height;
    // Centro del sensor en coordenadas FITS 1-based
    wcs.crpix1 = (width + 1.0) * 0.5;
    wcs.crpix2 = (height + 1.0) * 0.5;
    // Escala calibrada RASA: 1.9325 arcsec/px
    const double scale_deg_px = 1.9325 / 3600.0;
    wcs.cd11 = -scale_deg_px; // Este hacia la izquierda en imagen estándar
    wcs.cd12 = 0.0;
    wcs.cd21 = 0.0;
    wcs.cd22 = scale_deg_px;  // Norte hacia arriba en FITS
    wcs.rotationDeg = 0.0;
    return wcs;
}

} // namespace

int main() {
    // 1. Apertura con ruta vacía -> BadInput
    {
        PlateSolverConfig cfg{};
        std::unique_ptr<PlateSolver> solver;
        std::string msg;
        const AstroStatus st = PlateSolver::open(cfg, solver, &msg);
        CHECK(st == AstroStatus::BadInput);
        CHECK(solver == nullptr);
    }

    // 2. Apertura con directorio inexistente -> NoDatabase
    {
        PlateSolverConfig cfg{};
        cfg.database_dir = "./ruta_inexistente_astap_d80";
        std::unique_ptr<PlateSolver> solver;
        std::string msg;
        const AstroStatus st = PlateSolver::open(cfg, solver, &msg);
        CHECK(st == AstroStatus::NoDatabase);
        CHECK(solver == nullptr);
    }

    // 3. Prueba real de PlateSolver sin catálogo: setWcs, pixelToSky, skyToPixel, pixelToHorizontal y stale WCS
    {
        std::unique_ptr<PlateSolver> solver = PlateSolver::createWithoutCatalog();
        CHECK(solver != nullptr);
        CHECK(!solver->hasValidWcs());
        CHECK(!solver->isWcsStale());
        CHECK(solver->arcsecPerPixel() == 0.0);

        const double altair_ra = 297.6958;
        const double altair_dec = 8.8683;
        const int width = 6248;
        const int height = 4176;

        const dpot::wcs::Wcs wcs = makeSyntheticRasaWcs(altair_ra, altair_dec, width, height);
        solver->setWcs(wcs);
        CHECK(solver->hasValidWcs());
        CHECK(!solver->isWcsStale());
        CHECK(std::abs(solver->arcsecPerPixel() - 1.9325) < 1e-4);

        // El centro óptico en píxeles 0-based (width-1)/2, (height-1)/2 debe mapear exactamente a (ra0, dec0)
        const double cx = (width - 1.0) * 0.5;
        const double cy = (height - 1.0) * 0.5;
        const SkyPointOutcome center_sky = solver->pixelToSky(cx, cy);
        CHECK(center_sky.status == AstroStatus::Ok);
        CHECK(std::abs(center_sky.sky.ra_icrs_deg - altair_ra) < 1e-6);
        CHECK(std::abs(center_sky.sky.dec_icrs_deg - altair_dec) < 1e-6);

        // Proyección inversa skyToPixel y vuelta pixelToSky de una estrella desplazada (+0.3 deg RA, -0.2 deg Dec)
        CatalogStar offset_sky{};
        offset_sky.ra_icrs_deg = altair_ra + 0.3;
        offset_sky.dec_icrs_deg = altair_dec - 0.2;

        const PixelPointOutcome px = solver->skyToPixel(offset_sky);
        CHECK(px.status == AstroStatus::Ok);

        const SkyPointOutcome roundtrip_sky = solver->pixelToSky(px.x_px, px.y_px);
        CHECK(roundtrip_sky.status == AstroStatus::Ok);
        CHECK(std::abs(roundtrip_sky.sky.ra_icrs_deg - offset_sky.ra_icrs_deg) * 3600.0 < 0.001);
        CHECK(std::abs(roundtrip_sky.sky.dec_icrs_deg - offset_sky.dec_icrs_deg) * 3600.0 < 0.001);

        // Encadenamiento hacia HorizontalSolver en SFEL (28/10/2026 19:18:04 UTC)
        HorizontalSolver h_solver(dpot::pointing::sfelSite());
        const EopSample eop0{61341.0, 0.144251, 0.318440, -0.0517904};
        const EopSample eop1{61342.0, 0.142830, 0.318192, -0.0526037};
        const dpot::common::UtcTime utc{2026, 10, 28, 19, 18, 4.0};

        CHECK(h_solver.prepareFrame(utc, eop0, eop1) == AstroStatus::Ok);

        const HorizontalOutcome hor = solver->pixelToHorizontal(cx, cy, h_solver);
        CHECK(hor.status == AstroStatus::Ok);
        CHECK(hor.coords.azimuth_deg > 220.0 && hor.coords.azimuth_deg < 224.0);
        CHECK(hor.coords.elevation_deg > 54.0 && hor.coords.elevation_deg < 57.0);

        // Al fallar un solve() (aquí por no haber catálogo), se conserva el WCS anterior y se marca como antiguo
        dpot::common::Frame dummy_frame{};
        PlateSolveRequest req{};
        req.fov_height_deg = 2.25;
        const PlateSolveOutcome fail_res = solver->solve(dummy_frame, req);
        CHECK(fail_res.status == AstroStatus::NoDatabase);
        CHECK(solver->hasValidWcs());
        CHECK(solver->isWcsStale());

        // clearWcs() sí lo limpia explícitamente
        solver->clearWcs();
        CHECK(!solver->hasValidWcs());
        CHECK(!solver->isWcsStale());
    }

#ifdef ASTAP_DATABASE_DIR
    // 4. Si se ha configurado un catálogo ASTAP D80 real, probar apertura efectiva
    const fs::path db_dir(ASTAP_DATABASE_DIR);
    if (!db_dir.empty() && fs::exists(db_dir)) {
        PlateSolverConfig cfg{};
        cfg.database_dir = db_dir.string();
        std::unique_ptr<PlateSolver> solver;
        std::string msg;
        const AstroStatus st = PlateSolver::open(cfg, solver, &msg);
        CHECK(st == AstroStatus::Ok);
        CHECK(solver != nullptr);
    }
#endif

    if (g_failures == 0) {
        std::printf("UT_PlateSolver: OK (todos los tests pasaron)\n");
        return 0;
    }
    std::printf("UT_PlateSolver: %d fallos\n", g_failures);
    return 1;
}