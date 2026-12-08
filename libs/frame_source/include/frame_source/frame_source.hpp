#pragma once

// C++ INCLUDES
#include <atomic>      // std::atomic<bool>: la parada puede pedirse desde otro hilo
#include <chrono>      // relojes y duraciones
#include <cstddef>     // std::size_t
#include <cstdint>     // enteros de tamaño fijo
#include <memory>      // std::shared_ptr, std::unique_ptr
#include <optional>    // std::optional: valores que pueden no existir
#include <string>      // std::string
#include <vector>      // std::vector

// THIRD PARTY INCLUDES
#include <opencv2/core.hpp>   // cv::Mat: solo para Frame::view()

// PROJECT INCLUDES
#include "common/frame.h"       // dpot::common::Frame: imagen de 1 canal, muestras de 16 bits
#include "io/capture_time.h"    // dpot::io::captureTime y TimeSource: hora de cada fotograma

// NAMESPACES
namespace frame_source
{

// ---------------------------------------------------------------------------------------------------------------------
// PASO 1: TIPOS BÁSICOS

/// Instante en UTC (system_clock).
using TimePoint = std::chrono::system_clock::time_point;

/// Duración en nanosegundos. Es la unidad interna de todos los cálculos de tiempo.
using Nanos     = std::chrono::nanoseconds;

/// Fase del patrón de color en el píxel (0,0) de la imagen ya recortada. Mono = sin color.
enum class PixelFormat { Mono, BayerRGGB, BayerGRBG, BayerGBRG, BayerBGGR };

/// Volteo de la imagen tal como la captura la cámara.
enum class FlipMode { None, Horizontal, Vertical, Both };

/// Calidad de una hora. Measured: leída de la cámara (solo DegorasASI). Estimated: calculada.
/// Unknown: no hay hora utilizable.
enum class TimeQuality { Measured, Estimated, Unknown };

/// De dónde sale la hora estimada. Sirve para saber si dos horas son comparables.
enum class TimeBasis { SeriesStartEnd, FramesCsv, SessionFolder, FileName, None };

/// Resultado de una lectura de fotograma.
enum class ReadStatus { Ok, EndOfSource, Corrupt, Timeout, Fatal };

// ---------------------------------------------------------------------------------------------------------------------
// PASO 2: ESTRUCTURAS DE DATOS

/// Ajustes de adquisición de UN fotograma (leídos de su .txt). Pueden cambiar dentro de una misma serie.
struct AcquisitionSettings
{
    double exposure_s = 0.0;                  // exposición en segundos
    double gain = 0.0;                        // ganancia en unidades de ASICap (no dB)
    std::optional<double> sensor_temp_c;      // temperatura del sensor en grados Celsius, si se conoce
    std::optional<int> black_level;           // "Brightness" en unidades raw; solo informativo
};

/// Hora de un fotograma. Si quality == Unknown, utc está vacío.
struct FrameTime
{
    std::optional<TimePoint> utc;             // instante estimado de la EXPOSICIÓN (UTC)
    Nanos uncertainty{};                      // semiancho: la hora real está en utc ± uncertainty
    TimeQuality quality = TimeQuality::Unknown;
    TimeBasis basis = TimeBasis::None;        // regla que la calculó
    std::optional<Nanos> since_series_start;  // tiempo desde el primer fotograma de la serie
};

/// Metadatos CONSTANTES de toda la serie. Se comparten entre fotogramas con shared_ptr.
struct SeriesInfo
{
    std::string source_name;                  // ruta o identificador, para los logs
    std::string camera_id;                    // identificador de calibración ("ASI2600MM", "ASI585MC")
    int width = 0;                            // ancho de la imagen entregada, en píxeles
    int height = 0;                           // alto de la imagen entregada, en píxeles
    PixelFormat sensor_pattern = PixelFormat::Mono;   // patrón en el ORIGEN del sensor
    int roi_start_x = 0;                      // StartX: origen del recorte en el sensor
    int roi_start_y = 0;                      // StartY: origen del recorte en el sensor
    int bin = 1;                              // binning de la cámara
    FlipMode acquisition_flip = FlipMode::None;       // volteo de la cámara (la fuente NO lo corrige)
    std::string colour_format;                // "RAW8" o "RAW16"
    bool raw_mosaic = false;                  // true si el fichero trae el mosaico sin debayer
    std::optional<std::string> output_format; // "AVI", "PNG"... (sin el "*.")
    std::optional<std::uint64_t> frame_count; // número de fotogramas declarado (solo vídeo)
    std::optional<TimePoint> start_capture;   // inicio de la captura (solo vídeo)
    std::optional<TimePoint> end_capture;     // fin de la captura (solo vídeo)
    std::optional<Nanos> frame_period;        // periodo entre fotogramas: calculado o configurado
    bool is_live = false;                     // true si es una cámara en directo
};

/// Un fotograma completo.
struct Frame
{
    std::uint64_t index = 0;                  // 0, 1, 2... contados desde el primer NNNN de la serie
    dpot::common::Frame image;                // 1 canal, uint16 en escala de 16 bits (8 bits x257)
    PixelFormat pixel_format = PixelFormat::Mono;     // fase Bayer del píxel (0,0) de image
    int bits_per_sample = 8;                  // bits válidos que dio la cámara (8 con RAW8)
    std::uint32_t white_level = 255;          // valor de saturación en unidades RAW del sensor
    AcquisitionSettings acquisition;          // ajustes de ESTE fotograma
    FrameTime time;                           // hora estimada de este fotograma
    std::shared_ptr<const SeriesInfo> series; // metadatos de la serie, compartidos

