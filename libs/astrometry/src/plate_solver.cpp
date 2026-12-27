#include "degoras/astrometry/plate_solver.hpp"

#include <cmath>
#include <new>
#include <utility>

#include "common/angles.h"
#include "solve/solver.h"

namespace degoras::astrometry {

namespace {

AstroStatus mapDpotSolveStatus(dpot::solve::Status status) noexcept {
    switch (status) {
        case dpot::solve::Status::OK:
            return AstroStatus::Ok;
        case dpot::solve::Status::NO_SOLUTION:
        case dpot::solve::Status::TOO_FEW_STARS:
            return AstroStatus::NoSolution;
        case dpot::solve::Status::CATALOG_NOT_FOUND:
        case dpot::solve::Status::CATALOG_READ:
            return AstroStatus::NoDatabase;
        case dpot::solve::Status::INVALID_ARGUMENT:
        case dpot::solve::Status::IMAGE_READ:
            return AstroStatus::BadInput;
        case dpot::solve::Status::INTERNAL:
        default:
            return AstroStatus::InternalError;
    }
}

bool isValidWcsGeometry(const dpot::wcs::Wcs& wcs) noexcept {
    return wcs.width > 0 && wcs.height > 0 &&
           std::isfinite(wcs.ra0) && std::isfinite(wcs.dec0) &&
           std::isfinite(wcs.crpix1) && std::isfinite(wcs.crpix2) &&
           std::isfinite(wcs.cd11) && std::isfinite(wcs.cd12) &&
           std::isfinite(wcs.cd21) && std::isfinite(wcs.cd22);
}

} // namespace

struct PlateSolver::Impl {
    std::unique_ptr<dpot::solve::Solver> solver;
    dpot::wcs::Wcs active_wcs{};
    bool has_wcs = false;
    bool wcs_is_stale = false;
};

PlateSolver::PlateSolver(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

PlateSolver::~PlateSolver() = default;

std::unique_ptr<PlateSolver> PlateSolver::createWithoutCatalog() noexcept {
    try {
        auto impl = std::make_unique<Impl>();
        return std::unique_ptr<PlateSolver>(new PlateSolver(std::move(impl)));
    } catch (...) {
        return nullptr;
    }
}

AstroStatus PlateSolver::open(
    const PlateSolverConfig& config,
    std::unique_ptr<PlateSolver>& out,
    std::string* error_message) noexcept {
    out.reset();

    if (config.database_dir.empty()) {
        if (error_message) {
            *error_message = "database_dir vacio en PlateSolverConfig";
        }
        return AstroStatus::BadInput;
    }

    try {
        dpot::solve::SolverConfig dpot_cfg;
        dpot_cfg.databaseDir = config.database_dir;
        dpot_cfg.database = config.database.empty() ? "d80" : config.database;
        dpot_cfg.indexFile = config.index_file;
        if (!config.index_tiers.empty()) {
            dpot_cfg.indexTiers = config.index_tiers;
        }

        std::unique_ptr<dpot::solve::Solver> raw_solver;
        std::string raw_msg;
        const dpot::solve::Status st = dpot::solve::Solver::open(dpot_cfg, raw_solver, &raw_msg);

        if (error_message) {
            *error_message = std::move(raw_msg);
        }

        if (st != dpot::solve::Status::OK || !raw_solver) {
            return mapDpotSolveStatus(st);
        }

        auto impl = std::make_unique<Impl>();
        impl->solver = std::move(raw_solver);
        out.reset(new PlateSolver(std::move(impl)));
        return AstroStatus::Ok;
    } catch (...) {
        if (error_message) {
            *error_message = "Excepcion inesperada al abrir PlateSolver";
        }
        return AstroStatus::InternalError;
    }
}

PlateSolveOutcome PlateSolver::solve(
    const dpot::common::Frame& frame,
    const PlateSolveRequest& request) noexcept {
    PlateSolveOutcome outcome;

    auto mark_stale_if_has_wcs = [this]() noexcept {
        if (impl_ && impl_->has_wcs) {
            impl_->wcs_is_stale = true;
        }
    };

    if (!impl_ || !impl_->solver) {
        outcome.status = AstroStatus::NoDatabase;
        outcome.message = "PlateSolver no inicializado con base de datos estelar";
        mark_stale_if_has_wcs();
        return outcome;
    }

    if (frame.width <= 0 || frame.height <= 0 || frame.px.empty()) {
        outcome.status = AstroStatus::BadInput;
        outcome.message = "Fotograma vacio o dimensiones invalidas";
        mark_stale_if_has_wcs();
        return outcome;
    }

    if (!std::isfinite(request.fov_height_deg) || request.fov_height_deg <= 0.0 ||
        !std::isfinite(request.search_radius_deg) || request.search_radius_deg <= 0.0 ||
        !std::isfinite(request.crop) || request.crop <= 0.0 || request.crop > 1.0 ||
        request.bin <= 0 || request.max_stars <= 0) {
        outcome.status = AstroStatus::BadInput;
        outcome.message = "Parametros invalidos en PlateSolveRequest";
        mark_stale_if_has_wcs();
        return outcome;
    }

    if (!request.hint_position.has_value() && !request.allow_blind) {
        outcome.status = AstroStatus::BadInput;
        outcome.message = "Resolucion a ciegas no permitida: indique hint_position o allow_blind = true";
        mark_stale_if_has_wcs();
        return outcome;
    }

    try {
        dpot::solve::SolveRequest dpot_req;
        dpot_req.fovHeightDeg = request.fov_height_deg;
        dpot_req.bin = request.bin;
        dpot_req.maxStars = request.max_stars;
        dpot_req.crop = request.crop;
        dpot_req.sip = request.fit_sip;

        if (request.hint_position.has_value()) {
            const CatalogStar& hint = *request.hint_position;
            if (!std::isfinite(hint.ra_icrs_deg) || !std::isfinite(hint.dec_icrs_deg) ||
                hint.dec_icrs_deg < -90.0 || hint.dec_icrs_deg > 90.0) {
                outcome.status = AstroStatus::BadInput;
                outcome.message = "Posicion pista J2000 no finita o fuera de rango";
                mark_stale_if_has_wcs();
                return outcome;
            }
            dpot_req.radiusDeg = request.search_radius_deg;
            dpot_req.position = dpot::common::RaDec{
                hint.ra_icrs_deg * dpot::common::kDegToRad,
                hint.dec_icrs_deg * dpot::common::kDegToRad
            };
        } else {
            // allow_blind == true: modo a ciegas explícito
            dpot_req.radiusDeg = 180.0;
        }

        dpot::solve::SolveResult raw_res = impl_->solver->solve(frame, dpot_req);

        outcome.status = mapDpotSolveStatus(raw_res.status);
        outcome.message = std::move(raw_res.message);
        outcome.metrics.candidates = raw_res.metrics.candidates;
        outcome.metrics.stars_used = raw_res.metrics.starsUsed;
        outcome.metrics.noise = raw_res.metrics.noise;
        outcome.metrics.bin_ms = raw_res.metrics.binMs;
        outcome.metrics.background_ms = raw_res.metrics.backgroundMs;
        outcome.metrics.detect_ms = raw_res.metrics.detectMs;
        outcome.metrics.solve_ms = raw_res.metrics.solveMs;
        outcome.metrics.refine_ms = raw_res.metrics.refineMs;
        outcome.metrics.total_ms = raw_res.metrics.totalMs;

        if (outcome.status == AstroStatus::Ok && isValidWcsGeometry(raw_res.wcs)) {
            impl_->active_wcs = raw_res.wcs;
            impl_->has_wcs = true;
            impl_->wcs_is_stale = false;
            outcome.wcs = raw_res.wcs;
            outcome.used_stars = std::move(raw_res.stars);
        } else {
            mark_stale_if_has_wcs();
            if (outcome.status == AstroStatus::Ok) {
                outcome.status = AstroStatus::InternalError;
                outcome.message = "WCS devuelto por solver con geometria no valida";
            }
        }

        return outcome;
    } catch (...) {
        mark_stale_if_has_wcs();
        outcome.status = AstroStatus::InternalError;
        outcome.message = "Excepcion inesperada durante PlateSolver::solve";
        return outcome;
    }
}

void PlateSolver::setWcs(const dpot::wcs::Wcs& wcs) noexcept {
    if (impl_ && isValidWcsGeometry(wcs)) {
        impl_->active_wcs = wcs;
        impl_->has_wcs = true;
        impl_->wcs_is_stale = false;
    }
}

void PlateSolver::clearWcs() noexcept {
    if (impl_) {
        impl_->active_wcs = dpot::wcs::Wcs{};
        impl_->has_wcs = false;
        impl_->wcs_is_stale = false;
    }
}

bool PlateSolver::hasValidWcs() const noexcept {
    return impl_ && impl_->has_wcs;
}

bool PlateSolver::isWcsStale() const noexcept {
    return impl_ && impl_->has_wcs && impl_->wcs_is_stale;
}

const dpot::wcs::Wcs& PlateSolver::currentWcs() const noexcept {
    static const dpot::wcs::Wcs kEmptyWcs{};
    return impl_ ? impl_->active_wcs : kEmptyWcs;
}

double PlateSolver::arcsecPerPixel() const noexcept {
    if (!hasValidWcs()) {
        return 0.0;
    }
    return dpot::wcs::arcsecPerPixel(impl_->active_wcs);
}

double PlateSolver::indexGigabytes() const noexcept {
    if (!impl_ || !impl_->solver) {
        return 0.0;
    }
    return impl_->solver->indexGigabytes();
}

SkyPointOutcome PlateSolver::pixelToSky(double x_px, double y_px) const noexcept {
    SkyPointOutcome out;

    if (!hasValidWcs()) {
        out.status = AstroStatus::NoSolution;
        out.message = "No hay solucion WCS valida disponible";
        return out;
    }

    if (!std::isfinite(x_px) || !std::isfinite(y_px)) {
        out.status = AstroStatus::BadInput;
        out.message = "Coordenadas de pixel no finitas";
        return out;
    }

    const dpot::common::RaDec sky_rad = dpot::wcs::frameToSky(impl_->active_wcs, x_px, y_px);
    if (!std::isfinite(sky_rad.ra) || !std::isfinite(sky_rad.dec)) {
        out.status = AstroStatus::NoSolution;
        out.message = "Transformacion WCS pixelToSky produjo coordenadas no finitas";
        return out;
    }

    out.status = AstroStatus::Ok;
    out.sky.ra_icrs_deg = dpot::common::wrapTwoPi(sky_rad.ra) * dpot::common::kRadToDeg;
    out.sky.dec_icrs_deg = sky_rad.dec * dpot::common::kRadToDeg;
    out.message = "OK";
    return out;
}

PixelPointOutcome PlateSolver::skyToPixel(const CatalogStar& sky) const noexcept {
    PixelPointOutcome out;

    if (!hasValidWcs()) {
        out.status = AstroStatus::NoSolution;
        out.message = "No hay solucion WCS valida disponible";
        return out;
    }

    if (!std::isfinite(sky.ra_icrs_deg) || !std::isfinite(sky.dec_icrs_deg) ||
        sky.dec_icrs_deg < -90.0 || sky.dec_icrs_deg > 90.0) {
        out.status = AstroStatus::BadInput;
        out.message = "Coordenadas celestes J2000 invalidas";
        return out;
    }

    const dpot::common::RaDec sky_rad{
        sky.ra_icrs_deg * dpot::common::kDegToRad,
        sky.dec_icrs_deg * dpot::common::kDegToRad
    };

    double x = 0.0;
    double y = 0.0;
    if (!dpot::wcs::skyToFrame(impl_->active_wcs, sky_rad, x, y) ||
        !std::isfinite(x) || !std::isfinite(y)) {
        out.status = AstroStatus::NoSolution;
        out.message = "Coordenada celeste detras del plano tangente o sin solucion SIP inversa";
        return out;
    }

    out.status = AstroStatus::Ok;
    out.x_px = x;
    out.y_px = y;
    out.message = "OK";
    return out;
}

HorizontalOutcome PlateSolver::pixelToHorizontal(
    double x_px,
    double y_px,
    const HorizontalSolver& horizontal_solver) const noexcept {
    const SkyPointOutcome sky_res = pixelToSky(x_px, y_px);
    if (sky_res.status != AstroStatus::Ok) {
        HorizontalOutcome out;
        out.status = sky_res.status;
        out.message = sky_res.message;
        return out;
    }

    return horizontal_solver.catalogToHorizontal(sky_res.sky);
}

} // namespace degoras::astrometry