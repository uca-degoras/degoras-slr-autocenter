#pragma once

// C++ INCLUDES
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <istream>
#include <map>
#include <atomic>

// THIRD PARTY INCLUDES
#include <opencv2/core.hpp>

// PROJECT INCLUDES
#include "common/frame.h"   // dpot::common::Frame



// NAMESPACES
namespace frame_source
{

// ---------------------------------------------------------------------------------------------------------------------
// PASO 1: TIPOS BÁSICOS

using TimePoint = std::chrono::system_clock::time_point;
using Nanos     = std::chrono::nanoseconds;

/// Fase del mosaico en el píxel (0,0) de la imagen entregada, o Mono.
enum class PixelFormat { Mono, BayerRGGB, BayerGRBG, BayerGBRG, BayerBGGR };

enum class FlipMode { None, Horizontal, Vertical, Both };

/// Calidad de la hora. Nunca es Measured en esta fase: solo DegorasASI podrá darla.
enum class TimeQuality { Measured, Estimated, Unknown };

/// De dónde sale la hora estimada.
enum class TimeBasis { SeriesStartEnd, FramesCsv, SessionFolder, FileName, None };

/// Estado de una lectura.
enum class ReadStatus { Ok, EndOfSource, Corrupt, Timeout, Fatal };

// ---------------------------------------------------------------------------------------------------------------------
// PASO 2: ESTRUCTURAS DE DATOS

/// Ajustes de adquisición de UN fotograma (leídos de su .txt). Cambian dentro de una serie.
struct AcquisitionSettings
{
    double exposure_s = 0.0;                  // segundos
    double gain = 0.0;                        // unidades de ASICap (no dB)
    std::optional<double> sensor_temp_c;      // grados Celsius
    std::optional<int> black_level;           // unidades raw; solo informativo
};

/// Hora de un fotograma. Si quality == Unknown, utc está vacío.
struct FrameTime
{
    std::optional<TimePoint> utc;             // hora estimada del instante de exposición (UTC)
    Nanos uncertainty{};                      // semiancho: la hora real está en utc ± uncertainty
    TimeQuality quality = TimeQuality::Unknown;
    TimeBasis basis = TimeBasis::None;
    std::optional<Nanos> since_series_start;  // tiempo desde el primer fotograma de la serie
};

/// Metadatos constantes de toda la serie. Compartidos entre fotogramas con shared_ptr.
struct SeriesInfo
{
    std::string source_name;                  // ruta o identificador, para logs
    std::string camera_id;                    // clave para buscar la calibración
    int width = 0;
    int height = 0;
    PixelFormat sensor_pattern = PixelFormat::Mono;
    int roi_start_x = 0;
    int roi_start_y = 0;
    int bin = 1;
    FlipMode acquisition_flip = FlipMode::None;
    std::string colour_format;                // "RAW8" o "RAW16"
    bool raw_mosaic = false;
    std::optional<std::string> output_format; // "AVI", "PNG"...
    std::optional<std::uint64_t> frame_count;
    std::optional<TimePoint> start_capture;
    std::optional<TimePoint> end_capture;
    std::optional<Nanos> frame_period;        // calculado o configurado
    bool is_live = false;
};

/// Un fotograma completo.
struct Frame
{
    std::uint64_t index = 0;                  // 0, 1, 2... desde el primer NNNN de la serie
    dpot::common::Frame image;                // 1 canal, uint16, escala de 16 bits (datos de 8 bits x257)
    PixelFormat pixel_format = PixelFormat::Mono;
    int bits_per_sample = 8;
    std::uint32_t white_level = 255;          // saturación en unidades RAW del sensor
    AcquisitionSettings acquisition;
    FrameTime time;
    std::shared_ptr<const SeriesInfo> series;

