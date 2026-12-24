// Carga y validación del JSON de calibraciones: test 10 de docs/diseno/calibracion.md §14 y la tabla de §10.2.
// Cada caso de error rompe UNA cosa del JSON de partida y comprueba tres cosas: que se informa del error en la
// ruta esperada, que la cámara rota no se carga y que la otra cámara sí. Ninguna carga lanza.

// C++ INCLUDES
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// THIRD PARTY INCLUDES
#include <nlohmann/json.hpp>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/calibration/calibration.hpp"

using namespace degoras::calibration;
using json = nlohmann::json;

namespace
{

// JSON de partida: la estructura de calibracion.md §10.1 con los textos de las fuentes acortados.
const char* const kBase = R"JSON({
  "schema_version": 1,
  "cameras": {
    "ASI2600MM": {
      "description": "RASA-8 + ASI2600MM Pro (apuntador)",
      "sensor": {
        "width_px": 6248, "height_px": 4176, "pixel_um": 3.76,
        "pattern": { "value": "none", "status": "confirmed", "source": "contexto" }
      },
      "acquisition_flip": "horizontal",
      "mirrored": false,
      "arcsec_per_px": { "value": 1.9325, "sigma": 0.0003, "sigma_kind": "dispersion_1sigma", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "ROA" },
      "roll_deg":      { "value": -0.76, "sigma": 0.09, "sigma_kind": "dispersion_1sigma", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "ROA" },
      "validity": { "status": "provisional", "note": "hasta la calibración del ROA" },
      "default_reference": "sensor_center",
      "reference_points": {}
    },
    "ASI585MC": {
      "description": "SFEL-RX600 + ASI585MC Pro (receptor)",
      "sensor": {
        "width_px": 3840, "height_px": 2160, "pixel_um": 2.9,
        "pattern": { "value": "RGGB", "status": "pending", "source": ".txt" }
      },
      "acquisition_flip": "none",
      "mirrored": false,
      "arcsec_per_px": { "value": 0.0758, "sigma": 0.0003, "sigma_kind": "budget", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "ROA" },
      "roll_deg":      { "value": 1.0, "sigma": 0.2, "sigma_kind": "budget", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "ROA" },
      "validity": { "status": "provisional", "note": "hasta la calibración del ROA" },
      "default_reference": "sensor_center",
      "reference_points": {
        "field_stop":    { "x_px": 1964.5, "y_px": 1159.7, "status": "measured", "measured_on": "2026-10-28",
                           "source": "dpot_spot" },
        "receiver_axis": { "equals": "sensor_center", "status": "assumed", "source": "supuesto del ROA" }
      },
      "cspad": {
        "field_arcsec":  { "value": [73, 73], "sigma": null, "status": "confirmed", "measured_on": "2026-12-16",
                           "source": "ROA" },
        "offset_arcsec": { "daz_cos_el": 0.0, "del": 0.0, "status": "assumed", "source": "centrado por defecto" }
      }
    }
  }
})JSON";

json base() { return json::parse(kBase); }

json& sfel(json& j) { return j["cameras"]["ASI585MC"]; }
json& rasa(json& j) { return j["cameras"]["ASI2600MM"]; }

LoadResult load(const json& j) { return CalibrationSet::load_text(j.dump()); }

bool has_issue(const std::vector<Issue>& v, const std::string& where)
{
    for (const auto& i : v)
        if (i.where == where)
            return true;
    return false;
}

void print_issues(const LoadResult& r)
{
    for (const auto& e : r.errors)
        std::fprintf(stderr, "  error en '%s': %s\n", e.where.c_str(), e.message.c_str());
    for (const auto& w : r.warnings)
        std::fprintf(stderr, "  aviso en '%s': %s\n", w.where.c_str(), w.message.c_str());
}

/// Comprueba una condición del caso `name`; si falla, dice cuál y qué se informó.
void expect(bool ok, const std::string& name, const char* what, const LoadResult& r)
{
    if (!ok)
    {
        std::fprintf(stderr, "CASO '%s': %s\n", name.c_str(), what);
        print_issues(r);
        std::exit(1);
    }
}

/// Error de una cámara: se informa en `where`, la cámara `broken` no se carga y la otra sí.
void expect_camera_error(const LoadResult& r, const std::string& name, const std::string& where,
                         const std::string& broken, const std::string& other)
{
    expect(has_issue(r.errors, where), name, "no se informa del error esperado", r);
    expect(r.set.has_value(), name, "el fichero entero no debería fallar", r);
    expect(r.set->find(broken) == nullptr, name, "la cámara con error no debería cargarse", r);
    expect(r.set->find(other) != nullptr, name, "la otra cámara sí debería cargarse", r);
}

