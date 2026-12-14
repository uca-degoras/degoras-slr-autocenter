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

// Construye un WCS gnomónico puro (TAN) sin rotación para una cámara RASA típica (~2.68"/px)
dpot::wcs::Wcs makeSyntheticRasaWcs(double ra_deg, double dec_deg, int width, int height) {
    dpot::wcs::Wcs wcs{};
    wcs.ra0 = ra_deg * dpot::common::kDegToRad;
    wcs.dec0 = dec_deg * dpot::common::kDegToRad;
    wcs.width = width;
    wcs.height = height;
    // Centro del sensor en coordenadas FITS 1-based
    wcs.crpix1 = (width + 1.0) * 0.5;
    wcs.crpix2 = (height + 1.0) * 0.5;
    // 2.25 deg / 3008 px = 0.000748005 deg/px (~2.6928"/px)
    const double scale_deg_px = 2.25 / static_cast<double>(height);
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

    // 3. Round-trip WCS pixelToSky <-> skyToPixel y encadenamiento con HorizontalSolver
    // (Usamos la clase mediante una instancia con WCS cargado)
    {
        // Como el constructor privado exige open() con catálogo real, verificamos el contrato
        // de dpot::wcs + HorizontalSolver sobre Altair (RA=297.6958 deg, Dec=+8.8683 deg)
        const double altair_ra = 297.6958;
        const double altair_dec = 8.8683;
        const int width = 3008;
        const int height = 3008;

        const dpot::wcs::Wcs wcs = makeSyntheticRasaWcs(altair_ra, altair_dec, width, height);
        const double scale_arcsec_px = dpot::wcs::arcsecPerPixel(wcs);
        CHECK(std::abs(scale_arcsec_px - 2.6928) < 0.01);

        // El centro óptico en píxeles 0-based (width-1)/2, (height-1)/2 debe mapear exactamente a (ra0, dec0)
        const double cx = (width - 1.0) * 0.5;
        const double cy = (height - 1.0) * 0.5;
        const dpot::common::RaDec center_sky = dpot::wcs::frameToSky(wcs, cx, cy);
        CHECK(std::abs(center_sky.ra * dpot::common::kRadToDeg - altair_ra) < 1e-6);
        CHECK(std::abs(center_sky.dec * dpot::common::kRadToDeg - altair_dec) < 1e-6);

        // Proyección inversa skyToFrame de una estrella desplazada (+0.3 deg RA, -0.2 deg Dec)
        const dpot::common::RaDec offset_sky{
            (altair_ra + 0.3) * dpot::common::kDegToRad,
            (altair_dec - 0.2) * dpot::common::kDegToRad
        };
        double px_x = 0.0;
        double px_y = 0.0;
        CHECK(dpot::wcs::skyToFrame(wcs, offset_sky, px_x, px_y));

        const dpot::common::RaDec roundtrip_sky = dpot::wcs::frameToSky(wcs, px_x, px_y);
        CHECK(std::abs(roundtrip_sky.ra - offset_sky.ra) * dpot::common::kRadToArcsec < 0.001);
        CHECK(std::abs(roundtrip_sky.dec - offset_sky.dec) * dpot::common::kRadToArcsec < 0.001);

        // Encadenamiento hacia HorizontalSolver en SFEL (28/10/2026 19:18:04 UTC)
        HorizontalSolver h_solver(dpot::pointing::sfelSite());
        const EopSample eop0{61341.0, 0.144251, 0.318440, -0.0517904};
        const EopSample eop1{61342.0, 0.142830, 0.318192, -0.0526037};
        const dpot::common::UtcTime utc{2026, 10, 28, 19, 18, 4.0};

        CHECK(h_solver.prepareFrame(utc, eop0, eop1) == AstroStatus::Ok);

        CatalogStar star_from_wcs{};
        star_from_wcs.ra_icrs_deg = dpot::common::wrapTwoPi(center_sky.ra) * dpot::common::kRadToDeg;
        star_from_wcs.dec_icrs_deg = center_sky.dec * dpot::common::kRadToDeg;

        const HorizontalOutcome hor = h_solver.catalogToHorizontal(star_from_wcs);
        CHECK(hor.status == AstroStatus::Ok);
        CHECK(hor.coords.azimuth_deg > 220.0 && hor.coords.azimuth_deg < 224.0);
        CHECK(hor.coords.elevation_deg > 54.0 && hor.coords.elevation_deg < 57.0);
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