    /// Vista cv::Mat (CV_16UC1) sobre image.px, sin copiar datos. Solo para lectura; válida mientras
    /// viva este Frame. Devuelve una matriz vacía si no hay píxeles.
    cv::Mat view() const noexcept;
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 3: CONVERSIÓN DE ESCALAS

/// Factor entre unidades raw y la escala de dpot: 257 si la imagen es de 8 bits, 1 si es de 16.
std::uint32_t scale_factor(const Frame& frame) noexcept;

/// Pasa un valor de la escala de dpot (image.px) a unidades raw del sensor.
std::uint32_t to_raw(const Frame& frame, std::uint32_t scaled) noexcept;

/// Pasa un valor en unidades raw del sensor a la escala de dpot (image.px).
std::uint32_t to_scaled(const Frame& frame, std::uint32_t raw) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// PASO 4: FASE BAYER

/// Patrón en el píxel (0,0) del recorte, a partir del patrón del sensor y de StartX/StartY.
/// Mono se devuelve tal cual. Los patrones desconocidos también se devuelven sin cambios.
PixelFormat bayer_format_at(PixelFormat sensor_pattern, int roi_start_x, int roi_start_y) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// PASO 5: PARSER DEL .txt DE ASICAP

/// Resultado de leer un .txt de ASICap. Si ok == false, error nombra el problema.
struct AsicapParseResult
{
    bool ok = false;                          // true si el fichero se leyó y tenía lo obligatorio
    std::string error;                        // motivo del fallo; vacío si ok
    SeriesInfo series;                        // campos de serie que trae el .txt
    AcquisitionSettings acquisition;          // ajustes de ESTE fotograma
    std::optional<int> time_zone;             // TimeZone (solo vídeo)
    std::vector<std::string> warnings;        // avisos no fatales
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

/// Convierte "AAAA-MM-DDTHH:MM:SS[.fracción]Z" a UTC. nullopt si el texto no encaja o la fecha no existe.
std::optional<TimePoint> parse_iso_utc(const std::string& text);

/// Regla 1 (frame_times.csv): hora de escritura del PNG menos 0,65 s, incertidumbre 0,45 s.
FrameTime time_from_frames_csv(TimePoint write_time);

/// Regla 2 (carpeta de sesión): inicio + 0,5 s + índice × periodo, incertidumbre 0,5 s.
FrameTime time_from_session(TimePoint session_start, Nanos period, std::uint64_t index);

/// Regla 3 (nombre del fichero): t0 + 3 s + índice × periodo, incertidumbre 3 s.
/// t0 es el inicio de la ventana de 6 s que codifica el nombre (HHMM + d × 6 s).
FrameTime time_from_filename(TimePoint t0, Nanos period, std::uint64_t index);

/// Regla AVI: interpolación entre inicio y fin. Periodo = (fin - inicio) / (frame_count - 1).
FrameTime time_from_avi(TimePoint start, TimePoint end, std::uint64_t frame_count, std::uint64_t index);

// ---------------------------------------------------------------------------------------------------------------------
// PASO 8: INTERFAZ

/// Resultado de open(). Por defecto, no abierto.
struct OpenResult
{
    bool ok = false;                          // true si la fuente está lista para leer
    std::string message;                      // motivo si ok == false
    std::vector<std::string> warnings;        // avisos que no impiden abrir
};

/// Resultado de read(). Por defecto Fatal, para que una lectura sin rellenar nunca parezca válida.
struct ReadResult
{
    ReadStatus status = ReadStatus::Fatal;
    std::shared_ptr<const Frame> frame;       // no nulo solo si status == Ok
    std::uint64_t index = 0;                  // índice al que se refiere (también en Corrupt)
    std::string message;                      // diagnóstico legible
    std::vector<std::string> warnings;        // avisos de este fotograma
};

/// Contadores de una fuente. Todos empiezan en cero.
struct SourceStats
{
    std::uint64_t delivered = 0;              // fotogramas entregados como Ok
    std::uint64_t corrupt = 0;                // lecturas que dieron Corrupt
    std::uint64_t dropped = 0;                // fotogramas saltados por PacedSource en Realtime
    std::uint64_t dropped_decoded = 0;        // de los saltados, los que hubo que decodificar
};

/// Capacidad OPCIONAL: saltar hacia delante sin decodificar los fotogramas intermedios.
class SkippableFrameSource
{
public:
    virtual ~SkippableFrameSource() = default;