/// Sin errores: las dos cámaras cargan; el aviso esperado (si lo hay) aparece.
void expect_warning_only(const LoadResult& r, const std::string& name, const std::string& where)
{
    expect(r.errors.empty(), name, "no debería haber errores", r);
    expect(r.set.has_value() && r.set->size() == 2, name, "las dos cámaras deberían cargarse", r);
    if (!where.empty())
        expect(has_issue(r.warnings, where), name, "no se informa del aviso esperado", r);
}

// ---------------------------------------------------------------------------------------------------------------------

void test_base_loads_clean()
{
    const LoadResult r = CalibrationSet::load_text(kBase);
    expect(r.errors.empty() && r.warnings.empty(), "base", "el JSON de partida debe cargar sin errores ni avisos", r);
    CHECK(r.set.has_value());
    CHECK(r.set->size() == 2);

    const CameraCalibration* s = r.set->find("ASI585MC");
    CHECK(s != nullptr);
    CHECK(s->camera_id == "ASI585MC");
    CHECK(s->sensor_width_px == 3840 && s->sensor_height_px == 2160);
    CHECK(s->pixel_um.has_value());
    CHECK(s->sensor_pattern == frame_source::PixelFormat::BayerRGGB);
    CHECK(s->pattern_status == ParamStatus::Pending);
    CHECK(s->acquisition_flip == frame_source::FlipMode::None);
    CHECK(!s->mirrored);
    CHECK_NEAR(s->arcsec_per_px.value, 0.0758, 1e-12);
    CHECK_NEAR(*s->arcsec_per_px.sigma, 0.0003, 1e-12);
    CHECK(s->arcsec_per_px.sigma_kind == SigmaKind::Budget);
    CHECK(s->arcsec_per_px.status == ParamStatus::Confirmed);
    CHECK(s->arcsec_per_px.measured_on == "2026-10-28");
    CHECK_NEAR(s->roll_deg.value, 1.0, 1e-12);
    CHECK(s->validity.status == "provisional");
    CHECK(s->default_reference == "sensor_center");
    CHECK(s->reference_points.size() == 2);

    const ReferencePoint& axis = s->reference_points.at("receiver_axis");
    CHECK(axis.equals_sensor_center && !axis.x_px && !axis.y_px);
    CHECK(axis.status == ParamStatus::Assumed);
    CHECK(!axis.measured_on);
    CHECK(axis.usable());
    const ReferencePoint& stop = s->reference_points.at("field_stop");
    CHECK(stop.x_px && stop.y_px && !stop.equals_sensor_center);
    CHECK_NEAR(*stop.x_px, 1964.5, 1e-12);
    CHECK_NEAR(*stop.y_px, 1159.7, 1e-12);
    CHECK(stop.usable());

    CHECK(s->cspad.has_value());
    CHECK_NEAR(s->cspad->field_arcsec[0], 73.0, 1e-12);
    CHECK_NEAR(s->cspad->field_arcsec[1], 73.0, 1e-12);
    CHECK_NEAR(s->cspad->offset_daz_cos_el_arcsec, 0.0, 1e-12);
    CHECK_NEAR(s->cspad->offset_del_arcsec, 0.0, 1e-12);

    const CameraCalibration* a = r.set->find("ASI2600MM");
    CHECK(a != nullptr);
    CHECK(a->sensor_pattern == frame_source::PixelFormat::Mono);
    CHECK(a->acquisition_flip == frame_source::FlipMode::Horizontal);
    CHECK_NEAR(a->arcsec_per_px.value, 1.9325, 1e-12);
    CHECK_NEAR(a->roll_deg.value, -0.76, 1e-12);
    CHECK(a->arcsec_per_px.sigma_kind == SigmaKind::Dispersion1Sigma);
    CHECK(!a->cspad.has_value());

    CHECK(r.set->find("NoExiste") == nullptr);
    CHECK(r.set->find("") == nullptr);
}

// ---------------------------------------------------------------------------------------------------------------------
// Un error cada uno, en la cámara del receptor (calibracion.md §10.2 y los casos de §14, test 10).

