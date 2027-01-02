// El fichero config/calibration.json del repositorio carga sin errores ni avisos.
// La ruta (relativa a la raíz del repositorio) llega de CMake en CALIBRATION_JSON_PATH.

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/calibration/calibration.hpp"

using namespace degoras::calibration;

int main()
{
    // El fichero está versionado: si falta, load_file informa del error y el test falla (no se salta).
    const LoadResult r = CalibrationSet::load_file(CALIBRATION_JSON_PATH);
    for (const auto& e : r.errors)
        std::fprintf(stderr, "error en '%s': %s\n", e.where.c_str(), e.message.c_str());
    for (const auto& w : r.warnings)
        std::fprintf(stderr, "aviso en '%s': %s\n", w.where.c_str(), w.message.c_str());
    CHECK(r.errors.empty());
    CHECK(r.warnings.empty());
    CHECK(r.set.has_value());
    CHECK(r.set->size() == 2);

    // Las dos cámaras del proyecto, con los valores de calibracion.md §3.
    const CameraCalibration* rasa = r.set->find("ASI2600MM");
    const CameraCalibration* sfel = r.set->find("ASI585MC");
    CHECK(rasa != nullptr && sfel != nullptr);
    CHECK(rasa->sensor_width_px == 6248 && rasa->sensor_height_px == 4176);
    CHECK(sfel->sensor_width_px == 3840 && sfel->sensor_height_px == 2160);
    CHECK_NEAR(rasa->arcsec_per_px.value, 1.9325, 1e-12);
    CHECK_NEAR(sfel->arcsec_per_px.value, 0.0758, 1e-12);
    CHECK_NEAR(rasa->roll_deg.value, -0.76, 1e-12);
    CHECK_NEAR(sfel->roll_deg.value, 1.0, 1e-12);

    // El C-SPAD solo está en el receptor, y su eje es el supuesto del ROA.
    CHECK(!rasa->cspad.has_value());
    CHECK(sfel->cspad.has_value());
    CHECK_NEAR(sfel->cspad->field_arcsec[0], 73.0, 1e-12);
    CHECK_NEAR(sfel->cspad->field_arcsec[1], 73.0, 1e-12);
    CHECK(sfel->reference_points.at("receiver_axis").status == ParamStatus::Assumed);
    CHECK(sfel->reference_points.at("receiver_axis").usable());

    std::puts("UT_CalibrationConfigFile: OK");
    return 0;
}