    /// Solo hacia delante. Devuelve false, sin cambiar nada, si index es menor que el siguiente índice.
    /// Si index está más allá del final, el siguiente read() devuelve EndOfSource.
    virtual bool skip_to(std::uint64_t index) noexcept = 0;
};

/// Contrato que cumplen todas las fuentes de fotogramas (contrato §4 y §5).
///
/// GARANTÍAS
/// - Ninguna operación lanza excepciones. Los errores viajan en OpenResult y ReadResult.
/// - read() admite un solo consumidor.
/// - Las fuentes de fichero no devuelven Timeout. Solo PacedSource en modo Realtime puede
///   devolverlo, cuando la espera hasta la hora de un fotograma supera el timeout (§4).
/// - EndOfSource es definitivo e idempotente: las lecturas posteriores devuelven lo mismo.
/// - read() sin un open() correcto previo devuelve Fatal.
/// - close() libera recursos. Un open() posterior reinicia desde el primer fotograma y
///   borra cualquier petición de parada anterior.
/// - request_stop() puede llamarse desde cualquier hilo. Despierta un read() bloqueado, que
///   devuelve EndOfSource.
class FrameSource
{
public:
    virtual ~FrameSource() = default;

    /// Prepara la fuente. No lanza. Si ok == false, message explica el motivo.
    virtual OpenResult open() noexcept = 0;

    /// Libera recursos. Seguro llamarlo aunque la fuente no esté abierta.
    virtual void close() noexcept = 0;

    /// Metadatos de la serie. Solo válidos tras un open() correcto; si no, nullptr.
    virtual std::shared_ptr<const SeriesInfo> series_info() const noexcept = 0;

    /// Devuelve el siguiente fotograma. timeout solo importa en directo y en Realtime.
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

/// Fuente que sirve una lista de fotogramas ya construidos en memoria.
class MemoryFrameSource final : public FrameSource
{
public:
    /// Guarda la lista. No abre nada todavía: eso lo hace open().
    explicit MemoryFrameSource(std::vector<std::shared_ptr<const Frame>> frames);

    OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const SeriesInfo> series_info() const noexcept override;
    ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    SourceStats stats() const noexcept override;

private:
    std::vector<std::shared_ptr<const Frame>> frames_;   // fotogramas, en orden
    std::size_t cursor_ = 0;                             // posición del siguiente fotograma
    bool opened_ = false;                                // true entre un open() correcto y el siguiente close()
    std::atomic<bool> stop_requested_{false};            // parada pedida desde otro hilo
    SourceStats stats_{};
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 10: RITMO

/// Fast: entrega sin esperar y sin descartar. Realtime: sigue el reloj y descarta lo atrasado.
enum class PaceMode { Fast, Realtime };

/// Reloj inyectable. En producción, steady_clock real; en tests, un reloj controlado.
class Clock
{
public:
    virtual ~Clock() = default;
    /// Instante actual.
    virtual std::chrono::steady_clock::time_point now() const = 0;
    /// Bloquea hasta el instante t (o vuelve antes si el reloj de prueba lo permite).
    virtual void sleep_until(std::chrono::steady_clock::time_point t) = 0;
};

/// Reloj real basado en steady_clock.
std::shared_ptr<Clock> make_real_clock();

/// Envuelve una fuente y fija el ritmo fuera de ella (contrato §4).
///
/// - Fast: entrega tal cual, sin esperar y sin descartar.
/// - Realtime: exige frame_period en la serie. El fotograma i se reproduce en
///   ancla + i * periodo / velocidad. Si el reloj va por delante, salta hasta el que toca
///   (los saltados suman a dropped). Si el fotograma aún no ha llegado, espera; si la espera
///   supera el timeout, devuelve Timeout.
class PacedSource final : public FrameSource
{
public:
    /// inner: fuente a envolver. speed_factor: 2.0 reproduce al doble de velocidad.
    /// clock: nullptr usa el reloj real.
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

    /// Espera hasta `t` en trozos cortos, comprobando la parada entre trozos.
    /// Devuelve false si se pidió parar mientras esperaba.
    bool wait_until(std::chrono::steady_clock::time_point t) noexcept;

    /// Avanza hasta `target` sin entregar nada. Usa skip_to si la fuente lo ofrece; si no, lee y descarta.
    /// Devuelve un resultado solo si la fuente se acaba o falla por el camino; nullopt si todo fue bien.
    std::optional<ReadResult> skip_forward(std::uint64_t target, std::chrono::milliseconds timeout) noexcept;

    std::unique_ptr<FrameSource> inner_;      // fuente envuelta (la posee este objeto)
    PaceMode mode_;
    double speed_factor_;
    std::shared_ptr<Clock> clock_;