struct ErrorCase
{
    const char* name;
    std::function<void(json&)> edit;
    const char* where;
};

void test_one_error_each()
{
    const std::vector<ErrorCase> cases = {
        // Parámetros obligatorios: no hay valores por defecto.
        {"falta roll_deg", [](json& j) { sfel(j).erase("roll_deg"); }, "ASI585MC.roll_deg"},
        {"falta arcsec_per_px", [](json& j) { sfel(j).erase("arcsec_per_px"); }, "ASI585MC.arcsec_per_px"},
        {"falta sensor", [](json& j) { sfel(j).erase("sensor"); }, "ASI585MC.sensor"},
        {"falta acquisition_flip", [](json& j) { sfel(j).erase("acquisition_flip"); }, "ASI585MC.acquisition_flip"},
        {"falta mirrored", [](json& j) { sfel(j).erase("mirrored"); }, "ASI585MC.mirrored"},
        {"mirrored no es booleano", [](json& j) { sfel(j)["mirrored"] = "no"; }, "ASI585MC.mirrored"},
        {"falta el patrón del sensor", [](json& j) { sfel(j)["sensor"].erase("pattern"); },
         "ASI585MC.sensor.pattern"},
        // Valores fuera de rango o no válidos.
        {"escala cero", [](json& j) { sfel(j)["arcsec_per_px"]["value"] = 0.0; }, "ASI585MC.arcsec_per_px.value"},
        {"escala negativa", [](json& j) { sfel(j)["arcsec_per_px"]["value"] = -0.0758; },
         "ASI585MC.arcsec_per_px.value"},
        {"escala no numérica", [](json& j) { sfel(j)["arcsec_per_px"]["value"] = "0.0758"; },
         "ASI585MC.arcsec_per_px.value"},
        {"escala no finita (NaN)", [](json& j) { sfel(j)["arcsec_per_px"]["value"] = std::nan(""); },
         "ASI585MC.arcsec_per_px.value"},
        {"sigma negativa", [](json& j) { sfel(j)["roll_deg"]["sigma"] = -0.2; }, "ASI585MC.roll_deg.sigma"},
        {"anchura del sensor cero", [](json& j) { sfel(j)["sensor"]["width_px"] = 0; }, "ASI585MC.sensor.width_px"},
        {"altura del sensor negativa", [](json& j) { sfel(j)["sensor"]["height_px"] = -5; },
         "ASI585MC.sensor.height_px"},
        {"anchura del sensor no entera", [](json& j) { sfel(j)["sensor"]["width_px"] = 3840.5; },
         "ASI585MC.sensor.width_px"},
        // sigma y sigma_kind van juntas.
        {"sigma sin sigma_kind", [](json& j) { sfel(j)["roll_deg"].erase("sigma_kind"); },
         "ASI585MC.roll_deg.sigma_kind"},
        {"sigma_kind fuera de la lista", [](json& j) { sfel(j)["roll_deg"]["sigma_kind"] = "3sigma"; },
         "ASI585MC.roll_deg.sigma_kind"},
        {"sigma_kind con sigma null", [](json& j) { sfel(j)["roll_deg"]["sigma"] = nullptr; },
         "ASI585MC.roll_deg.sigma_kind"},
        // Fuente y fecha.
        {"valor sin source", [](json& j) { sfel(j)["roll_deg"].erase("source"); }, "ASI585MC.roll_deg.source"},
        {"source vacío", [](json& j) { sfel(j)["roll_deg"]["source"] = ""; }, "ASI585MC.roll_deg.source"},
        {"fecha mal escrita", [](json& j) { sfel(j)["roll_deg"]["measured_on"] = "28/10/2026"; },
         "ASI585MC.roll_deg.measured_on"},
        {"fecha que no existe", [](json& j) { sfel(j)["roll_deg"]["measured_on"] = "2026-02-30"; },
         "ASI585MC.roll_deg.measured_on"},
        // Listas cerradas.
        {"validity.status fuera de la lista", [](json& j) { sfel(j)["validity"]["status"] = "draft"; },
         "ASI585MC.validity.status"},
        {"acquisition_flip fuera de la lista", [](json& j) { sfel(j)["acquisition_flip"] = "diagonal"; },
         "ASI585MC.acquisition_flip"},
        {"status fuera de la lista", [](json& j) { sfel(j)["roll_deg"]["status"] = "maybe"; },
         "ASI585MC.roll_deg.status"},
        {"pattern.value fuera de la lista", [](json& j) { sfel(j)["sensor"]["pattern"]["value"] = "RGBW"; },
         "ASI585MC.sensor.pattern.value"},
        {"parámetro físico unknown", [](json& j) { sfel(j)["roll_deg"]["status"] = "unknown"; },
         "ASI585MC.roll_deg.status"},
        // Puntos de referencia.
        {"default_reference que no existe", [](json& j) { sfel(j)["default_reference"] = "diafragma"; },
         "ASI585MC.default_reference"},
        {"nombre reservado sensor_center",
         [](json& j) {
             sfel(j)["reference_points"]["sensor_center"] = {{"x_px", 1.0}, {"y_px", 2.0}, {"status", "measured"},
                                                             {"measured_on", "2026-10-28"}, {"source", "x"}};
         },
         "ASI585MC.reference_points.sensor_center"},
        {"nombre reservado frame_center",
         [](json& j) {
             sfel(j)["reference_points"]["frame_center"] = {{"x_px", 1.0}, {"y_px", 2.0}, {"status", "measured"},
                                                            {"measured_on", "2026-10-28"}, {"source", "x"}};
         },
         "ASI585MC.reference_points.frame_center"},
        {"receiver_axis con coordenadas y equals",
         [](json& j) {
             sfel(j)["reference_points"]["receiver_axis"]["x_px"] = 1919.5;
             sfel(j)["reference_points"]["receiver_axis"]["y_px"] = 1079.5;
         },
         "ASI585MC.reference_points.receiver_axis"},
        {"equals distinto de sensor_center",
         [](json& j) { sfel(j)["reference_points"]["receiver_axis"]["equals"] = "frame_center"; },
         "ASI585MC.reference_points.receiver_axis.equals"},
        {"punto unknown con equals",
         [](json& j) { sfel(j)["reference_points"]["receiver_axis"]["status"] = "unknown"; },
         "ASI585MC.reference_points.receiver_axis"},
        {"punto unknown con coordenadas",
         [](json& j) {
             sfel(j)["reference_points"]["field_stop"]["status"] = "unknown";
             sfel(j)["reference_points"]["field_stop"].erase("measured_on");
         },
         "ASI585MC.reference_points.field_stop"},
        {"punto sin coordenadas ni equals",
         [](json& j) { sfel(j)["reference_points"]["receiver_axis"].erase("equals"); },
         "ASI585MC.reference_points.receiver_axis"},
        {"punto con solo x_px", [](json& j) { sfel(j)["reference_points"]["field_stop"].erase("y_px"); },
         "ASI585MC.reference_points.field_stop.y_px"},
        // Bloque cspad (calibracion.md §4.4).
        {"cspad.field_arcsec con un valor cero",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["value"] = {73, 0}; },
         "ASI585MC.cspad.field_arcsec.value"},
        {"cspad.field_arcsec con un valor negativo",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["value"] = {-73, 73}; },
         "ASI585MC.cspad.field_arcsec.value"},
        {"cspad.field_arcsec con NaN",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["value"] = {std::nan(""), 73}; },
         "ASI585MC.cspad.field_arcsec.value"},
        {"cspad.field_arcsec con un solo valor",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["value"] = {73}; }, "ASI585MC.cspad.field_arcsec.value"},
        {"cspad.offset_arcsec no numérico",
         [](json& j) { sfel(j)["cspad"]["offset_arcsec"]["daz_cos_el"] = "cinco"; },
         "ASI585MC.cspad.offset_arcsec.daz_cos_el"},
        {"cspad.offset_arcsec con NaN",
         [](json& j) { sfel(j)["cspad"]["offset_arcsec"]["del"] = std::nan(""); },
         "ASI585MC.cspad.offset_arcsec.del"},
        {"cspad.offset_arcsec con fecha mal formada",
         [](json& j) { sfel(j)["cspad"]["offset_arcsec"]["measured_on"] = "16/12/2026"; },
         "ASI585MC.cspad.offset_arcsec.measured_on"},
        {"cspad.field_arcsec con sigma no numérica",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["sigma"] = "poca"; },
         "ASI585MC.cspad.field_arcsec.sigma"},
        {"cspad.field_arcsec con sigma negativa",
         [](json& j) { sfel(j)["cspad"]["field_arcsec"]["sigma"] = -1.0; },
         "ASI585MC.cspad.field_arcsec.sigma"},
    };

    for (const auto& c : cases)
    {
        json j = base();
        c.edit(j);
        const LoadResult r = load(j);
        expect_camera_error(r, c.name, c.where, "ASI585MC", "ASI2600MM");
    }

    // Lo mismo en la otra cámara: el error de una no depende de cuál sea.
    {
        json j = base();
        rasa(j)["roll_deg"].erase("sigma_kind");
        const LoadResult r = load(j);
        expect_camera_error(r, "error en la RASA", "ASI2600MM.roll_deg.sigma_kind", "ASI2600MM", "ASI585MC");
    }
}