    /// Vista cv::Mat (CV_16UC1) sobre image.px, sin copia. Solo lectura; válida mientras viva el Frame.
    cv::Mat view() const noexcept;
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 3: CONVERSIÓN DE ESCALAS

/// Factor entre raw y escala de dpot: 257 si la imagen es de 8 bits, 1 si es de 16.
std::uint32_t scale_factor(const Frame& frame) noexcept;

/// Pasa un valor en escala de dpot (image.px) a unidades raw del sensor.
std::uint32_t to_raw(const Frame& frame, std::uint32_t scaled) noexcept;

/// Pasa un valor en unidades raw del sensor a la escala de dpot (image.px).
std::uint32_t to_scaled(const Frame& frame, std::uint32_t raw) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// PASO 4: FASE BAYER

/// Patrón en el píxel (0,0) del recorte, a partir del patrón del sensor y de StartX/StartY.
/// Solo RGGB en el origen del sensor (cámara 585MC); Mono se devuelve tal cual.
PixelFormat bayer_format_at(PixelFormat sensor_pattern, int roi_start_x, int roi_start_y) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// PASO 5: PARSER DEL .txt DE ASICAP
struct AsicapParseResult
{
    bool ok = false;
    std::string error;                 // nombra la clave obligatoria que falta o no se lee; vacío si ok
    SeriesInfo series;                 // campos de serie del .txt (incluye source_name y camera_id)
    AcquisitionSettings acquisition;   // ajustes de ESTE fotograma
    std::optional<int> time_zone;      // TimeZone, solo en vídeo; lo usa el paso 7
    std::vector<std::string> warnings;
};

/// Lee y parsea un .txt de ASICap según la sección 3.1 del contrato. No lanza excepciones.
AsicapParseResult parse_asicap_txt(const std::string& path);


// ---------------------------------------------------------------------------------------------------------------------
// PASO 6: VALIDACIÓN DE GEOMETRÍA

/// Devuelve los avisos de coherencia entre camera_id, tamaño y recorte. Lista vacía si todo cuadra.
std::vector<std::string> check_geometry(const std::string& camera_id, int width, int height,
                                        int roi_start_x, int roi_start_y);

// ---------------------------------------------------------------------------------------------------------------------
// PASO 7: HORAS

/// Parsea "2026-10-28T19:16:31.237Z" a UTC. Vacío si el formato no encaja.
std::optional<TimePoint> parse_iso_utc(const std::string& text);

/// Regla 1: frame_times.csv. Hora de escritura menos 0,65 s, incertidumbre 0,45 s, Estimated.
FrameTime time_from_frames_csv(TimePoint write_time);

/// Regla 2: carpeta de sesión. session_start + 0,5 s + index * period, incertidumbre 0,5 s.
FrameTime time_from_session(TimePoint session_start, Nanos period, std::uint64_t index);

/// Regla 3: nombre del fichero. t0 + 3 s + index * period, incertidumbre 3 s.
FrameTime time_from_filename(TimePoint t0, Nanos period, std::uint64_t index);

/// Regla AVI: interpolación entre start y end. Periodo = (end - start) / (frame_count - 1).
FrameTime time_from_avi(TimePoint start, TimePoint end, std::uint64_t frame_count, std::uint64_t index);

// ---------------------------------------------------------------------------------------------------------------------
// PASO 8: INTERFAZ

struct OpenResult
{
    bool ok = false;
    std::string message;
    std::vector<std::string> warnings;
};

struct ReadResult
{
    ReadStatus status = ReadStatus::Fatal;
    std::shared_ptr<const Frame> frame;       // no nulo solo si status == Ok
    std::uint64_t index = 0;
    std::string message;
    std::vector<std::string> warnings;        // avisos de este fotograma
};

struct SourceStats
{
    std::uint64_t delivered = 0;
    std::uint64_t corrupt = 0;
    std::uint64_t dropped = 0;                // saltados por PacedSource en Realtime
    std::uint64_t dropped_decoded = 0;        // de los saltados, los que hubo que decodificar
};

/// Capacidad opcional: saltar hacia delante sin decodificar.
class SkippableFrameSource
{
public:
    virtual ~SkippableFrameSource() = default;
    /// Solo hacia delante. False, sin cambiar nada, si index es menor que el siguiente índice.
    virtual bool skip_to(std::uint64_t index) noexcept = 0;
};

/// Contrato que cumplen todas las fuentes de fotogramas (contrato §4 y §5).
///
/// GARANTÍAS
/// - Ninguna operación lanza excepciones. Los errores viajan en OpenResult y ReadResult.
/// - read(): un solo consumidor. Las fuentes de fichero nunca devuelven Timeout.
/// - EndOfSource es definitivo e idempotente: las lecturas posteriores devuelven lo mismo.
/// - read() sin un open() correcto previo devuelve Fatal.
/// - close() libera recursos. Un open() posterior reinicia desde el primer fotograma
///   y borra cualquier petición de parada anterior.
/// - request_stop() puede llamarse desde cualquier hilo. Despierta un read() bloqueado,
///   que devuelve EndOfSource.
class FrameSource
{
public:
    virtual ~FrameSource() = default;

