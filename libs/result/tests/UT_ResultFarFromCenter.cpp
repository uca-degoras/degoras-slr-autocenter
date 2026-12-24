// Aviso «lejos del centro» (contrato_salida.md §3, calibracion.md §8.4): función pura del desvío y del umbral.

// C++ INCLUDES
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "degoras/result/far_from_center.hpp"
#include "example_frame.hpp"

using namespace result_test;

namespace
{

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

cal::Deviation with_sky(double daz_cos_el, double del)
{
    cal::Deviation d;
    cal::SkyOffset s;
    s.dAzCosEl_arcsec = daz_cos_el;
    s.dEl_arcsec = del;
    s.daz_reason = cal::DazReason::ElevationUnavailable;
    d.sky = s;
    return d;
}

void test_threshold()
{
    // |d| = 5 exacto (3-4-5): la comparación es estricta.
    CHECK(!far_from_center(with_sky(3.0, 4.0), 5.0));
    CHECK(far_from_center(with_sky(3.0, 4.0), 4.999));
    CHECK(!far_from_center(with_sky(3.0, 4.0), 5.001));
    // Los dos ejes cuentan, con cualquier signo.
    CHECK(far_from_center(with_sky(-84.9, -84.9), kDefaultFarFromCenterThresholdArcsec));   // 120,06″
    CHECK(!far_from_center(with_sky(-84.8, 84.8), kDefaultFarFromCenterThresholdArcsec));   // 119,92″
    CHECK(far_from_center(with_sky(0.0, -121.0), kDefaultFarFromCenterThresholdArcsec));
    CHECK(far_from_center(with_sky(121.0, 0.0), kDefaultFarFromCenterThresholdArcsec));
    CHECK(!far_from_center(with_sky(0.0, 0.0), kDefaultFarFromCenterThresholdArcsec));
    // Con el desvío del ejemplo de §4 (|d| ~ 28,6″) no salta.
    CHECK(!far_from_center(with_sky(-23.75, -15.97), kDefaultFarFromCenterThresholdArcsec));
    // El umbral inicial del contrato.
    CHECK(kDefaultFarFromCenterThresholdArcsec == 120.0);
}

void test_not_evaluated()
{
    const double big = 1.0e6;
    // Sin sky: no se evalúa. Aunque los píxeles sean enormes, solo cuentan los arcsec ya calculados.
    cal::Deviation no_sky;
    no_sky.dx_px = big;
    no_sky.dy_px = big;
    CHECK(!far_from_center(no_sky, 1.0));
    // Falta una de las dos componentes.
    cal::Deviation half = with_sky(big, big);
    half.sky->dEl_arcsec.reset();
    CHECK(!far_from_center(half, 1.0));
    half = with_sky(big, big);
    half.sky->dAzCosEl_arcsec.reset();
    CHECK(!far_from_center(half, 1.0));
    // Valores o umbral no finitos, o umbral no positivo.
    CHECK(!far_from_center(with_sky(kNaN, 10.0), 1.0));
    CHECK(!far_from_center(with_sky(kInf, 10.0), 1.0));
    CHECK(!far_from_center(with_sky(100.0, 100.0), kNaN));
    CHECK(!far_from_center(with_sky(100.0, 100.0), kInf));
    CHECK(!far_from_center(with_sky(100.0, 100.0), 0.0));
    CHECK(!far_from_center(with_sky(100.0, 100.0), -5.0));
}

void test_mark()
{
    {   // Lejos: marca el vector, añade un aviso con las dos cifras y el JSON lo refleja.
        FrameResult r = nominal();
        r.warnings.push_back("previo");
        CHECK(mark_far_from_center(*r.vector, r.warnings, with_sky(100.0, 100.0), kDefaultFarFromCenterThresholdArcsec));
        CHECK(r.vector->far_from_center);
        CHECK(r.warnings.size() == 2 && r.warnings[0] == "previo");
        CHECK(r.warnings[1].find("lejos del centro") != std::string::npos);
        CHECK(r.warnings[1].find("141.4") != std::string::npos && r.warnings[1].find("120.0") != std::string::npos);
        const json j = serialize(r);
        CHECK(j["vector"]["far_from_center"] == true);
        CHECK(j["warnings"].size() == 2 && j["warnings"][1] == r.warnings[1]);
    }
    {   // Cerca: no marca y no añade nada. Un valor anterior verdadero se corrige.
        FrameResult r = nominal();
        r.vector->far_from_center = true;
        CHECK(!mark_far_from_center(*r.vector, r.warnings, with_sky(-23.75, -15.97), kDefaultFarFromCenterThresholdArcsec));
        CHECK(!r.vector->far_from_center && r.warnings.empty());
        CHECK(serialize(r)["vector"]["far_from_center"] == false);
    }
    {   // Sin sky: falso, sin aviso.
        FrameResult r = nominal();
        CHECK(!mark_far_from_center(*r.vector, r.warnings, cal::Deviation{}, 1.0));
        CHECK(!r.vector->far_from_center && r.warnings.empty());
    }
}

}   // namespace

int main()
{
    test_threshold();
    test_not_evaluated();
    test_mark();
    std::puts("UT_ResultFarFromCenter: OK");
    return 0;
}
