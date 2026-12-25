// Aproximación plana contra la fórmula esférica exacta (calibracion.md §8.4, test 13 de §14).
//
// Un punto a un desvío (ξ, η) del plano tangente al centro del campo (proyección gnomónica) se pasa a acimut y
// elevación exactos y se compara con (ξ, η), que es lo que da el mapeo de §2.2. Ejes locales: este, norte, arriba;
// la referencia está en acimut 0 (norte) y elevación El0. No usa imágenes ni la biblioteca: es la comprobación
// matemática de lo que acepta el contrato.

// C++ INCLUDES
#include <algorithm>
#include <cmath>
#include <cstdio>

// PROJECT INCLUDES
#include "check.h"

namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr double kArcsec = kPi / 180.0 / 3600.0;   // rad por arcsec

struct Error
{
    double az_cos_el = 0.0;   // error del mapeo plano en dAz·cos El, arcsec
    double el = 0.0;          // error del mapeo plano en dEl, arcsec
    double magnitude() const { return std::hypot(az_cos_el, el); }
};

/// Error de la aproximación plana para un desvío (xi, eta) en arcsec sobre el plano tangente, con elevación el0.
Error plane_error(double el0_deg, double xi_arcsec, double eta_arcsec)
{
    const double el0 = el0_deg * kPi / 180.0;
    const double xi = xi_arcsec * kArcsec, eta = eta_arcsec * kArcsec;
    // Referencia r = (0, cos El0, sin El0); base del plano tangente: este (1, 0, 0) y «arriba» (0, −sin El0, cos El0).
    const double ve = xi;
    const double vn = std::cos(el0) - eta * std::sin(el0);
    const double vu = std::sin(el0) + eta * std::cos(el0);
    // SUPUESTO: la elevación exacta se calcula con atan2(arriba, horizontal), equivalente a asin(v_arriba/|v|) pero
    // bien condicionada cerca de 90°.
    const double el = std::atan2(vu, std::hypot(ve, vn));
    const double az = std::atan2(ve, vn);
    Error e;
    e.az_cos_el = (az * std::cos(el0) - xi) / kArcsec;
    e.el = (el - el0 - eta) / kArcsec;
    return e;
}

/// Máximo del módulo del error sobre 72 direcciones (cada 5°) con desvío ρ.
double worst_error(double el0_deg, double rho_arcsec)
{
    double worst = 0.0;
    for (int k = 0; k < 72; ++k)
    {
        const double th = k * 5.0 * kPi / 180.0;
        worst = std::max(worst, plane_error(el0_deg, rho_arcsec * std::cos(th), rho_arcsec * std::sin(th)).magnitude());
    }
    return worst;
}

/// ρ²·tan(El)/2 en arcsec, con ρ en arcsec.
double bound_half(double el0_deg, double rho_arcsec)
{
    const double rho = rho_arcsec * kArcsec;
    return rho * rho * std::tan(el0_deg * kPi / 180.0) / 2.0 / kArcsec;
}

const double kEl[] = {30.0, 60.0, 80.0, 85.0};
const double kRho[] = {30.0, 120.0, 600.0};   // 30″, 2′, 10′

/// (a) Solo en acimut y ρ ≤ 10′: el error en dEl es ρ²·tan(El)/2 con un 1 % de tolerancia.
void test_azimuth_only()
{
    for (const double el : kEl)
        for (const double rho : kRho)
        {
            const Error e = plane_error(el, rho, 0.0);
            const double expected = bound_half(el, rho);
            CHECK_NEAR(std::fabs(e.el), expected, 0.01 * expected);
            CHECK(e.el < 0.0);   // el desvío en acimut baja la elevación real (el círculo de El constante se curva)
        }
}

/// (b) El máximo sobre 72 direcciones no supera ρ²·tan(El)/√3 más un 2 %; y se alcanza (no es una cota floja).
void test_worst_direction()
{
    for (const double el : kEl)
        for (const double rho : kRho)
        {
            const double limit = bound_half(el, rho) * 2.0 / std::sqrt(3.0);
            const double worst = worst_error(el, rho);
            CHECK(worst <= limit * 1.02);
            CHECK(worst >= limit * 0.97);   // la peor dirección está cerca de la cota (≈ 1,155 × ρ²·tan/2)
        }
}

/// Valores de la tabla de §8.4 (error exacto en la peor dirección, 72 direcciones y cota ρ²·tan(El)/2).
void test_table()
{
    struct Row { double el, rho_arcsec, worst, half; };
    const Row rows[] = {{60.0, 120.0, 0.070, 0.060}, {80.0, 120.0, 0.229, 0.198}, {80.0, 600.0, 5.744, 4.949},
                        {60.0, 3600.0, 63.4, 54.4}};
    for (const Row& r : rows)
    {
        CHECK_NEAR(bound_half(r.el, r.rho_arcsec), r.half, 0.01 * r.half + 0.0005);
        CHECK_NEAR(worst_error(r.el, r.rho_arcsec), r.worst, 0.01 * r.worst + 0.0005);
    }
    // Consecuencia citada en §8.4: menos de 0,25″ a 2′ del centro con El = 80°.
    CHECK(worst_error(80.0, 120.0) < 0.25);
}

/// En el centro el error es nulo.
void test_center()
{
    for (const double el : kEl)
    {
        const Error e = plane_error(el, 0.0, 0.0);
        CHECK_NEAR(e.az_cos_el, 0.0, 1e-9);
        CHECK_NEAR(e.el, 0.0, 1e-9);
    }
}

}   // namespace

int main()
{
    test_center();
    test_azimuth_only();
    test_worst_direction();
    test_table();
    std::puts("UT_CalibrationPlane: OK");
    return 0;
}
