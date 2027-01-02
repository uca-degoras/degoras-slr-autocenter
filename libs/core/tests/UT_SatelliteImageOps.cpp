// Operaciones de imagen del modo satélite (src/satellite/image_ops.hpp) contra los valores del prototipo de Python,
// guardados en tests/data/satelite/image_ops.json por generar_referencias_cpp.py, y casos degenerados.
//
// Tolerancias. Las dos primeras las fija el plan de la #44; las demás solo cubren el redondeo de float32 (Python
// calcula en float32 o float64 según la función) y los 6 decimales del JSON:
//   - centroides: 0,01 px; mapas de fondo y de ruido: 0,05 ADU;
//   - mediana, sigma y percentil: 1e-4 ADU, porque son valores de la propia imagen o su interpolación;
//   - suavizado gaussiano: 1e-3 ADU. Truncar el núcleo en 3σ ya da 2,3e-3, y cambiar el borde, 0,6;
//   - manchas: área, caja y orden exactos (el generador comprueba que ningún píxel está a menos de 1e-4 del umbral);
//     flujo y SNR, 0,1 % (arrastran el error del fondo); elongación, 0,005.

// C++ INCLUDES
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "check.h"
#include "satellite/image_ops.hpp"
#include "satellite_scene.hpp"

using namespace degoras::core::satellite;
using satellite_test::json;

