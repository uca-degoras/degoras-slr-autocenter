#include "degoras/astrometry/horizontal_solver.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {

#define CHECK(cond)                                                                             \
    do {                                                                                        \
        if (!(cond)) {                                                                          \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);       \
            std::exit(1);                                                                       \
        }                                                                                       \
    } while (false)

#define CHECK_NEAR(a, b, tol)                                                                   \
    do {                                                                                        \
        const double _a = (a);                                                                  \
        const double _b = (b);                                                                  \
        if (!(std::fabs(_a - _b) <= (tol))) {                                                   \
            std::fprintf(stderr, "%s:%d: CHECK_NEAR(%s, %s, %s) failed: %.10g vs %.10g\n",      \
                         __FILE__, __LINE__, #a, #b, #tol, _a, _b);                             \
            std::exit(1);                                                                       \
        }                                                                                       \
    } while (false)

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kArcsecToRad = kDegToRad / 3600.0;

degoras::astrometry::EopSample makeEopOct28() {
    // 2026-10-28 0h UTC -> MJD 61341.0
    return degoras::astrometry::EopSample{61341.0, 0.144251, 0.318440, -0.0517904};
}

degoras::astrometry::EopSample makeEopOct29() {
    // 2026-10-29 0h UTC -> MJD 61342.0
    return degoras::astrometry::EopSample{61342.0, 0.142830, 0.318192, -0.0526037};
}

dpot::common::UtcTime makeObsTimeOct28() {
    dpot::common::UtcTime t{};
    t.year = 2026;
    t.month = 10;
    t.day = 28;
    t.hour = 19;
    t.minute = 12;
    t.second = 0.0;
    return t;
}

void testRejectsNonFiniteEopAndUninitializedFrame() {
    using namespace degoras::astrometry;

    HorizontalSolver solver(dpot::pointing::sfelSite());
    CHECK(!solver.isReady());

    // Llamar antes de prepareFrame debe devolver NoTime
    CatalogStar dummy{};
    dummy.ra_icrs_deg = 297.6958;
    dummy.dec_icrs_deg = 8.8683;
    const auto uninit = solver.catalogToHorizontal(dummy);
    CHECK(uninit.status == AstroStatus::NoTime);

    const auto eop0 = makeEopOct28();
    const auto eop1 = makeEopOct29();
    const auto utc = makeObsTimeOct28();
    const double nan_val = std::numeric_limits<double>::quiet_NaN();
    const double inf_val = std::numeric_limits<double>::infinity();

    // xp NaN
    auto bad_xp = eop0;
    bad_xp.xp_arcsec = nan_val;
    CHECK(solver.prepareFrame(utc, bad_xp, eop1) == AstroStatus::BadInput);
    CHECK(!solver.isReady());

    // yp Inf
    auto bad_yp = eop1;
    bad_yp.yp_arcsec = inf_val;
    CHECK(solver.prepareFrame(utc, eop0, bad_yp) == AstroStatus::BadInput);

    // dut1 NaN
    auto bad_dut1 = eop0;
    bad_dut1.ut1_utc_sec = nan_val;
    CHECK(solver.prepareFrame(utc, bad_dut1, eop1) == AstroStatus::BadInput);

    // Intervalo MJD no positivo
    CHECK(solver.prepareFrame(utc, eop1, eop0) == AstroStatus::BadInput);
}

void testRejectsEopExtrapolation() {
    using namespace degoras::astrometry;

    HorizontalSolver solver(dpot::pointing::sfelSite());
    const auto eop0 = makeEopOct28(); // 2026-10-28 00:00:00 UTC -> MJD 61341.0
    const auto eop1 = makeEopOct29(); // 2026-10-29 00:00:00 UTC -> MJD 61342.0

    // Anterior a eop0.mjd_utc (alpha < 0)
    dpot::common::UtcTime utc_before{};
    utc_before.year = 2026;
    utc_before.month = 10;
    utc_before.day = 27;
    utc_before.hour = 23;
    utc_before.minute = 59;
    utc_before.second = 59.0;
    CHECK(solver.prepareFrame(utc_before, eop0, eop1) == AstroStatus::BadInput);
    CHECK(!solver.isReady());

    // Posterior a eop1.mjd_utc (alpha > 1)
    dpot::common::UtcTime utc_after{};
    utc_after.year = 2026;
    utc_after.month = 10;
    utc_after.day = 29;
    utc_after.hour = 0;
    utc_after.minute = 0;
    utc_after.second = 1.0;
    CHECK(solver.prepareFrame(utc_after, eop0, eop1) == AstroStatus::BadInput);
    CHECK(!solver.isReady());
}

void testPolarisProperMotionConversionCosDec() {
    using namespace degoras::astrometry;

    // Polaris (FK5 907): RA ~ 02h 31m 49.09s (37.95454 deg), Dec ~ +89d 15m 50.8s (+89.26411 deg)
    // Movimiento propio típico: mu_alpha* ~ +44.48 mas/yr, mu_delta ~ -11.85 mas/yr
    // En Fk5Star, pmRa se guarda como d(alpha)/dt = mu_alpha* / cos(dec) en rad/yr.
    const double dec_rad = 89.26411 * kDegToRad;
    const double cos_dec = std::cos(dec_rad);
    CHECK(cos_dec < 0.015); // Factor ~1/77 cerca del polo

    const double expected_mu_ra_mas_yr = 44.48;
    const double expected_mu_dec_mas_yr = -11.85;

    dpot::catalog::Fk5Star polaris_fk5{};
    polaris_fk5.number = 907;
    polaris_fk5.ra = 37.95454 * kDegToRad;
    polaris_fk5.dec = dec_rad;
    polaris_fk5.pmRa = (expected_mu_ra_mas_yr * kArcsecToRad / 1000.0) / cos_dec;
    polaris_fk5.pmDec = expected_mu_dec_mas_yr * kArcsecToRad / 1000.0;

    const CatalogStar converted = fromFk5Star(polaris_fk5);
    CHECK_NEAR(converted.pm_ra_mas_yr, expected_mu_ra_mas_yr, 1e-6);
    CHECK_NEAR(converted.pm_dec_mas_yr, expected_mu_dec_mas_yr, 1e-6);

    // Comprobar que el solver produce posiciones coherentes y detecta la diferencia
    // si por error no se multiplicase por cos(dec) (~77x mayor movimiento propio).
    HorizontalSolver solver(dpot::pointing::sfelSite());
    CHECK(solver.prepareFrame(makeObsTimeOct28(), makeEopOct28(), makeEopOct29()) == AstroStatus::Ok);

    const auto out_correct = solver.catalogToHorizontal(converted);
    CHECK(out_correct.status == AstroStatus::Ok);

    CatalogStar wrong_no_cos = converted;
    wrong_no_cos.pm_ra_mas_yr = polaris_fk5.pmRa * (180.0 / kPi) * 3.6e6; // Sin cos(dec)
    const auto out_wrong = solver.catalogToHorizontal(wrong_no_cos);
    CHECK(out_wrong.status == AstroStatus::Ok);

    // En 26.8 años, el error por omitir cos(dec) en Polaris desplaza el acimut ~1.5"
    // (15 veces por encima de la precisión astrométrica requerida de ~0.1").
    const double diff_az_arcsec = std::fabs(out_correct.coords.azimuth_deg - out_wrong.coords.azimuth_deg) * 3600.0;
    CHECK(diff_az_arcsec > 1.0);
}

void testRefractionStandardVsLocalWeather() {
    using namespace degoras::astrometry;

    const auto site = dpot::pointing::sfelSite();
    const auto utc = makeObsTimeOct28();
    const auto eop0 = makeEopOct28();
    const auto eop1 = makeEopOct29();

    HorizontalSolver solver_std(site);
    CHECK(!solver_std.usesLocalWeather());
    CHECK(solver_std.prepareFrame(utc, eop0, eop1) == AstroStatus::Ok);

    // Estrella baja (~15-25 deg de elevación) para que la refracción sea sensible a P y T
    CatalogStar low_star{};
    low_star.ra_icrs_deg = 270.0;
    low_star.dec_icrs_deg = -25.0;

    const auto res_std = solver_std.catalogToHorizontal(low_star);
    CHECK(res_std.status == AstroStatus::Ok);

    HorizontalSolver solver_wx(site);
    WeatherSample wx{};
    wx.available = true;
    wx.pressure_qfe_hpa = 995.0; // Diferente de 1013.25 hPa
    wx.temperature_c = 25.0;     // Diferente de 15.0 °C
    wx.humidity_pct = 80.0;
    solver_wx.setWeather(wx);
    CHECK(solver_wx.usesLocalWeather());
    CHECK(solver_wx.prepareFrame(utc, eop0, eop1) == AstroStatus::Ok);

    const auto res_wx = solver_wx.catalogToHorizontal(low_star);
    CHECK(res_wx.status == AstroStatus::Ok);

    const double diff_el_arcsec = std::fabs(res_wx.coords.elevation_deg - res_std.coords.elevation_deg) * 3600.0;
    CHECK(diff_el_arcsec > 0.5);
    CHECK(diff_el_arcsec < 60.0);
}

void testInvalidStarInputs() {
    using namespace degoras::astrometry;

    HorizontalSolver solver(dpot::pointing::sfelSite());
    CHECK(solver.prepareFrame(makeObsTimeOct28(), makeEopOct28(), makeEopOct29()) == AstroStatus::Ok);

    CatalogStar bad_dec{};
    bad_dec.ra_icrs_deg = 100.0;
    bad_dec.dec_icrs_deg = 95.0;
    CHECK(solver.catalogToHorizontal(bad_dec).status == AstroStatus::BadInput);

    CatalogStar nan_ra{};
    nan_ra.ra_icrs_deg = std::numeric_limits<double>::quiet_NaN();
    nan_ra.dec_icrs_deg = 10.0;
    CHECK(solver.catalogToHorizontal(nan_ra).status == AstroStatus::BadInput);
}

} // namespace

int main() {
    testRejectsNonFiniteEopAndUninitializedFrame();
    testRejectsEopExtrapolation();
    testPolarisProperMotionConversionCosDec();
    testRefractionStandardVsLocalWeather();
    testInvalidStarInputs();

    std::printf("UT_Astrometry: todos los tests unitarios pasaron correctamente.\n");
    return 0;
}