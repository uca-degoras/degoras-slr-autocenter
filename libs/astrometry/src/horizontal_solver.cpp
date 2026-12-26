#include "degoras/astrometry/horizontal_solver.hpp"

#include <cmath>
#include <cstring>
#include <mutex>
#include <new>

extern "C" {
#include <novas.h>
}

namespace degoras::astrometry {

static_assert(sizeof(novas_frame) <= 2048,
              "frame_storage_ en HorizontalSolver debe ser >= sizeof(novas_frame)");
static_assert(alignof(novas_frame) <= 16,
              "Alineacion de frame_storage_ insuficiente para novas_frame");

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;
constexpr double kDegToMas = 3.6e6;
constexpr double kUnixEpochJd = 2440587.5; // 1970-01-01T00:00:00Z
constexpr double kMjdOffset = 2400000.5;   // JD - MJD

void disableNetworkEopOnce() noexcept {
    static std::once_flag flag;
    std::call_once(flag, []() noexcept {
        novas_set_auto_fetch_eop(0);
    });
}

[[nodiscard]] bool isFiniteSample(const EopSample& s) noexcept {
    return std::isfinite(s.mjd_utc) &&
           std::isfinite(s.xp_arcsec) &&
           std::isfinite(s.yp_arcsec) &&
           std::isfinite(s.ut1_utc_sec);
}

[[nodiscard]] double normalizeAzimuthDeg(double az_deg) noexcept {
    double norm = std::fmod(az_deg, 360.0);
    if (norm < 0.0) {
        norm += 360.0;
    }
    if (norm >= 360.0) {
        norm = 0.0;
    }
    return norm;
}

} // namespace

CatalogStar fromFk5Star(const dpot::catalog::Fk5Star& fk5) noexcept {
    CatalogStar out{};
    out.ra_icrs_deg = fk5.ra * kRadToDeg;
    out.dec_icrs_deg = fk5.dec * kRadToDeg;
    // Fk5Star guarda pmRa como d(alpha)/dt sin cos(dec).
    // SuperNOVAS espera mu_alpha* = d(alpha)/dt * cos(dec) en mas/yr.
    out.pm_ra_mas_yr = fk5.pmRa * std::cos(fk5.dec) * kRadToDeg * kDegToMas;
    out.pm_dec_mas_yr = fk5.pmDec * kRadToDeg * kDegToMas;
    out.parallax_mas = 0.0;
    out.radial_vel_km_s = 0.0;
    return out;
}

HorizontalSolver::HorizontalSolver(double lat_deg, double lon_deg, double height_m) noexcept
    : lat_deg_(lat_deg)
    , lon_deg_(lon_deg)
    , height_m_(height_m) {
    disableNetworkEopOnce();
    std::memset(frame_storage_, 0, sizeof(frame_storage_));
}

HorizontalSolver::HorizontalSolver(const dpot::pointing::Site& site) noexcept
    : HorizontalSolver(site.latitude * kRadToDeg, site.longitude * kRadToDeg, site.height) {}

void HorizontalSolver::setWeather(const WeatherSample& weather) noexcept {
    weather_ = weather;
}

AstroStatus HorizontalSolver::prepareFrame(
    std::chrono::system_clock::time_point frame_time,
    const EopSample& eop_day0,
    const EopSample& eop_day1) noexcept {
    frame_ready_ = false;
    disableNetworkEopOnce();

    if (!std::isfinite(lat_deg_) || !std::isfinite(lon_deg_) || !std::isfinite(height_m_)) {
        return AstroStatus::BadInput;
    }

    if (!isFiniteSample(eop_day0) || !isFiniteSample(eop_day1)) {
        return AstroStatus::BadInput;
    }

    const auto ns_since_epoch =
        std::chrono::duration_cast<std::chrono::nanoseconds>(frame_time.time_since_epoch()).count();
    const double days_since_epoch = static_cast<double>(ns_since_epoch) / 86400.0e9;
    const double jd_utc = kUnixEpochJd + days_since_epoch;
    if (!std::isfinite(jd_utc)) {
        return AstroStatus::NoTime;
    }

    const double mjd_utc = jd_utc - kMjdOffset;
    const double dt_eop = eop_day1.mjd_utc - eop_day0.mjd_utc;
    if (!(dt_eop > 0.0)) {
        return AstroStatus::BadInput;
    }

    const double alpha = (mjd_utc - eop_day0.mjd_utc) / dt_eop;
    constexpr double kTol = 1e-9;
    if (!std::isfinite(alpha) || alpha < -kTol || alpha > 1.0 + kTol) {
        return AstroStatus::BadInput;
    }

    const double xp_arcsec = eop_day0.xp_arcsec + alpha * (eop_day1.xp_arcsec - eop_day0.xp_arcsec);
    const double yp_arcsec = eop_day0.yp_arcsec + alpha * (eop_day1.yp_arcsec - eop_day0.yp_arcsec);
    const double dut1_sec = eop_day0.ut1_utc_sec + alpha * (eop_day1.ut1_utc_sec - eop_day0.ut1_utc_sec);

    if (!std::isfinite(xp_arcsec) || !std::isfinite(yp_arcsec) || !std::isfinite(dut1_sec)) {
        return AstroStatus::BadInput;
    }

    // SuperNOVAS 1.8.0: xp e yp van en miliarcosegundos (mas) en novas_make_frame().
    const double xp_mas = xp_arcsec * 1000.0;
    const double yp_mas = yp_arcsec * 1000.0;

    novas_timespec time_spec{};
    if (novas_set_time(NOVAS_UTC, jd_utc, -1, dut1_sec, &time_spec) != 0) {
        return AstroStatus::NoTime;
    }

    double temp_c = 15.0;
    double press_hpa = 1013.25;
    double humidity_pct = 50.0;
    if (weather_.available) {
        if (!std::isfinite(weather_.temperature_c) ||
            !std::isfinite(weather_.pressure_qfe_hpa) ||
            !std::isfinite(weather_.humidity_pct) ||
            weather_.pressure_qfe_hpa <= 0.0) {
            return AstroStatus::BadInput;
        }
        temp_c = weather_.temperature_c;
        press_hpa = weather_.pressure_qfe_hpa;
        humidity_pct = weather_.humidity_pct;
    }

    observer obs{};
    if (make_observer_on_surface(lat_deg_, lon_deg_, height_m_, temp_c, press_hpa, &obs) != 0) {
        return AstroStatus::BadInput;
    }
    obs.on_surf.humidity = humidity_pct;

    auto* frame = reinterpret_cast<novas_frame*>(frame_storage_);
    std::memset(frame, 0, sizeof(novas_frame));

    if (novas_make_frame(NOVAS_REDUCED_ACCURACY, &obs, &time_spec, xp_mas, yp_mas, frame) != 0) {
        return AstroStatus::InternalError;
    }

    frame_ready_ = true;
    return AstroStatus::Ok;
}

