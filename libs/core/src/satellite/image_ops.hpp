/// @file image_ops.hpp
/// Operaciones de imagen comunes a los detectores de satélite de la RASA y de la 585MC (issue #44). Son el port de
/// las funciones de `prototypes/python/prototipo_satelite/satelite_estatico.py`; los nombres de Python van entre
/// paréntesis. Cabecera interna de `core`: no se instala ni la usan otros módulos.
///
/// Convenciones, iguales en todas las funciones:
///   - Las imágenes son `CV_32FC1` en la escala de 0 a 255 del prototipo, no en la de 16 bits de `Frame::image`.
///   - Las coordenadas son (x, y) con el centro del primer píxel en (0, 0), relativas a la imagen que se pasa.
///   - Ninguna modifica sus argumentos. Con una imagen vacía devuelven un resultado vacío o la semilla recibida.
///   - Donde Python usa `round`, se redondea al par más cercano (`std::nearbyint`).

#pragma once

// C++ INCLUDES
#include <vector>       // std::vector

// OPENCV INCLUDES
#include <opencv2/core.hpp>     // cv::Mat, cv::Point2d

// NAMESPACES
namespace degoras::core::satellite
{

/// Fondo y ruido de cada píxel, del tamaño de la imagen.
struct BackgroundNoise
{
    cv::Mat background;     ///< Mediana por celdas, interpolada bilinealmente.
    cv::Mat sigma;          ///< 1,4826 · MAD por celdas, interpolada igual. Sin mínimo: lo pone quien la usa.
};

/// Parámetros de `detect_blobs`.
struct BlobParams
{
    int cell = 128;                 ///< Lado de la celda de fondo y de ruido, en píxeles (`tam_celda`).
    double smooth_sigma = 1.0;      ///< Suavizado previo al umbral, en píxeles (`sigma_suavizado`).
    double k = 5.0;                 ///< Umbral, en sigmas de la imagen suavizada (`k`).
    int min_area = 4;               ///< Área mínima, en píxeles (`min_area`).
};

/// Mancha conexa (conectividad 8) por encima del umbral (`Componente`).
struct Blob
{
    double x = 0.0;                 ///< Centro ponderado por el flujo.
    double y = 0.0;
    int peak_x = 0;                 ///< Píxel más brillante sobre el fondo.
    int peak_y = 0;
    int area = 0;                   ///< Píxeles de la mancha.
    int width = 0;                  ///< Caja que la contiene.
    int height = 0;
    double elongation = 1.0;        ///< Razón de ejes por momentos de segundo orden (1 = redonda).
    double flux = 0.0;              ///< Suma del exceso sobre el fondo.
    double snr = 0.0;               ///< Máximo suavizado entre el ruido en el píxel del pico.
};

/// Mediana de los elementos de `img` (con `mask` `CV_8UC1`, solo donde no es cero). Con un número par, la media de los
/// dos centrales, como `numpy.median`. Sin elementos, 0.
double median(const cv::Mat& img, const cv::Mat& mask = cv::Mat());

/// 1,4826 · mediana(|v − mediana(v)|), con la misma máscara que `median`. Sin elementos, 0.
double robust_sigma(const cv::Mat& img, const cv::Mat& mask = cv::Mat());

/// Percentil `p` (0 a 100) con interpolación lineal, como `numpy.percentile`. Sin elementos, 0.
double percentile(const cv::Mat& img, double p, const cv::Mat& mask = cv::Mat());

/// Suavizado gaussiano equivalente a `scipy.ndimage.gaussian_filter`: radio int(4σ + 0,5) y borde reflejado.
cv::Mat gaussian(const cv::Mat& img, double sigma);

/// Mediana y sigma por celdas de lado `cell`, ampliadas al tamaño de la imagen (`fondo_y_ruido`).
BackgroundNoise background_noise(const cv::Mat& img, int cell);

/// Mediana píxel a píxel de imágenes del mismo tamaño (`mediana_temporal`). Con un número par, la media de las dos
/// centrales.
cv::Mat temporal_median(const std::vector<cv::Mat>& images);

/// Resta el fondo, suaviza, umbraliza a k·sigma y mide cada mancha (`detectar`). Si `background` está vacío, lo calcula.
/// Sigma tiene un mínimo de 0,5. El orden es el de la primera fila y columna de cada mancha.
std::vector<Blob> detect_blobs(const cv::Mat& img, const BlobParams& params, const cv::Mat& background = cv::Mat());

/// Centro de gravedad en un disco, tres vueltas (`centroide_cog`). Solo da la semilla de `centroid_window`: como
/// técnica de medida se descartó (registro del 26/12/2026). `img` ya tiene el fondo restado.
cv::Point2d centroid_cog(const cv::Mat& img, cv::Point2d seed, int radius);

/// Centroide iterativo con ventana gaussiana (`centroide_ventana`), la técnica elegida. Si se aleja más de 3 px de la
/// semilla, la devuelve. `img` ya tiene el fondo restado.
cv::Point2d centroid_window(const cv::Mat& img, cv::Point2d seed, double sigma);

}   // namespace degoras::core::satellite
