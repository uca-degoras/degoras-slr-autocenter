#pragma once

#include <chrono>
#include <cstdint>

#include "catalog/fk5.h"
#include "common/utc_time.h"
#include "pointing/horizon.h"

namespace degoras::astrometry {

enum class AstroStatus : std::uint8_t {
    Ok = 0,
    NoSolution,
    NoDatabase,
    NoTime,
    BadInput,
    InternalError
};

struct EopSample {
    double mjd_utc = 0.0;       ///< MJD a las 0h UTC
    double xp_arcsec = 0.0;     ///< Movimiento del polo X [arcsec]
    double yp_arcsec = 0.0;     ///< Movimiento del polo Y [arcsec]
    double ut1_utc_sec = 0.0;   ///< UT1 - UTC [s]
};

struct WeatherSample {
    bool available = false;            ///< false -> NOVAS_STANDARD_ATMOSPHERE
    double pressure_qfe_hpa = 1013.25; ///< Presión en estación QFE (no QNH) [hPa/mbar]
    double temperature_c = 15.0;       ///< Temperatura en estación [°C]
    double humidity_pct = 50.0;        ///< Humedad relativa [%]
};

struct CatalogStar {
    double ra_icrs_deg = 0.0;        ///< FK5 J2000, tratado como ICRS; diferencia < 0,1″ [deg]
    double dec_icrs_deg = 0.0;       ///< FK5 J2000, tratado como ICRS; diferencia < 0,1″ [deg]
    double pm_ra_mas_yr = 0.0;       ///< Movimiento propio en RA * cos(Dec) [mas/yr]
    double pm_dec_mas_yr = 0.0;      ///< Movimiento propio en Dec [mas/yr]
    double parallax_mas = 0.0;       ///< Paralaje anual [mas]
    double radial_vel_km_s = 0.0;    ///< Velocidad radial heliocéntrica [km/s]
};

/// Convierte una estrella FK5 de dpot (época J2000.0) a CatalogStar para SuperNOVAS.
/// Aplica el factor cos(dec) a pmRa (dpot guarda d(alpha)/dt sin cos(dec)).
[[nodiscard]] CatalogStar fromFk5Star(const dpot::catalog::Fk5Star& fk5) noexcept;

struct HorizontalCoords {
    double azimuth_deg = 0.0;   ///< Acimut topocéntrico observado [0, 360) deg (N=0, E=90)
    double elevation_deg = 0.0; ///< Elevación topocéntrica observada [-90, 90] deg
};

struct HorizontalOutcome {
    AstroStatus status = AstroStatus::InternalError;
    HorizontalCoords coords{};
    const char* message = ""; ///< Mensaje literal estático (sin heap, seguro en noexcept)
};

class HorizontalSolver {
public:
    /// Construye el solver a partir de las coordenadas geodésicas del observador (grados y metros).
    HorizontalSolver(double lat_deg, double lon_deg, double height_m) noexcept;

    /// Sobrecarga directa desde dpot::pointing::Site (radianes y metros).
    explicit HorizontalSolver(const dpot::pointing::Site& site) noexcept;

    /// Configura los parámetros meteorológicos locales (QFE, temperatura, humedad).
    void setWeather(const WeatherSample& weather) noexcept;

    /// Prepara el marco astrométrico (novas_frame) para un fotograma concreto usando chrono::system_clock.
    [[nodiscard]] AstroStatus prepareFrame(
        std::chrono::system_clock::time_point frame_time,
        const EopSample& eop_day0,
        const EopSample& eop_day1) noexcept;

    /// Sobrecarga directa desde dpot::common::UtcTime.
    [[nodiscard]] AstroStatus prepareFrame(
        const dpot::common::UtcTime& utc_time,
        const EopSample& eop_day0,
        const EopSample& eop_day1) noexcept;

    /// Calcula Az/El topocéntricos observados para una estrella de catálogo.
    [[nodiscard]] HorizontalOutcome catalogToHorizontal(
        const CatalogStar& star) const noexcept;

    /// Indica si el último prepareFrame() dejó un marco válido listo para consultar.
    [[nodiscard]] bool isReady() const noexcept;

    /// Indica si el modelo de refracción activo usa meteorología local (true) o atmósfera estándar (false).
    [[nodiscard]] bool usesLocalWeather() const noexcept;

private:
    double lat_deg_ = 0.0;
    double lon_deg_ = 0.0;
    double height_m_ = 0.0;
    WeatherSample weather_{};
    bool frame_ready_ = false;

    // Almacenamiento opaco alineado para no exponer <novas.h> en la cabecera pública.
    alignas(16) unsigned char frame_storage_[2048]{};
};

} // namespace degoras::astrometry