AstroStatus HorizontalSolver::prepareFrame(
    const dpot::common::UtcTime& utc_time,
    const EopSample& eop_day0,
    const EopSample& eop_day1) noexcept {
    const double jd_utc = dpot::common::julianDate(utc_time);
    if (!std::isfinite(jd_utc)) {
        frame_ready_ = false;
        return AstroStatus::NoTime;
    }

    const double sec_since_unix = (jd_utc - kUnixEpochJd) * 86400.0;
    const auto ns = static_cast<std::int64_t>(std::llround(sec_since_unix * 1.0e9));
    const auto tp = std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(ns)));
    return prepareFrame(tp, eop_day0, eop_day1);
}

HorizontalOutcome HorizontalSolver::catalogToHorizontal(const CatalogStar& star) const noexcept {
    if (!frame_ready_) {
        return HorizontalOutcome{AstroStatus::NoTime, {}, "Marco astrometrico no inicializado"};
    }

    if (!std::isfinite(star.ra_icrs_deg) ||
        !std::isfinite(star.dec_icrs_deg) ||
        !std::isfinite(star.pm_ra_mas_yr) ||
        !std::isfinite(star.pm_dec_mas_yr) ||
        !std::isfinite(star.parallax_mas) ||
        !std::isfinite(star.radial_vel_km_s)) {
        return HorizontalOutcome{AstroStatus::BadInput, {}, "Parametros de estrella no finitos"};
    }

    if (star.dec_icrs_deg < -90.0 || star.dec_icrs_deg > 90.0) {
        return HorizontalOutcome{AstroStatus::BadInput, {}, "Declinacion fuera de [-90, 90] deg"};
    }

    // make_cat_entry espera RA en horas [0, 24) y Dec en grados.
    double ra_hours = std::fmod(star.ra_icrs_deg / 15.0, 24.0);
    if (ra_hours < 0.0) {
        ra_hours += 24.0;
    }

    cat_entry entry{};
    if (make_cat_entry("TARGET", "FK5", 0,
                       ra_hours, star.dec_icrs_deg,
                       star.pm_ra_mas_yr, star.pm_dec_mas_yr,
                       star.parallax_mas, star.radial_vel_km_s,
                       &entry) != 0) {
        return HorizontalOutcome{AstroStatus::BadInput, {}, "Error construyendo entrada de catalogo"};
    }

    object target_obj{};
    if (make_cat_object(&entry, &target_obj) != 0) {
        return HorizontalOutcome{AstroStatus::InternalError, {}, "Error construyendo objeto SuperNOVAS"};
    }

    const auto* frame = reinterpret_cast<const novas_frame*>(frame_storage_);
    sky_pos apparent{};
    if (novas_sky_pos(&target_obj, frame, NOVAS_TOD, &apparent) != 0) {
        return HorizontalOutcome{AstroStatus::NoSolution, {}, "Fallo en novas_sky_pos"};
    }

    const RefractionModel ref_model =
        weather_.available ? novas_optical_refraction : novas_standard_refraction;

    double az_deg = 0.0;
    double el_deg = 0.0;
    if (novas_app_to_hor(frame, NOVAS_TOD, apparent.ra, apparent.dec, ref_model, &az_deg, &el_deg) != 0) {
        return HorizontalOutcome{AstroStatus::NoSolution, {}, "Fallo en novas_app_to_hor"};
    }

    if (!std::isfinite(az_deg) || !std::isfinite(el_deg)) {
        return HorizontalOutcome{AstroStatus::NoSolution, {}, "Coordenadas horizontales no finitas"};
    }

    HorizontalCoords out{};
    out.azimuth_deg = normalizeAzimuthDeg(az_deg);
    out.elevation_deg = el_deg;
    return HorizontalOutcome{AstroStatus::Ok, out, "Ok"};
}

bool HorizontalSolver::isReady() const noexcept {
    return frame_ready_;
}

bool HorizontalSolver::usesLocalWeather() const noexcept {
    return weather_.available;
}

} // namespace degoras::astrometry