// Un número fuera del rango de double (1e999 sería infinito) no es un JSON aceptable para el analizador: se rechaza el
// fichero entero en vez de cargar un infinito. Va en el texto porque dump() escribiría null.
void test_infinite_number_in_text()
{
    std::string text = base().dump();
    const std::string from = "\"daz_cos_el\":0.0";
    const auto pos = text.find(from);
    CHECK(pos != std::string::npos);
    text.replace(pos, from.size(), "\"daz_cos_el\":1e999");
    const LoadResult r = CalibrationSet::load_text(text);
    expect(has_issue(r.errors, "$") && !r.set.has_value(), "offset infinito", "debería rechazarse el fichero", r);
}

// ---------------------------------------------------------------------------------------------------------------------
// Errores de todo el fichero.

void test_file_level_errors()
{
    {   // JSON mal formado
        const LoadResult r = CalibrationSet::load_text("{ \"schema_version\": 1, ");
        expect(has_issue(r.errors, "$") && !r.set.has_value(), "JSON mal formado", "falta el error o hay conjunto", r);
    }
    {   // schema_version ausente
        json j = base();
        j.erase("schema_version");
        const LoadResult r = load(j);
        expect(has_issue(r.errors, "schema_version") && !r.set.has_value(), "sin schema_version", "?", r);
    }
    {   // versión mayor ajena
        json j = base();
        j["schema_version"] = 2;
        const LoadResult r = load(j);
        expect(has_issue(r.errors, "schema_version") && !r.set.has_value(), "schema_version 2", "?", r);
    }
    {   // versión que no es un número
        json j = base();
        j["schema_version"] = "1";
        const LoadResult r = load(j);
        expect(has_issue(r.errors, "schema_version") && !r.set.has_value(), "schema_version texto", "?", r);
    }
    {   // sin diccionario de cámaras
        json j = base();
        j.erase("cameras");
        const LoadResult r = load(j);
        expect(has_issue(r.errors, "cameras") && !r.set.has_value(), "sin cameras", "?", r);
    }
    {   // cameras no es un objeto
        json j = base();
        j["cameras"] = json::array();
        const LoadResult r = load(j);
        expect(has_issue(r.errors, "cameras") && !r.set.has_value(), "cameras es una lista", "?", r);
    }
    {   // la raíz no es un objeto
        const LoadResult r = CalibrationSet::load_text("[1, 2, 3]");
        expect(has_issue(r.errors, "$") && !r.set.has_value(), "raíz lista", "?", r);
    }
    {   // una cámara que no es un objeto: se descarta, la otra carga
        json j = base();
        j["cameras"]["ASI585MC"] = 5;
        const LoadResult r = load(j);
        expect_camera_error(r, "cámara que no es un objeto", "ASI585MC", "ASI585MC", "ASI2600MM");
    }
}