namespace
{

const std::string kData = "tests/data/satelite/";

/// Compara un mapa con las muestras [x, y, valor] del JSON.
void check_samples(const cv::Mat& map, const json& samples, double tol, const std::string& what)
{
    CHECK(map.type() == CV_32FC1);
    CHECK(!samples.empty());
    for (const json& s : samples)
    {
        const double got = map.at<float>(s[1].get<int>(), s[0].get<int>()), want = s[2].get<double>();
        if (!(std::fabs(got - want) <= tol))
            std::fprintf(stderr, "%s en (%d, %d)\n", what.c_str(), s[0].get<int>(), s[1].get<int>());
        CHECK_NEAR(got, want, tol);
    }
}

/// Las imágenes que ve C++ son las mismas que vio Python, también las de las series de los detectores.
std::map<std::string, cv::Mat> test_scenes(const json& ref)
{
    std::map<std::string, cv::Mat> images;
    for (const auto& [name, scene] : ref["imagenes"].items())
    {
        images[name] = satellite_test::draw_scene(scene);
        if (scene.contains("suma"))
            CHECK(satellite_test::pixel_sum(images[name]) == scene["suma"].get<std::int64_t>());
    }
    for (const char* file : {"detector_rasa.json", "detector_585.json"})
    {
        const json series_ref = satellite_test::load_json(kData + file);
        for (const json& series : series_ref["series"])
            for (std::size_t i = 0; i < series["fotogramas"].size(); ++i)
                CHECK(satellite_test::pixel_sum(satellite_test::draw_frame(series, i)) ==
                      series["fotogramas"][i]["suma"].get<std::int64_t>());
    }
    return images;
}

void test_statistics(const json& ref, const std::map<std::string, cv::Mat>& images)
{
    for (const json& c : ref["estadistica"])
    {
        const cv::Mat& img = images.at(c["imagen"].get<std::string>());
        cv::Mat mask;
        if (!c["mascara_mayor_que"].is_null())
        {
            mask = img > c["mascara_mayor_que"].get<double>();
            CHECK(cv::countNonZero(mask) == c["n"].get<int>());
        }
        CHECK_NEAR(median(img, mask), c["mediana"].get<double>(), 1e-4);
        CHECK_NEAR(robust_sigma(img, mask), c["sigma"].get<double>(), 1e-4);
        for (const json& p : c["percentiles"])
            CHECK_NEAR(percentile(img, p[0].get<double>(), mask), p[1].get<double>(), 1e-4);
    }
    // Una región de otra imagen (filas no contiguas en memoria) da lo mismo que su copia.
    const cv::Mat roi = images.at("fuentes")(cv::Rect(13, 7, 60, 41));
    CHECK_NEAR(median(roi), median(roi.clone()), 0.0);
    CHECK_NEAR(robust_sigma(roi), robust_sigma(roi.clone()), 0.0);
    CHECK_NEAR(percentile(roi, 90.0), percentile(roi.clone(), 90.0), 0.0);
}

void test_maps(const json& ref, const std::map<std::string, cv::Mat>& images)
{
    for (const json& c : ref["gaussiano"])
    {
        const std::string name = c["imagen"].get<std::string>();
        const cv::Mat out = gaussian(images.at(name), c["sigma"].get<double>());
        CHECK(out.size() == images.at(name).size());
        check_samples(out, c["muestras"], 1e-3, "gaussian " + name);
    }
    for (const json& c : ref["fondo_y_ruido"])
    {
        const std::string name = c["imagen"].get<std::string>();
        const BackgroundNoise out = background_noise(images.at(name), c["celda"].get<int>());
        CHECK(out.background.size() == images.at(name).size() && out.sigma.size() == images.at(name).size());
        check_samples(out.background, c["fondo"], 0.05, "fondo " + name);
        check_samples(out.sigma, c["sigma"], 0.05, "ruido " + name);
    }
    for (const json& c : ref["mediana_temporal"])
    {
        std::vector<cv::Mat> series;
        for (int i = 0; i < c["imagenes"].get<int>(); ++i)
            series.push_back(images.at("serie" + std::to_string(i)));
        check_samples(temporal_median(series), c["muestras"], 1e-4, "mediana temporal");
    }
}

void test_blobs(const json& ref, const std::map<std::string, cv::Mat>& images)
{
    for (const json& c : ref["manchas"])
    {
        const std::string name = c["imagen"].get<std::string>();
        const cv::Mat& img = images.at(name);
        const BlobParams params{c["celda"].get<int>(), c["suavizado"].get<double>(), c["k"].get<double>(),
                                c["min_area"].get<int>()};
        cv::Mat background;
        if (!c["fondo_dado"].is_null())
            background = cv::Mat(img.size(), CV_32FC1, cv::Scalar(c["fondo_dado"].get<double>()));
        const std::vector<Blob> got = detect_blobs(img, params, background);
        const json& want = c["manchas"];
        if (got.size() != want.size())
            std::fprintf(stderr, "%s: %zu manchas, se esperaban %zu\n", name.c_str(), got.size(), want.size());
        CHECK(got.size() == want.size());
        for (std::size_t i = 0; i < got.size(); ++i)
        {
            const Blob& b = got[i];
            const json& e = want[i];
            CHECK_NEAR(b.x, e["x"].get<double>(), 0.01);
            CHECK_NEAR(b.y, e["y"].get<double>(), 0.01);
            CHECK(b.area == e["area"].get<int>());
            CHECK(b.width == e["ancho"].get<int>() && b.height == e["alto"].get<int>());
            CHECK_NEAR(b.elongation, e["elongacion"].get<double>(), 0.005);
            CHECK_NEAR(b.flux, e["flujo"].get<double>(), 1e-3 * e["flujo"].get<double>());
            CHECK_NEAR(b.snr, e["snr"].get<double>(), 1e-3 * e["snr"].get<double>());
            // En una mancha saturada hay varios píxeles igual de brillantes y el redondeo del fondo decide cuál gana.
            if (e["pico_unico"].get<bool>())
                CHECK(b.peak_x == e["pico"][0].get<int>() && b.peak_y == e["pico"][1].get<int>());
            else
                CHECK_NEAR(img.at<float>(b.peak_y, b.peak_x),
                           img.at<float>(e["pico"][1].get<int>(), e["pico"][0].get<int>()), 1.0);
        }
    }
}

void test_centroids(const json& ref, const std::map<std::string, cv::Mat>& images)
{
    for (const json& c : ref["centroides"])
    {
        cv::Mat img = images.at(c["imagen"].get<std::string>()).clone();
        if (!c["celda"].is_null())
            img -= background_noise(img, c["celda"].get<int>()).background;
        const cv::Mat before = img.clone();
        const cv::Point2d seed(c["semilla"][0].get<double>(), c["semilla"][1].get<double>());
        const cv::Point2d cog = centroid_cog(img, seed, c["radio"].get<int>());
        CHECK_NEAR(cog.x, c["cog"][0].get<double>(), 0.01);
        CHECK_NEAR(cog.y, c["cog"][1].get<double>(), 0.01);
        const cv::Point2d win = centroid_window(img, seed, c["sigma"].get<double>());
        CHECK_NEAR(win.x, c["ventana"][0].get<double>(), 0.01);
        CHECK_NEAR(win.y, c["ventana"][1].get<double>(), 0.01);
        CHECK(cv::norm(img, before, cv::NORM_INF) == 0.0);      // los valores negativos se recortan en una copia
    }
}

/// Casos en los que no hay nada que medir: no lanza y devuelve vacío, cero o la semilla, como dice la cabecera.
void test_degenerate()
{
    const cv::Mat empty;
    const cv::Point2d seed(3.25, 4.5);
    CHECK(median(empty) == 0.0 && robust_sigma(empty) == 0.0 && percentile(empty, 50.0) == 0.0);
    CHECK(gaussian(empty, 1.0).empty());
    CHECK(background_noise(empty, 128).background.empty() && background_noise(empty, 128).sigma.empty());
    CHECK(temporal_median({}).empty());
    CHECK(detect_blobs(empty, BlobParams{}).empty());
    CHECK(centroid_cog(empty, seed, 5) == seed && centroid_window(empty, seed, 1.0) == seed);

    const cv::Mat one(1, 1, CV_32FC1, cv::Scalar(42.0));
    CHECK_NEAR(median(one), 42.0, 0.0);
    CHECK_NEAR(robust_sigma(one), 0.0, 0.0);
    CHECK_NEAR(percentile(one, 10.0), 42.0, 0.0);
    CHECK_NEAR(gaussian(one, 2.0).at<float>(0, 0), 42.0, 1e-3);
    CHECK_NEAR(background_noise(one, 128).background.at<float>(0, 0), 42.0, 1e-4);
    CHECK_NEAR(background_noise(one, 128).sigma.at<float>(0, 0), 0.0, 1e-4);
    CHECK_NEAR(temporal_median({one}).at<float>(0, 0), 42.0, 0.0);
    CHECK(detect_blobs(one, BlobParams{}).empty());

    // Constante: sin ruido (sigma 0) no hay división por cero ni manchas. Con una máscara vacía, cero.
    const cv::Mat flat(50, 70, CV_32FC1, cv::Scalar(255.0));
    CHECK_NEAR(median(flat), 255.0, 0.0);
    CHECK_NEAR(robust_sigma(flat), 0.0, 0.0);
    CHECK(median(flat, cv::Mat::zeros(flat.size(), CV_8UC1)) == 0.0);
    CHECK(robust_sigma(flat, cv::Mat::zeros(flat.size(), CV_8UC1)) == 0.0);
    CHECK(percentile(flat, 50.0, cv::Mat::zeros(flat.size(), CV_8UC1)) == 0.0);
    CHECK(detect_blobs(flat, BlobParams{}).empty());
    const cv::Mat zero = cv::Mat::zeros(50, 70, CV_32FC1);
    CHECK(centroid_cog(zero, seed, 5) == seed && centroid_window(zero, seed, 1.0) == seed);

    // Semilla fuera de la imagen: no lee fuera de ella y el resultado es finito.
    for (const cv::Point2d out : {cv::Point2d(-40.0, 10.0), cv::Point2d(500.0, 10.0), cv::Point2d(10.0, -40.0),
                                  cv::Point2d(10.0, 500.0)})
    {
        const cv::Point2d a = centroid_cog(flat, out, 5), b = centroid_window(flat, out, 1.0);
        CHECK(std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(b.x) && std::isfinite(b.y));
    }
}

}   // namespace

int main()
{
    const json ref = satellite_test::load_json(kData + "image_ops.json");
    const std::map<std::string, cv::Mat> images = test_scenes(ref);
    test_statistics(ref, images);
    test_maps(ref, images);
    test_blobs(ref, images);
    test_centroids(ref, images);
    test_degenerate();
    std::printf("UT_SatelliteImageOps: OK\n");
    return 0;
}