    bool opened_ = false;
    bool anchor_set_ = false;                 // true una vez fijado el ancla (primera lectura)
    std::chrono::steady_clock::time_point anchor_{};
    Nanos period_{0};                         // periodo de la serie (solo Realtime)
    std::uint64_t next_index_ = 0;            // siguiente índice pendiente de entregar o descartar
    std::atomic<bool> stop_requested_{false};
    SourceStats stats_{};                     // solo dropped y dropped_decoded; el resto viene de inner_
};

// ---------------------------------------------------------------------------------------------------------------------
// PASO 11: SECUENCIA DE PNG

/* JAVI
/// Configuración de PngSequenceSource.
struct PngSequenceConfig
{
    std::string directory;                    // carpeta con los PNG (y sus .txt)
    std::optional<std::string> camera_id;     // si falta, se usa el del .txt o el del tamaño
    std::optional<Nanos> frame_period;        // obligatorio para horas por sesión y por nombre
    std::optional<std::string> series_txt;    // .txt de la serie, si viene de un AVI convertido
    std::optional<SeriesInfo> manual_series;  // campos mínimos si no hay ningún .txt (§6.1)
    std::optional<AcquisitionSettings> manual_acquisition; // ajustes si no hay ningún .txt
};

/// Lee una carpeta de fotogramas AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG con sus .txt de ASICap.
/// La hora de cada fotograma la resuelve dpot::io::captureTime (CSV > sesión > nombre).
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
    /// Un fichero de la secuencia.
    struct Entry
    {
        std::uint64_t number = 0;             // NNNN del nombre
        std::string png_path;                 // ruta completa del PNG
        std::string txt_path;                 // ruta del .txt, vacía si no existe
    };

    /// Hora del fotograma `e` (índice `index`). Si la serie es un vídeo convertido, usa inicio y fin;
    /// si no, pregunta a captureTime. `source` devuelve de dónde salió la hora, para los avisos.
    /// Lee disco (frame_times.csv), así que no es noexcept.
    FrameTime time_for(const Entry& e, std::uint64_t index, dpot::io::TimeSource& source) const;

    /// true si la serie es un vídeo convertido con inicio, fin y número de fotogramas.
    bool uses_avi_rule() const;

    PngSequenceConfig config_;
    std::vector<Entry> entries_;              // ficheros ordenados por NNNN, sin duplicados
    std::shared_ptr<const SeriesInfo> series_; // metadatos de la serie
    std::uint64_t first_number_ = 0;          // NNNN del primer fichero: index = NNNN - first_number_
    std::uint64_t next_index_ = 0;            // índice del siguiente fotograma a entregar
    std::size_t cursor_ = 0;                  // posición del siguiente fichero en entries_
    bool opened_ = false;
    bool avi_consistent_ = true;              // false si frame_count no coincide con los PNG
    bool csv_present_ = false;                // true si hay frame_times.csv en la carpeta o en un padre
    FrameTime base_time_;                     // hora del fotograma 0, para since_series_start
    AcquisitionSettings last_acquisition_;    // ajustes del último fotograma (o heredados)
    std::atomic<bool> stop_requested_{false};
    SourceStats stats_{};
};

/// Valida la cabecera IHDR de un PNG (33 bytes) antes de decodificarlo.
/// Devuelve el motivo del fallo, o cadena vacía si la cabecera es válida.
/// expected_width/expected_height <= 0 desactivan la comprobación de tamaño.
std::string validate_png_header(const std::uint8_t* bytes, std::size_t size,
                                int expected_width, int expected_height);
*/

//MANULO

/// Datos mínimos opcionales si ningún fotograma tiene .txt asociado.
struct FallbackSeriesParams {
    int width = 0;
    int height = 0;
    int bits_per_sample = 8;
    std::uint32_t white_level = 255;
    PixelFormat sensor_pattern = PixelFormat::Mono;
    int roi_start_x = 0;
    int roi_start_y = 0;
    int bin = 1;
    FlipMode acquisition_flip = FlipMode::None;
    std::string colour_format = "RAW8";
    bool raw_mosaic = false;
    AcquisitionSettings default_acquisition{};
};

struct PngSequenceConfig {
    std::filesystem::path directory;
    std::optional<std::string> camera_id;
    std::optional<std::chrono::nanoseconds> frame_period;
    std::optional<std::filesystem::path> series_txt;
    std::optional<FallbackSeriesParams> fallback_params;
    bool require_period = false; // true cuando lo envuelve PacedSource en modo Realtime
};

class PngSequenceSource final : public FrameSource, public SkippableFrameSource {
public:
    explicit PngSequenceSource(PngSequenceConfig config) noexcept;
    ~PngSequenceSource() override = default;

    [[nodiscard]] OpenResult open() noexcept override;
    void close() noexcept override;

    [[nodiscard]] std::shared_ptr<const SeriesInfo> series_info() const noexcept override;
    [[nodiscard]] ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;

    [[nodiscard]] bool is_live() const noexcept override { return false; }
    [[nodiscard]] SourceStats stats() const noexcept override;

    [[nodiscard]] SkippableFrameSource* skipper() noexcept override { return this; }
    bool skip_to(std::uint64_t index) noexcept override;

private:
    struct FrameEntry {
        std::uint64_t nnnn = 0;
        std::uint64_t index = 0;
        bool is_gap = false;
        std::filesystem::path png_path;
        std::optional<std::filesystem::path> txt_path;
    };

    PngSequenceConfig config_;
    bool is_open_ = false;
    std::atomic<bool> stop_requested_{false};
    std::shared_ptr<const SeriesInfo> series_;
    std::vector<FrameEntry> timeline_;
    std::size_t cursor_ = 0;
    SourceStats stats_{};

    std::optional<AcquisitionSettings> last_acquisition_;
    std::optional<AcquisitionSettings> first_valid_acquisition_;
    std::optional<std::chrono::system_clock::time_point> first_frame_utc_;
    TimeBasis first_frame_basis_ = TimeBasis::None;
};

// ---------------------------------------------------------------------------------------------------------------------
// PRUEBA DE ARRANQUE

/// Mensaje de prueba del arranque. Puede borrarse cuando haya fuentes reales en uso.
std::string hello_message();

} // namespace frame_source