void test_repeated_camera_id()
{
    // Dos entradas con el mismo camera_id: nlohmann se queda con la última sin avisar, así que se detecta al leer.
    std::string text = base().dump();
    const std::string key = "\"ASI585MC\":";
    const auto pos = text.find(key);
    CHECK(pos != std::string::npos);
    const std::string extra = key + "{},";
    text.insert(pos, extra);   // la entrada vacía va antes de la buena
    const LoadResult r = CalibrationSet::load_text(text);
    expect_camera_error(r, "camera_id repetido", "ASI585MC", "ASI585MC", "ASI2600MM");
    expect(has_issue(r.errors, "ASI585MC"), "camera_id repetido", "falta el error del identificador", r);
}

// ---------------------------------------------------------------------------------------------------------------------
// Un JSON con varios errores informa de todos, de las dos cámaras.

void test_all_errors_reported()
{
    json j = base();
    sfel(j)["roll_deg"].erase("source");                 // 1
    sfel(j)["arcsec_per_px"]["value"] = 0.0;             // 2
    sfel(j).erase("mirrored");                           // 3
    sfel(j)["reference_points"]["receiver_axis"]["x_px"] = 1.0;   // 4 (con equals)
    sfel(j)["roll_deg"]["measured_on"] = "ayer";         // 5
    rasa(j)["sensor"]["width_px"] = -1;                  // 6 (la otra cámara)
    rasa(j)["acquisition_flip"] = "x";                   // 7
    const LoadResult r = load(j);

    CHECK(r.set.has_value());
    CHECK(r.set->size() == 0);   // las dos tienen errores: ninguna se carga
    for (const char* where : {"ASI585MC.roll_deg.source", "ASI585MC.arcsec_per_px.value", "ASI585MC.mirrored",
                              "ASI585MC.reference_points.receiver_axis", "ASI585MC.roll_deg.measured_on",
                              "ASI2600MM.sensor.width_px", "ASI2600MM.acquisition_flip"})
        expect(has_issue(r.errors, where), where, "no se informa de este error", r);
    CHECK(r.errors.size() == 7);
}