    /// Prepara la fuente. No lanza. Si ok == false, message explica el motivo.
    virtual OpenResult open() noexcept = 0;

    /// Libera los recursos. Seguro llamarlo aunque la fuente no esté abierta.
    virtual void close() noexcept = 0;

    /// Metadatos de la serie. Válido solo tras un open() correcto; en otro caso, nullptr.
    virtual std::shared_ptr<const SeriesInfo> series_info() const noexcept = 0;

    /// Devuelve el siguiente fotograma. timeout solo importa en directo; los ficheros lo ignoran.
    /// Ver las garantías de la clase: un solo consumidor, EndOfSource definitivo.
    virtual ReadResult read(std::chrono::milliseconds timeout) noexcept = 0;

    /// Pide parar. Seguro desde cualquier hilo.
    virtual void request_stop() noexcept = 0;

    /// true si la fuente es una cámara en directo.
    virtual bool is_live() const noexcept = 0;

    /// Contadores acumulados desde el último open().
    virtual SourceStats stats() const noexcept = 0;

    /// Capacidad opcional de saltar sin decodificar. nullptr si la fuente no la tiene.
    virtual SkippableFrameSource* skipper() noexcept { return nullptr; }
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 9: FUENTE EN MEMORIA (para tests)

class MemoryFrameSource final : public FrameSource
{
public:
    explicit MemoryFrameSource(std::vector<std::shared_ptr<const Frame>> frames);

    OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const SeriesInfo> series_info() const noexcept override;
    ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    SourceStats stats() const noexcept override;

private:
    std::vector<std::shared_ptr<const Frame>> frames_;
    std::size_t cursor_ = 0;
    bool opened_ = false;                     // true entre un open() correcto y el siguiente close()
    std::atomic<bool> stop_requested_{false};
    SourceStats stats_{};
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 10: RITMO

enum class PaceMode { Fast, Realtime };

/// Reloj inyectable. En producción, steady_clock real; en tests, un reloj controlado.
class Clock
{
public:
    virtual ~Clock() = default;
    virtual std::chrono::steady_clock::time_point now() const = 0;
    virtual void sleep_until(std::chrono::steady_clock::time_point t) = 0;
};

std::shared_ptr<Clock> make_real_clock();

/// Envuelve una fuente y fija el ritmo fuera de ella (contrato §4).
///
/// - Fast: entrega tal cual, sin esperar y sin descartar.
/// - Realtime: exige frame_period en la serie. El fotograma i se reproduce en
///   ancla + i * periodo / velocidad. Si el reloj va por delante, salta hasta el que toca
///   (los saltados suman a dropped); si el fotograma aún no ha llegado, espera, o devuelve
///   Timeout si la espera supera el timeout.
class PacedSource final : public FrameSource
{
public:
    PacedSource(std::unique_ptr<FrameSource> inner, PaceMode mode,
                double speed_factor = 1.0, std::shared_ptr<Clock> clock = nullptr);

    OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const SeriesInfo> series_info() const noexcept override;
    ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    SourceStats stats() const noexcept override;

private:
    /// Instante de reproducción del fotograma `index`: ancla + index * periodo / velocidad.
    std::chrono::steady_clock::time_point due_time(std::uint64_t index) const noexcept;

    /// Índice del fotograma que toca en el instante `now`.
    std::uint64_t frame_index_at(std::chrono::steady_clock::time_point now) const noexcept;

    /// Espera hasta `t` en trozos cortos. Devuelve false si se pidió parar mientras esperaba.
    bool wait_until(std::chrono::steady_clock::time_point t) noexcept;

    /// Avanza hasta `target` sin entregar nada. Usa skip_to si la fuente lo ofrece;
    /// si no, lee y descarta. Devuelve un error si la fuente se acaba o falla por el camino.
    std::optional<ReadResult> skip_forward(std::uint64_t target, std::chrono::milliseconds timeout) noexcept;

    std::unique_ptr<FrameSource> inner_;
    PaceMode mode_;
    double speed_factor_;
    std::shared_ptr<Clock> clock_;

    bool opened_ = false;
    bool anchor_set_ = false;
    std::chrono::steady_clock::time_point anchor_{};
    Nanos period_{0};
    std::uint64_t next_index_ = 0;            // siguiente índice pendiente de entregar o descartar
    std::atomic<bool> stop_requested_{false};
    SourceStats stats_{};                     // solo dropped y dropped_decoded; el resto viene de inner_
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 11: SECUENCIA DE PNG

struct PngSequenceConfig
{
    std::string directory;
    std::optional<std::string> camera_id;     // si falta, se deduce de la cabecera o del tamaño
    std::optional<Nanos> frame_period;        // obligatorio para Realtime y para horas de sesión/nombre
    std::optional<std::string> series_txt;    // .txt de la serie, si la serie viene de un AVI convertido
};

class PngSequenceSource final : public FrameSource, public SkippableFrameSource
{
public:
    explicit PngSequenceSource(PngSequenceConfig config);

    OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const SeriesInfo> series_info() const noexcept override;
    ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    SourceStats stats() const noexcept override;
    SkippableFrameSource* skipper() noexcept override;

    bool skip_to(std::uint64_t index) noexcept override;

private:
    struct Entry
    {
        std::uint64_t number = 0;             // NNNN del fichero
        std::string png_path;
        std::string txt_path;                 // vacío si no tiene .txt
    };

    /// Hora del fotograma `index` según la primera regla disponible (AVI, sesión, nombre).
    FrameTime time_for(std::uint64_t index) const noexcept;

    PngSequenceConfig config_;
    std::vector<Entry> entries_;              // ordenadas por NNNN
    std::shared_ptr<const SeriesInfo> series_;
    std::uint64_t first_number_ = 0;          // NNNN del primer fichero: index = NNNN - first_number_
    std::uint64_t next_index_ = 0;            // índice del siguiente fotograma a entregar
    std::size_t cursor_ = 0;                  // posición del siguiente fichero en entries_
    bool opened_ = false;
    std::optional<TimePoint> session_start_;  // inicio de la carpeta de sesión, si tiene el formato
    std::optional<TimePoint> filename_t0_;    // inicio de la ventana de 6 s del nombre
    AcquisitionSettings last_acquisition_;    // ajustes del último fotograma leído (o heredados)
    std::atomic<bool> stop_requested_{false};
    SourceStats stats_{};
};

/// Valida la cabecera IHDR de un PNG (33 bytes) antes de decodificarlo.
/// Devuelve el motivo del fallo, o cadena vacía si la cabecera es válida.
std::string validate_png_header(const std::uint8_t* bytes, std::size_t size, int expected_width, int expected_height);
// ---------------------------------------------------------------------------------------------------------------------
// PRUEBA DE ARRANQUE (puede borrarse cuando tengas tu primera fuente)

std::string hello_message();

} // namespace frame_source