// Cota de la incertidumbre de la calibración (calibracion.md §9, test 11 de §14).

// C++ INCLUDES
#include <cmath>
#include <cstdio>
#include <limits>

// PROJECT INCLUDES
#include "calibration_test_support.hpp"

using namespace cal_test;

namespace
{

/// Tolerancia del 1 % del valor de la tabla de §9.2 más media unidad de su último decimal (la tabla está redondeada).
void check_total(double got, double table, double last_digit)
{
    CHECK_NEAR(got, table, 0.01 * table + 0.5 * last_digit);
}

void test_table()
{
    const CalibrationSet set = load_config();
    const CameraCalibration* sfel = set.find("ASI585MC");
    const CameraCalibration* rasa = set.find("ASI2600MM");
    CHECK(sfel && rasa);
    // |d| y total de §9.2.
    check_total(calibration_bound(*sfel, 8.576).sigma_arcsec, 0.045, 0.001);
    check_total(calibration_bound(*sfel, 166.929).sigma_arcsec, 0.881, 0.001);
    check_total(calibration_bound(*rasa, 746.977).sigma_arcsec, 1.179, 0.001);
    check_total(calibration_bound(*rasa, 193.250).sigma_arcsec, 0.305, 0.001);
    check_total(calibration_bound(*rasa, 7260.109).sigma_arcsec, 11.460, 0.001);
    // Relativo: 0,53 % en el SFEL y 0,158 % en la RASA.
    CHECK_NEAR(calibration_bound(*sfel, 100.0).sigma_arcsec / 100.0, 0.0053, 0.0053 * 0.01);
    CHECK_NEAR(calibration_bound(*rasa, 100.0).sigma_arcsec / 100.0, 0.00158, 0.00158 * 0.01);
    // El signo del desvío no cuenta, y es lineal en |d|.
    CHECK_NEAR(calibration_bound(*sfel, -50.0).sigma_arcsec, calibration_bound(*sfel, 50.0).sigma_arcsec, 0.0);
    CHECK_NEAR(calibration_bound(*sfel, 100.0).sigma_arcsec, 2.0 * calibration_bound(*sfel, 50.0).sigma_arcsec, 1e-12);
    CHECK_NEAR(calibration_bound(*sfel, 0.0).sigma_arcsec, 0.0, 0.0);
    // Los dos términos por separado (§9.1) en el SFEL, a 8,576″.
    const double giro = 8.576 * 0.2 * 3.14159265358979323846 / 180.0;
    const double escala = 8.576 * 0.0003 / 0.0758;
    CHECK_NEAR(giro, 0.030, 0.0005);
    CHECK_NEAR(escala, 0.034, 0.0005);
    CHECK_NEAR(calibration_bound(*sfel, 8.576).sigma_arcsec, std::sqrt(giro * giro + escala * escala), 1e-12);
}

void test_flags()
{
    const CalibrationSet set = load_config();
    const CalibrationBound rasa = calibration_bound(*set.find("ASI2600MM"), 100.0);
    CHECK(rasa.complete && rasa.statistical);       // σ de dispersión: 1σ estadística
    const CalibrationBound sfel = calibration_bound(*set.find("ASI585MC"), 100.0);
    CHECK(sfel.complete && !sfel.statistical);      // σ de presupuesto
}

void test_missing_sigma()
{
    // sigma null (y sin sigma_kind): la cota es solo inferior y nunca estadística.
    const CalibrationSet set = load_config([](json& j) {
        auto& roll = j["cameras"]["ASI2600MM"]["roll_deg"];
        roll["sigma"] = nullptr;
        roll.erase("sigma_kind");
    });
    const CameraCalibration* rasa = set.find("ASI2600MM");
    const CalibrationBound b = calibration_bound(*rasa, 746.977);
    CHECK(!b.complete && !b.statistical);
    CHECK_NEAR(b.sigma_arcsec, 746.977 * 0.0003 / 1.9325, 1e-12);   // solo el término de escala
    CHECK(b.sigma_arcsec < calibration_bound(*load_config().find("ASI2600MM"), 746.977).sigma_arcsec);
    // Sin ninguna sigma: 0 y también incompleta.
    const CalibrationSet none = load_config([](json& j) {
        for (const char* p : {"roll_deg", "arcsec_per_px"})
        {
            auto& param = j["cameras"]["ASI585MC"][p];
            param["sigma"] = nullptr;
            param.erase("sigma_kind");
        }
    });
    const CalibrationBound n = calibration_bound(*none.find("ASI585MC"), 10.0);
    CHECK(!n.complete && !n.statistical);
    CHECK_NEAR(n.sigma_arcsec, 0.0, 0.0);
}

void test_robust()
{
    const CalibrationSet set = load_config();
    const CameraCalibration* c = set.find("ASI585MC");
    for (const double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
    {
        const CalibrationBound b = calibration_bound(*c, bad);
        CHECK(std::isnan(b.sigma_arcsec) && !b.complete && !b.statistical);
    }
    // Una calibración vacía (escala 0) tampoco lanza ni da un valor falso.
    const CalibrationBound e = calibration_bound(CameraCalibration{}, 10.0);
    CHECK(std::isnan(e.sigma_arcsec) && !e.complete);
}

}   // namespace

int main()
{
    test_table();
    test_flags();
    test_missing_sigma();
    test_robust();
    std::puts("UT_CalibrationBound: OK");
    return 0;
}