// ---------------------------------------------------------------------------------------------------------------------
// Casos que cargan, con aviso o sin él.

void test_warnings_without_error()
{
    struct WarnCase
    {
        const char* name;
        std::function<void(json&)> edit;
        const char* where;
    };
    const std::vector<WarnCase> cases = {
        {"confirmed sin measured_on", [](json& j) { sfel(j)["roll_deg"].erase("measured_on"); },
         "ASI585MC.roll_deg.measured_on"},
        {"confirmed con measured_on null", [](json& j) { sfel(j)["roll_deg"]["measured_on"] = nullptr; },
         "ASI585MC.roll_deg.measured_on"},
        {"measured sin measured_on", [](json& j) { sfel(j)["reference_points"]["field_stop"].erase("measured_on"); },
         "ASI585MC.reference_points.field_stop.measured_on"},
        {"sin validity", [](json& j) { sfel(j).erase("validity"); }, "ASI585MC.validity"},
        {"clave desconocida en la cámara", [](json& j) { sfel(j)["roll_dg"] = 1.0; }, "ASI585MC.roll_dg"},
        {"clave desconocida en un parámetro", [](json& j) { sfel(j)["roll_deg"]["units"] = "deg"; },
         "ASI585MC.roll_deg.units"},
        {"clave desconocida en la raíz", [](json& j) { j["notas"] = "x"; }, "notas"},
        {"giro mayor de 10°", [](json& j) { sfel(j)["roll_deg"]["value"] = 15.0; }, "ASI585MC.roll_deg.value"},
        {"giro negativo mayor de 10°", [](json& j) { sfel(j)["roll_deg"]["value"] = -12.0; },
         "ASI585MC.roll_deg.value"},
        {"punto fuera del sensor", [](json& j) { sfel(j)["reference_points"]["field_stop"]["x_px"] = 99999.0; },
         "ASI585MC.reference_points.field_stop"},
        {"sin default_reference", [](json& j) { sfel(j).erase("default_reference"); }, "ASI585MC.default_reference"},
        {"default_reference sin posición (unknown)",
         [](json& j) {
             sfel(j)["reference_points"]["field_stop"] = {{"status", "unknown"}, {"source", "sin medir"}};
             sfel(j)["default_reference"] = "field_stop";
         },
         "ASI585MC.default_reference"},
        {"punto justo fuera del borde izquierdo (x = -0,6)",
         [](json& j) { sfel(j)["reference_points"]["field_stop"]["x_px"] = -0.6; },
         "ASI585MC.reference_points.field_stop"},
        {"punto justo fuera del borde derecho (x = W - 0,4)",
         [](json& j) { sfel(j)["reference_points"]["field_stop"]["x_px"] = 3839.6; },
         "ASI585MC.reference_points.field_stop"},
        {"punto justo fuera del borde inferior (y = H - 0,4)",
         [](json& j) { sfel(j)["reference_points"]["field_stop"]["y_px"] = 2159.6; },
         "ASI585MC.reference_points.field_stop"},
        {"cspad en la RASA", [](json& j) { rasa(j)["cspad"] = sfel(j)["cspad"]; }, "ASI2600MM.cspad"},
        {"pixel_um mal", [](json& j) { sfel(j)["sensor"]["pixel_um"] = "grande"; }, "ASI585MC.sensor.pixel_um"},
    };
    for (const auto& c : cases)
    {
        json j = base();
        c.edit(j);
        expect_warning_only(load(j), c.name, c.where);
    }

    // El borde del sensor está en -0,5 y W-0,5 / H-0,5 (centro de píxel, §4): justo en el borde no hay aviso.
    {
        json j = base();
        sfel(j)["reference_points"]["field_stop"]["x_px"] = -0.5;
        sfel(j)["reference_points"]["field_stop"]["y_px"] = 2159.5;
        const LoadResult r = load(j);
        expect_warning_only(r, "puntos justo en el borde del sensor", "");
        CHECK(r.warnings.empty());
    }
    // El cspad de la RASA se ignora: la cámara carga sin él.
    {
        json j = base();
        rasa(j)["cspad"] = sfel(j)["cspad"];
        const LoadResult r = load(j);
        CHECK(!r.set->find("ASI2600MM")->cspad.has_value());
        CHECK(r.set->find("ASI585MC")->cspad.has_value());
    }
    // Un cspad de la RASA con valores absurdos tampoco da error: se ignora entero.
    {
        json j = base();
        rasa(j)["cspad"] = {{"field_arcsec", {{"value", {0, -1}}}}};
        expect_warning_only(load(j), "cspad absurdo en la RASA", "ASI2600MM.cspad");
    }
    // Sin avisos: assumed y unknown sin measured_on, pending sin measured_on, sigma desconocida.
    {
        json j = base();
        sfel(j)["roll_deg"]["sigma"] = nullptr;
        sfel(j)["roll_deg"].erase("sigma_kind");
        sfel(j)["reference_points"]["manual"] = {{"status", "unknown"}, {"source", "sin medir"}};
        const LoadResult r = load(j);
        expect(r.errors.empty() && r.warnings.empty(), "sin avisos", "no debería haber avisos ni errores", r);
        const CameraCalibration* s = r.set->find("ASI585MC");
        CHECK(!s->roll_deg.sigma && !s->roll_deg.sigma_kind);
    }
    // Un campo repetido que no es un camera_id: aviso, y vale el último.
    {
        std::string text = base().dump();
        text.insert(1, "\"schema_version\":1,");   // tras la llave de apertura: la clave aparece dos veces
        const LoadResult r = CalibrationSet::load_text(text);
        expect(r.errors.empty() && has_issue(r.warnings, "schema_version"), "clave repetida", "?", r);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// receiver_axis y la referencia por defecto.

void test_receiver_axis()
{
    {   // assumed con equals: carga y es utilizable
        const LoadResult r = CalibrationSet::load_text(kBase);
        const ReferencePoint& axis = r.set->find("ASI585MC")->reference_points.at("receiver_axis");
        CHECK(axis.status == ParamStatus::Assumed && axis.equals_sensor_center && axis.usable());
    }
    {   // assumed con coordenadas: también utilizable
        json j = base();
        auto& axis = sfel(j)["reference_points"]["receiver_axis"];
        axis.erase("equals");
        axis["x_px"] = 1919.5;
        axis["y_px"] = 1079.5;
        const LoadResult r = load(j);
        CHECK(r.errors.empty());
        const ReferencePoint& p = r.set->find("ASI585MC")->reference_points.at("receiver_axis");
        CHECK(p.usable() && !p.equals_sensor_center);
    }
    {   // unknown (sin coordenadas ni equals): carga, pero no es utilizable
        json j = base();
        auto& axis = sfel(j)["reference_points"]["receiver_axis"];
        axis.erase("equals");
        axis["status"] = "unknown";
        const LoadResult r = load(j);
        CHECK(r.errors.empty());
        CHECK(r.set->find("ASI585MC") != nullptr);
        const ReferencePoint& p = r.set->find("ASI585MC")->reference_points.at("receiver_axis");
        CHECK(p.status == ParamStatus::Unknown && !p.usable());
        CHECK(r.set->find("ASI585MC")->cspad.has_value());   // el bloque cspad se sigue cargando
    }
    {   // default_reference puede ser un punto del JSON
        json j = base();
        sfel(j)["default_reference"] = "receiver_axis";
        const LoadResult r = load(j);
        CHECK(r.errors.empty());
        CHECK(r.set->find("ASI585MC")->default_reference == "receiver_axis");
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Bloque cspad (calibracion.md §4.4, test 10).

void test_cspad()
{
    {   // el offset del JSON se lee tal cual
        json j = base();
        sfel(j)["cspad"]["offset_arcsec"]["daz_cos_el"] = 5.0;
        sfel(j)["cspad"]["offset_arcsec"]["del"] = -3.0;
        const LoadResult r = load(j);
        CHECK(r.errors.empty() && r.warnings.empty());
        const CSpad& c = *r.set->find("ASI585MC")->cspad;
        CHECK_NEAR(c.offset_daz_cos_el_arcsec, 5.0, 1e-12);
        CHECK_NEAR(c.offset_del_arcsec, -3.0, 1e-12);
        CHECK(c.offset_status == ParamStatus::Assumed);
    }
    {   // sin offset_arcsec: por defecto (0, 0)
        json j = base();
        sfel(j)["cspad"].erase("offset_arcsec");
        const LoadResult r = load(j);
        CHECK(r.errors.empty());
        const CSpad& c = *r.set->find("ASI585MC")->cspad;
        CHECK_NEAR(c.offset_daz_cos_el_arcsec, 0.0, 1e-12);
        CHECK_NEAR(c.offset_del_arcsec, 0.0, 1e-12);
    }
    {   // sin field_arcsec: error de esa cámara
        json j = base();
        sfel(j)["cspad"].erase("field_arcsec");
        expect_camera_error(load(j), "cspad sin field_arcsec", "ASI585MC.cspad.field_arcsec", "ASI585MC",
                            "ASI2600MM");
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Ninguna entrada hace lanzar a la carga.

void test_never_throws()
{
    const std::vector<std::string> texts = {
        "", " ", "null", "true", "123", "\"texto\"", "[]", "{}", "{", "}", "{\"a\":", "{\"schema_version\":1}",
        "{\"schema_version\":1,\"cameras\":{}}", "{\"schema_version\":1,\"cameras\":null}",
        "{\"schema_version\":1,\"cameras\":{\"X\":null}}", "{\"schema_version\":1,\"cameras\":{\"\":{}}}",
        "{\"schema_version\":1,\"cameras\":{\"X\":{\"sensor\":[]}}}", "\xEF\xBB\xBF", "\xFF\xFE\x00\x01",
        std::string("{\"schema_version\":1,\"cameras\":{\"X\":{\"sensor\":{\"width_px\":1e400}}}}"),
        std::string(2000, '[') + std::string(2000, ']'),
    };
    for (const auto& t : texts)
        (void)CalibrationSet::load_text(t);   // basta con que vuelva: ninguna entrada puede lanzar ni abortar

    const LoadResult empty = CalibrationSet::load_text("{\"schema_version\":1,\"cameras\":{}}");
    CHECK(empty.errors.empty());
    CHECK(has_issue(empty.warnings, "cameras"));   // sin cámaras: aviso
    CHECK(empty.set.has_value() && empty.set->size() == 0);

    const LoadResult null_camera = CalibrationSet::load_text("{\"schema_version\":1,\"cameras\":{\"X\":null}}");
    CHECK(has_issue(null_camera.errors, "X"));
    CHECK(null_camera.set.has_value() && null_camera.set->find("X") == nullptr);

    const LoadResult garbage = CalibrationSet::load_text(std::string("\xFF\xFE\x00\x01", 4));
    CHECK(!garbage.set.has_value() && has_issue(garbage.errors, "$"));

    // Un BOM de UTF-8 delante no impide cargar.
    const LoadResult bom = CalibrationSet::load_text(std::string("\xEF\xBB\xBF") + kBase);
    CHECK(bom.errors.empty() && bom.set.has_value() && bom.set->size() == 2);
}

void test_load_file_errors()
{
    {   // fichero que no existe
        const LoadResult r = CalibrationSet::load_file("no_existe/calibration.json");
        CHECK(!r.set.has_value());
        CHECK(has_issue(r.errors, "no_existe/calibration.json"));
    }
    {   // una carpeta no es un fichero
        const LoadResult r = CalibrationSet::load_file(".");
        CHECK(!r.set.has_value());
        CHECK(r.errors.size() == 1);
    }
}

} // namespace

int main()
{
    test_base_loads_clean();
    test_one_error_each();
    test_infinite_number_in_text();
    test_file_level_errors();
    test_repeated_camera_id();
    test_all_errors_reported();
    test_warnings_without_error();
    test_receiver_axis();
    test_cspad();
    test_never_throws();
    test_load_file_errors();
    std::puts("UT_CalibrationLoad: OK");
    return 0;
}
