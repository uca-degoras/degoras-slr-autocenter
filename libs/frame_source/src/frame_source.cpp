// C++ INCLUDES
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include <filesystem>   // std::filesystem: recorrer la carpeta de la secuencia
#include <iterator>     // std::begin, std::end
#include <cstdio>       // std::snprintf (lo usan los tests)

#include "io/png_io.h"  // dpot::io::loadFrame y dpot::io::saveFrame8 (dpot)

// THIRD PARTY INCLUDES
#include <opencv2/core.hpp>

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace frame_source
{

// ---------------------------------------------------------------------------------------------------------------------
// AUXILIARES (privadas a este .cpp)

namespace
{

/// Quita espacios, tabuladores y el \r de los finales CRLF, al principio y al final.
std::string trim(const std::string& s)
{
    const auto begin = std::find_if_not(s.begin(), s.end(),
                                        [](unsigned char c) { return std::isspace(c) != 0; });
    const auto end   = std::find_if_not(s.rbegin(), s.rend(),
                                        [](unsigned char c) { return std::isspace(c) != 0; }).base();
    return (begin < end) ? std::string(begin, end) : std::string();
}

/// Parte un texto por un separador completo. "a -- b" con " -- " -> {"a", "b"}.
std::vector<std::string> split_string(const std::string& text, const std::string& separator)
{
    std::vector<std::string> parts;

    if (separator.empty())
    {
        parts.push_back(text);
        return parts;
    }

    std::size_t start = 0;
    while (true)
    {
        const std::size_t pos = text.find(separator, start);
        if (pos == std::string::npos)
        {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + separator.size();
    }
    return parts;
}

/// Lee el fichero entero. Modo binario: los CRLF llegan tal cual y trim() los limpia.
std::optional<std::string> read_text_file(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;

    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/// Convierte un texto a número completo. False si está vacío, sobra o falta algo.
/// Sirve para int, std::uint64_t y double.
template <typename T>
bool parse_number(const std::string& s, T& out)
{
    const char* first = s.data();
    const char* last  = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);
    return !s.empty() && ec == std::errc() && ptr == last;
}

/// Lee todas las líneas 'clave = valor' y la primera cabecera [modelo].
/// Devuelve el mapa de claves (la última gana, con aviso) y deja en camera_id el id de la cámara:
/// primero por la cabecera; si no encaja, por "Capture Area Size" con sensor completo.
std::map<std::string, std::string> split_keys(const std::string& text,
                                              std::string& camera_id,
                                              std::vector<std::string>& warnings)
{
    std::map<std::string, std::string> kv;
    std::istringstream lines(text);
    std::string line;

    std::string header;
    bool header_seen = false;

    // 1. Claves y cabecera
    while (std::getline(lines, line))
    {
        line = trim(line);
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']')
        {
            if (!header_seen)
            {
                header = trim(line.substr(1, line.size() - 2));
                header_seen = true;
            }
            continue;
        }

        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;          // línea sin formato: se ignora

        const std::string key   = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));

        if (kv.count(key))
            warnings.push_back("clave repetida: " + key);
        kv.insert_or_assign(key, value);
    }

    // 2. Id por cabecera (tabla del contrato §3.1)
    camera_id.clear();
    if (header_seen)
    {
        if (header == "ZWO ASI2600MM Pro")     camera_id = "ASI2600MM";
        else if (header == "ZWO ASI585MC Pro") camera_id = "ASI585MC";
        else warnings.push_back("Cabecera de cámara desconocida: '" + header + "'");
    }

    // 3. Respaldo por resolución de sensor completo, solo si la cabecera no dio id
    if (camera_id.empty())
    {
        const auto area_it = kv.find("Capture Area Size");
        if (area_it != kv.end())
        {
            const std::vector<std::string> parts = split_string(area_it->second, " * ");
            int width = 0;
            int height = 0;
            if (parts.size() == 2 &&
                parse_number(trim(parts[0]), width) &&
                parse_number(trim(parts[1]), height))
            {
                if (width == 6248 && height == 4176)      camera_id = "ASI2600MM";
                else if (width == 3840 && height == 2160) camera_id = "ASI585MC";
            }
        }
    }

    if (camera_id.empty())
        warnings.push_back("No se pudo identificar la cámara (cabecera ni resolución conocidas)");

    return kv;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// PASO 2: Frame

cv::Mat Frame::view() const noexcept
{
    if (image.px.empty())
        return cv::Mat();

    // OpenCV pide un puntero no const. La vista es de solo lectura por convención (contrato §2.2).
    return cv::Mat(image.height, image.width, CV_16UC1,
                   const_cast<std::uint16_t*>(image.px.data()));
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 3: CONVERSIÓN DE ESCALAS

std::uint32_t scale_factor(const Frame& frame) noexcept
{
    return frame.image.bitDepth == 8 ? 257u : 1u;
}

std::uint32_t to_raw(const Frame& frame, std::uint32_t scaled) noexcept
{
    return scaled / scale_factor(frame);
}

std::uint32_t to_scaled(const Frame& frame, std::uint32_t raw) noexcept
{
    return raw * scale_factor(frame);
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 4: FASE BAYER

namespace
{

/// Color (R, G o B) del píxel (x, y) de un patrón de sensor. x e y valen 0 o 1.
char color_at(PixelFormat pattern, int x, int y)
{
    // Orden: (0,0), (1,0), (0,1), (1,1)
    static constexpr char rggb[4] = {'R', 'G', 'G', 'B'};
    static constexpr char grbg[4] = {'G', 'R', 'B', 'G'};
    static constexpr char gbrg[4] = {'G', 'B', 'R', 'G'};
    static constexpr char bggr[4] = {'B', 'G', 'G', 'R'};

    switch (pattern)
    {
        case PixelFormat::BayerRGGB: return rggb[y * 2 + x];
        case PixelFormat::BayerGRBG: return grbg[y * 2 + x];
        case PixelFormat::BayerGBRG: return gbrg[y * 2 + x];
        case PixelFormat::BayerBGGR: return bggr[y * 2 + x];
        default:                     return '?';
    }
}

} // namespace

PixelFormat bayer_format_at(PixelFormat sensor_pattern, int roi_start_x, int roi_start_y) noexcept
{
    if (sensor_pattern == PixelFormat::Mono)
        return PixelFormat::Mono;

    // El píxel (0,0) del recorte es el (px, py) del sensor. Con los tres colores de la esquina
    // superior izquierda del recorte se identifica el patrón resultante.
    const int px = roi_start_x & 1;
    const int py = roi_start_y & 1;
    const char c00 = color_at(sensor_pattern, px, py);
    const char c10 = color_at(sensor_pattern, px ^ 1, py);
    const char c01 = color_at(sensor_pattern, px, py ^ 1);

    if (c00 == 'R' && c10 == 'G' && c01 == 'G') return PixelFormat::BayerRGGB;
    if (c00 == 'G' && c10 == 'R' && c01 == 'B') return PixelFormat::BayerGRBG;
    if (c00 == 'G' && c10 == 'B' && c01 == 'R') return PixelFormat::BayerGBRG;
    if (c00 == 'B' && c10 == 'G' && c01 == 'G') return PixelFormat::BayerBGGR;
    return sensor_pattern;                          // patrón no reconocido: se devuelve tal cual
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 5: PARSER DEL .txt DE ASICAP

AsicapParseResult parse_asicap_txt(const std::string& path)
{
    AsicapParseResult res;

    // ---- 1. Leer el fichero ----
    const std::optional<std::string> text = read_text_file(path);
    if (!text)
    {
        res.error = "No se puede abrir el fichero: " + path;
        return res;
    }

    // ---- 2. Claves, cabecera y camera_id ----
    std::string camera_id;
    const std::map<std::string, std::string> keys = split_keys(*text, camera_id, res.warnings);

    // ---- 3. Claves obligatorias (§3.1): si falta alguna, se nombran todas ----
    const std::vector<std::string> required = {
        "Exposure", "Gain", "Bin", "Capture Area Size", "Colour Format", "StartX", "StartY", "Flip"};

    std::string missing;
    for (const auto& name : required)
        if (!keys.count(name))
            missing += (missing.empty() ? "" : ", ") + name;

    if (!missing.empty())
    {
        res.error = "Faltan claves obligatorias: " + missing;
        return res;
    }

    // Lector de obligatorias: si el valor no se entiende, deja el nombre de la clave en res.error.
    auto required_number = [&](const char* key, auto& out) -> bool
    {
        if (parse_number(keys.at(key), out))
            return true;
        res.error = std::string("Valor no válido en '") + key + "': '" + keys.at(key) + "'";
        return false;
    };

    // ---- SeriesInfo ----
    res.series.source_name = path;
    res.series.camera_id   = camera_id;   // vacío si no se identificó (ya hay aviso)

    // "6248 * 4176" -> width, height
    const std::vector<std::string> area = split_string(keys.at("Capture Area Size"), " * ");
    if (area.size() != 2 ||
        !parse_number(trim(area[0]), res.series.width) ||
        !parse_number(trim(area[1]), res.series.height))
    {
        res.error = "Capture Area Size no válido: '" + keys.at("Capture Area Size") + "'";
        return res;
    }

    if (!required_number("StartX", res.series.roi_start_x)) return res;
    if (!required_number("StartY", res.series.roi_start_y)) return res;
    if (!required_number("Bin",    res.series.bin))         return res;

    res.series.colour_format = keys.at("Colour Format");

    // Raw Format (opcional, por defecto OFF) y Debayer Type (opcional, por defecto NONE)
    const std::string raw_format = keys.count("Raw Format")    ? keys.at("Raw Format")    : "OFF";
    const std::string debayer    = keys.count("Debayer Type")  ? keys.at("Debayer Type")  : "NONE";

    res.series.raw_mosaic = (raw_format == "ON");

    if (debayer == "NONE")
        res.series.sensor_pattern = PixelFormat::Mono;
    else if (debayer == "RGGB")
        res.series.sensor_pattern = PixelFormat::BayerRGGB;
    else
        res.warnings.push_back("Debayer Type desconocido: '" + debayer + "'; se trata como Mono");

    if (raw_format == "OFF" && debayer != "NONE")
        res.warnings.push_back("Debayer Type = " + debayer +
                               " con Raw Format = OFF: el fichero podría venir ya con debayer");

    // Flip: en ASICap solo aparecen Horizon y None
    const std::string flip = keys.at("Flip");
    if (flip == "None")          res.series.acquisition_flip = FlipMode::None;
    else if (flip == "Horizon")  res.series.acquisition_flip = FlipMode::Horizontal;
    else res.warnings.push_back("Flip desconocido: '" + flip + "'; se usa None");

    // ---- Solo vídeo (AVI) ----

    // "*.AVI" -> "AVI"
    if (keys.count("Output Format"))
    {
        std::string fmt = keys.at("Output Format");
        if (fmt.rfind("*.", 0) == 0)
            fmt.erase(0, 2);
        res.series.output_format = fmt;
    }

    if (keys.count("FrameCount"))
    {
        std::uint64_t n = 0;
        if (parse_number(keys.at("FrameCount"), n))
            res.series.frame_count = n;
        else
            res.warnings.push_back("FrameCount no válido: '" + keys.at("FrameCount") + "'");
    }

    // Horas del AVI: las convierte parse_iso_utc (paso 7). Si no se entienden, se avisa.
    if (keys.count("StartCapture"))
    {
        res.series.start_capture = parse_iso_utc(keys.at("StartCapture"));
        if (!res.series.start_capture)
            res.warnings.push_back("StartCapture no válido: '" + keys.at("StartCapture") + "'");
    }
    if (keys.count("EndCapture"))
    {
        res.series.end_capture = parse_iso_utc(keys.at("EndCapture"));
        if (!res.series.end_capture)
            res.warnings.push_back("EndCapture no válido: '" + keys.at("EndCapture") + "'");
    }

    // frame_period no viene en el .txt: lo configura PngSequenceConfig
    res.series.is_live = false;

    // ---- AcquisitionSettings (de ESTE fotograma) ----

    // Exposure: "100ms", "1us" o "2s" -> segundos
    const std::string exp = keys.at("Exposure");
    const std::size_t exp_unit_at = exp.find_first_not_of("0123456789.-+");
    const std::string exp_unit = (exp_unit_at == std::string::npos) ? std::string() : trim(exp.substr(exp_unit_at));
    double exp_value = 0.0;
    if (exp_unit_at == std::string::npos ||
        !parse_number(exp.substr(0, exp_unit_at), exp_value) ||
        (exp_unit != "us" && exp_unit != "ms" && exp_unit != "s"))
    {
        res.error = "Exposure no válida: '" + exp + "'";
        return res;
    }
    res.acquisition.exposure_s = (exp_unit == "us") ? exp_value * 1e-6
                               : (exp_unit == "ms") ? exp_value * 1e-3
                               : exp_value;

    if (!required_number("Gain", res.acquisition.gain)) return res;

    // Temperature: "9.5 C" -> 9.5. Si la unidad no es C se avisa y se ignora.
    if (keys.count("Temperature"))
    {
        const std::string t = keys.at("Temperature");
        const std::size_t unit_at = t.find_first_not_of("0123456789.-+");
        double t_value = 0.0;
        if (unit_at != std::string::npos &&
            parse_number(t.substr(0, unit_at), t_value) &&
            trim(t.substr(unit_at)) == "C")
            res.acquisition.sensor_temp_c = t_value;
        else
            res.warnings.push_back("Temperature no válida: '" + t + "'");
    }

    // Brightness: solo informativo, no se resta como nivel de negro
    if (keys.count("Brightness"))
    {
        int b = 0;
        if (parse_number(keys.at("Brightness"), b))
            res.acquisition.black_level = b;
        else
            res.warnings.push_back("Brightness no válido: '" + keys.at("Brightness") + "'");
    }

    // ---- Otros campos ----
    if (keys.count("TimeZone"))
    {
        int tz = 0;
        if (parse_number(keys.at("TimeZone"), tz))
            res.time_zone = tz;
        else
            res.warnings.push_back("TimeZone no válido: '" + keys.at("TimeZone") + "'");
    }

    if (res.time_zone && *res.time_zone != 0)
    res.warnings.push_back("TimeZone = " + std::to_string(*res.time_zone) +
                            ": no se aplica desfase porque las horas del .txt llevan Z (UTC)");

    if (keys.count("Timestamp Frames") && keys.at("Timestamp Frames") == "ON")
        res.warnings.push_back("Timestamp Frames = ON: ASICap podría haber dibujado la hora sobre la imagen");

    res.ok = true;
    return res;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 6: GEOMETRÍA

std::vector<std::string> check_geometry(const std::string& camera_id, int width, int height,
                                        int roi_start_x, int roi_start_y)
{
    std::vector<std::string> warnings;

    // ---- 0. Valores imposibles: no tiene sentido seguir ----
    if (width <= 0 || height <= 0)
    {
        warnings.push_back("Tamaño de imagen no válido: " +
                           std::to_string(width) + " x " + std::to_string(height));
        return warnings;
    }
    if (roi_start_x < 0 || roi_start_y < 0)
    {
        warnings.push_back("Origen de recorte no válido: StartX=" + std::to_string(roi_start_x) +
                           ", StartY=" + std::to_string(roi_start_y));
        return warnings;
    }

    // ---- 1. Tabla de sensores completos (contrato §3.1) ----
    // Cada entrada: identificador de calibración y tamaño del sensor en píxeles.
    struct SensorSize
    {
        const char* id;
        int w;
        int h;
    };
    static const SensorSize sensors[] = {
        {"ASI2600MM", 6248, 4176},
        {"ASI585MC",  3840, 2160},
    };

    // Sensor de la cámara que dice camera_id (nullptr si no está en la tabla)
    const SensorSize* declared = nullptr;
    for (const auto& s : sensors)
        if (camera_id == s.id)
            declared = &s;

    // ---- 2. Coherencia: si la imagen es de sensor completo, ¿es la cámara que dice camera_id? ----
    const SensorSize* full_for_size = nullptr;
    for (const auto& s : sensors)
        if (width == s.w && height == s.h)
            full_for_size = &s;

    if (full_for_size && camera_id != full_for_size->id)
    {
        warnings.push_back("camera_id '" + camera_id + "' no casa con la imagen de sensor completo " +
                           std::to_string(width) + "x" + std::to_string(height) +
                           " (corresponde a '" + full_for_size->id + "'): la calibración sería errónea");
    }

    // ---- 3. Id desconocido: no se puede comprobar el recorte, y el contrato dice que no se avisa ----
    if (!declared)
        return warnings;

    // ---- 4. El recorte tiene que caber en el sensor de la cámara declarada ----
    // Con sensor completo y StartX/StartY distintos de 0, esta regla también salta.
    // Se usa >, no >=: el borde derecho e inferior puede tocar el borde del sensor.
    if (roi_start_x + width > declared->w)
    {
        warnings.push_back("El recorte no cabe en el sensor de " + camera_id +
                           ": StartX + ancho = " + std::to_string(roi_start_x + width) +
                           " > " + std::to_string(declared->w));
    }
    if (roi_start_y + height > declared->h)
    {
        warnings.push_back("El recorte no cabe en el sensor de " + camera_id +
                           ": StartY + alto = " + std::to_string(roi_start_y + height) +
                           " > " + std::to_string(declared->h));
    }

    return warnings;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 7: HORAS (pendiente)


namespace // AUXILIARES
{

/// Desplaza un instante por una duración, convirtiéndola a la resolución de system_clock.
TimePoint shift(TimePoint t, Nanos d)
{
    return t + std::chrono::duration_cast<std::chrono::system_clock::duration>(d);
}

/// True si el texto no está vacío y todos sus caracteres son dígitos 0-9.
bool all_digits(const std::string& s)
{
    return !s.empty() && std::all_of(s.begin(), s.end(),
                                     [](unsigned char c) { return std::isdigit(c) != 0; });
}

} // namespace

std::optional<TimePoint> parse_iso_utc(const std::string& text)
{
    // Formato: AAAA-MM-DDTHH:MM:SS, con fracción opcional de 1 a 9 cifras, y termina en 'Z' (UTC).
    if (text.size() < 20 || text.back() != 'Z')
        return std::nullopt;

    if (text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':')
        return std::nullopt;

    // Trocear cada campo por sus posiciones fijas
    const std::string ys  = text.substr(0, 4);
    const std::string mos = text.substr(5, 2);
    const std::string ds  = text.substr(8, 2);
    const std::string hs  = text.substr(11, 2);
    const std::string mis = text.substr(14, 2);
    const std::string sss = text.substr(17, 2);

    if (!all_digits(ys) || !all_digits(mos) || !all_digits(ds) ||
        !all_digits(hs) || !all_digits(mis) || !all_digits(sss))
        return std::nullopt;

    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    parse_number(ys, y);
    parse_number(mos, mo);
    parse_number(ds, d);
    parse_number(hs, h);
    parse_number(mis, mi);
    parse_number(sss, s);

    // Fracción de segundo: lo que hay entre los segundos y la 'Z'
    Nanos frac{0};
    const std::string tail = text.substr(19, text.size() - 20);
    if (!tail.empty())
    {
        if (tail[0] != '.' || tail.size() < 2 || tail.size() > 10)
            return std::nullopt;

        const std::string digits = tail.substr(1);
        if (!all_digits(digits))
            return std::nullopt;

        std::int64_t v = 0;
        parse_number(digits, v);
        // Completar hasta 9 cifras: "5" = 0,5 s = 500 000 000 ns
        for (std::size_t i = digits.size(); i < 9; ++i)
            v *= 10;
        frac = Nanos{v};
    }

    // Rangos. year_month_day::ok() rechaza también días inexistentes (30 de febrero, etc.)
    if (mo < 1 || mo > 12 || h > 23 || mi > 59 || s > 59)
        return std::nullopt;

    using namespace std::chrono;
    const year_month_day ymd{year{y}, month{static_cast<unsigned>(mo)}, day{static_cast<unsigned>(d)}};
    if (!ymd.ok())
        return std::nullopt;

    // Días desde 1970-01-01 + horas, minutos y segundos, todo convertido a la resolución de system_clock
    const auto whole = sys_days{ymd}.time_since_epoch() + hours{h} + minutes{mi} + seconds{s};
    return TimePoint{duration_cast<system_clock::duration>(whole) +
                     duration_cast<system_clock::duration>(frac)};
}

FrameTime time_from_frames_csv(TimePoint write_time)
{
    // Regla 1: el CSV guarda cuándo se ESCRIBIÓ el PNG. La exposición fue anterior, por eso se resta 0,65 s.
    FrameTime t;
    t.utc = shift(write_time, std::chrono::milliseconds(-650));
    t.uncertainty = std::chrono::milliseconds(450);
    t.quality = TimeQuality::Estimated;
    t.basis = TimeBasis::FramesCsv;
    return t;
}

FrameTime time_from_session(TimePoint session_start, Nanos period, std::uint64_t index)
{
    // Regla 2: inicio de la captura (al segundo, según la carpeta) + 0,5 s + índice × periodo.
    // session_start debe venir ya truncado al segundo: lo hace quien construye la carpeta.
    FrameTime t;
    t.utc = shift(session_start,
                  std::chrono::milliseconds(500) + period * static_cast<std::int64_t>(index));
    t.uncertainty = std::chrono::milliseconds(500);
    t.quality = TimeQuality::Estimated;
    t.basis = TimeBasis::SessionFolder;
    return t;
}

FrameTime time_from_filename(TimePoint t0, Nanos period, std::uint64_t index)
{
    // Regla 3: t0 es el INICIO de la ventana de 6 s que codifica el nombre (HHMM + d × 6 s),
    // no HHMM. Quien llama lo calcula al parsear el nombre (paso 11).
    // Sumamos 3 s, que es el centro de esa ventana, más índice × periodo.
    FrameTime t;
    t.utc = shift(t0, std::chrono::seconds(3) + period * static_cast<std::int64_t>(index));
    t.uncertainty = std::chrono::seconds(3);
    t.quality = TimeQuality::Estimated;
    t.basis = TimeBasis::FileName;
    return t;
}

FrameTime time_from_avi(TimePoint start, TimePoint end, std::uint64_t frame_count, std::uint64_t index)
{
    FrameTime t;
    t.quality = TimeQuality::Estimated;
    t.basis = TimeBasis::SeriesStartEnd;

    // Sin fotogramas no hay nada que datar
    if (frame_count == 0)
    {
        t.quality = TimeQuality::Unknown;
        t.basis = TimeBasis::None;
        return t;
    }

    const Nanos span = std::chrono::duration_cast<Nanos>(end - start);

    // Un solo fotograma: no hay periodo. El contrato dice t = start.
    // Como incertidumbre usamos la duración de la captura, porque el instante real está en algún punto de ella.
    // SUPUESTO a confirmar con Juan: el contrato no fija la incertidumbre en este caso.
    if (frame_count == 1)
    {
        t.utc = start;
        t.uncertainty = span;
        return t;
    }

    // Periodo = duración / (fotogramas - 1). La división en enteros de nanosegundos pierde menos de 1 ns.
    const Nanos period = span / static_cast<std::int64_t>(frame_count - 1);
    t.utc = shift(start, period * static_cast<std::int64_t>(index));
    t.uncertainty = period;   // el contrato: incertidumbre inicial = un periodo
    return t;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 9: MemoryFrameSource

MemoryFrameSource::MemoryFrameSource(std::vector<std::shared_ptr<const Frame>> frames)
    : frames_(std::move(frames))
{
}

OpenResult MemoryFrameSource::open() noexcept
{
    // Un open() empieza siempre de cero: cursor, contadores y parada pedida antes (contrato §4).
    stop_requested_ = false;
    cursor_ = 0;
    stats_ = SourceStats{};
    opened_ = false;

    // Sin fotogramas no hay serie que leer: se falla igual que con un directorio vacío (§7).
    if (frames_.empty())
        return OpenResult{false, "MemoryFrameSource: la lista de fotogramas está vacía", {}};

    opened_ = true;
    return OpenResult{true, "", {}};
}

void MemoryFrameSource::close() noexcept
{
    // Se conservan los fotogramas: close() solo deja la fuente cerrada hasta el siguiente open().
    opened_ = false;
    cursor_ = 0;
}

std::shared_ptr<const SeriesInfo> MemoryFrameSource::series_info() const noexcept
{
    // Solo es válido con la fuente abierta (contrato §4).
    if (!opened_ || !frames_.front())
        return nullptr;
    return frames_.front()->series;
}

ReadResult MemoryFrameSource::read(std::chrono::milliseconds) noexcept
{
    ReadResult r;

    // Garantía del contrato: leer sin open() correcto es un error fatal, no fin de serie.
    if (!opened_)
    {
        r.status = ReadStatus::Fatal;
        r.message = "read() sin open() previo";
        return r;
    }

    // Parada pedida: se mantiene hasta un nuevo open().
    if (stop_requested_)
    {
        r.status = ReadStatus::EndOfSource;
        r.message = "parada solicitada";
        return r;
    }

    // Fin de la serie. Es definitivo: las llamadas siguientes también llegan aquí.
    if (cursor_ >= frames_.size())
    {
        r.status = ReadStatus::EndOfSource;
        r.message = "fin de la serie";
        return r;
    }

    const std::size_t position = cursor_;
    ++cursor_;   // se avanza siempre, también si el fotograma está roto, para no quedarse atascado

    // Puntero nulo: lo tratamos como fotograma perdido. El índice es la posición en la lista.
    if (!frames_[position])
    {
        r.status = ReadStatus::Corrupt;
        r.index = position;
        r.message = "fotograma nulo en la posición " + std::to_string(position);
        ++stats_.corrupt;
        return r;
    }

    r.status = ReadStatus::Ok;
    r.frame = frames_[position];
    r.index = frames_[position]->index;
    ++stats_.delivered;
    return r;
}

void MemoryFrameSource::request_stop() noexcept { stop_requested_ = true; }

bool MemoryFrameSource::is_live() const noexcept { return false; }

SourceStats MemoryFrameSource::stats() const noexcept { return stats_; }

// ---------------------------------------------------------------------------------------------------------------------
// PASO 10: RITMO

namespace
{

/// Reloj real: steady_clock.
class RealClock final : public Clock
{
public:
    std::chrono::steady_clock::time_point now() const override { return std::chrono::steady_clock::now(); }
    void sleep_until(std::chrono::steady_clock::time_point t) override { std::this_thread::sleep_until(t); }
};

/// Tamaño de cada trozo de espera. Entre trozos se comprueba request_stop().
constexpr std::chrono::steady_clock::duration kWaitSlice = std::chrono::milliseconds(10);

} // namespace

std::shared_ptr<Clock> make_real_clock()
{
    return std::make_shared<RealClock>();
}

PacedSource::PacedSource(std::unique_ptr<FrameSource> inner, PaceMode mode,
                         double speed_factor, std::shared_ptr<Clock> clock)
    : inner_(std::move(inner)),
      mode_(mode),
      speed_factor_(speed_factor),
      clock_(clock ? std::move(clock) : make_real_clock())
{
}

OpenResult PacedSource::open() noexcept
{
    // Un open() empieza de cero, igual que el resto de fuentes.
    stop_requested_ = false;
    opened_ = false;
    anchor_set_ = false;
    next_index_ = 0;
    stats_ = SourceStats{};

    if (!inner_)
        return OpenResult{false, "sin fuente interna", {}};

    if (!(speed_factor_ > 0.0))
        return OpenResult{false, "speed_factor debe ser mayor que 0", {}};

    OpenResult result = inner_->open();
    if (!result.ok)
        return result;

    if (mode_ == PaceMode::Realtime)
    {
        // Sin periodo no hay horas de reproducción. No hay valor por defecto (contrato §4).
        const auto series = inner_->series_info();
        if (!series || !series->frame_period || series->frame_period->count() <= 0)
        {
            inner_->close();
            return OpenResult{false,
                              "Realtime necesita frame_period en la serie: no hay valor por defecto",
                              result.warnings};
        }
        period_ = *series->frame_period;
    }

    opened_ = true;
    return result;
}

void PacedSource::close() noexcept
{
    opened_ = false;
    anchor_set_ = false;
    if (inner_) inner_->close();
}

std::shared_ptr<const SeriesInfo> PacedSource::series_info() const noexcept
{
    return inner_ ? inner_->series_info() : nullptr;
}

std::chrono::steady_clock::time_point PacedSource::due_time(std::uint64_t index) const noexcept
{
    const double offset_ns = static_cast<double>(period_.count())
                           * static_cast<double>(index) / speed_factor_;
    return anchor_ + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                         std::chrono::nanoseconds(static_cast<std::int64_t>(offset_ns)));
}

std::uint64_t PacedSource::frame_index_at(std::chrono::steady_clock::time_point now) const noexcept
{
    if (now <= anchor_)
        return 0;

    const auto elapsed_ns = std::chrono::duration_cast<Nanos>(now - anchor_).count();
    return static_cast<std::uint64_t>(static_cast<double>(elapsed_ns) * speed_factor_
                                      / static_cast<double>(period_.count()));
}

bool PacedSource::wait_until(std::chrono::steady_clock::time_point t) noexcept
{
    while (!stop_requested_)
    {
        const auto now = clock_->now();
        if (now >= t)
            return true;
        clock_->sleep_until(std::min(t, now + kWaitSlice));
    }
    return false;
}

std::optional<ReadResult> PacedSource::skip_forward(std::uint64_t target,
                                                    std::chrono::milliseconds timeout) noexcept
{
    const std::uint64_t count = target - next_index_;

    // Camino rápido: la fuente salta sin decodificar.
    SkippableFrameSource* skipper = inner_->skipper();
    if (skipper && skipper->skip_to(target))
    {
        stats_.dropped += count;
        next_index_ = target;
        return std::nullopt;
    }

    // Camino lento: leer y descartar. Cada fotograma se decodifica, y se cuenta en dropped_decoded.
    while (next_index_ < target)
    {
        ReadResult skipped = inner_->read(timeout);
        if (skipped.status != ReadStatus::Ok && skipped.status != ReadStatus::Corrupt)
            return skipped;                   // EndOfSource, Fatal o Timeout: se devuelve tal cual

        ++stats_.dropped;
        ++stats_.dropped_decoded;
        next_index_ = skipped.index + 1;
    }
    return std::nullopt;
}

ReadResult PacedSource::read(std::chrono::milliseconds timeout) noexcept
{
    ReadResult r;

    if (!opened_)
    {
        r.status = ReadStatus::Fatal;
        r.message = "read() sin open() previo";
        return r;
    }

    if (stop_requested_)
    {
        r.status = ReadStatus::EndOfSource;
        r.message = "parada solicitada";
        return r;
    }

    // Fast: entrega tal cual, sin ritmo y sin descartar nada.
    if (mode_ == PaceMode::Fast)
        return inner_->read(timeout);

    // Realtime. El ancla es el instante de la primera lectura.
    if (!anchor_set_)
    {
        anchor_ = clock_->now();
        anchor_set_ = true;
    }

    // Fotograma que toca según el reloj, y el siguiente pendiente. Nunca retrocedemos.
    const std::uint64_t target = std::max(next_index_, frame_index_at(clock_->now()));

    // Si el reloj va por delante, saltamos hasta el que toca.
    if (target > next_index_)
    {
        if (auto error = skip_forward(target, timeout))
            return *error;
    }

    // Esperar a la hora de reproducción del fotograma, si aún no ha llegado.
    const auto due = due_time(target);
    if (due > clock_->now())
    {
        if (due - clock_->now() > timeout)
        {
            r.status = ReadStatus::Timeout;
            r.message = "el fotograma " + std::to_string(target) + " aún no ha llegado a su hora";
            return r;
        }
        if (!wait_until(due))
        {
            r.status = ReadStatus::EndOfSource;
            r.message = "parada solicitada";
            return r;
        }
    }

    ReadResult got = inner_->read(timeout);
    if (got.status == ReadStatus::Ok || got.status == ReadStatus::Corrupt)
        next_index_ = got.index + 1;
    return got;
}

void PacedSource::request_stop() noexcept
{
    stop_requested_ = true;
    if (inner_) inner_->request_stop();
}

bool PacedSource::is_live() const noexcept
{
    return inner_ ? inner_->is_live() : false;
}

SourceStats PacedSource::stats() const noexcept
{
    // Los contadores de entrega vienen de la fuente; los de descarte los lleva este envoltorio.
    SourceStats s = inner_ ? inner_->stats() : SourceStats{};
    s.dropped = stats_.dropped;
    s.dropped_decoded = stats_.dropped_decoded;
    return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 11: PngSequenceSource

namespace
{

/// Lee un entero de 32 bits en orden big-endian, como en la cabecera PNG.
std::uint32_t read_be32(const std::uint8_t* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8)  |  static_cast<std::uint32_t>(p[3]);
}

/// True si el nombre termina en .PNG, sin distinguir mayúsculas.
bool is_png_name(const std::string& name)
{
    if (name.size() < 4) return false;
    std::string ext = name.substr(name.size() - 4);
    for (auto& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return ext == ".PNG";
}

/// NNNN de "...CapObj_NNNN.PNG": los dígitos que siguen al último '_'.
std::optional<std::uint64_t> sequence_number(const std::string& file_name)
{
    const std::string stem = file_name.substr(0, file_name.size() - 4);
    const auto us = stem.rfind('_');
    if (us == std::string::npos) return std::nullopt;

    const std::string digits = stem.substr(us + 1);
    std::uint64_t n = 0;
    if (!all_digits(digits) || !parse_number(digits, n)) return std::nullopt;
    return n;
}

/// Inicio de la ventana de 6 s que codifica el nombre "AAAA-MM-DD-HHMM_d-…": t0 = HHMM + d × 6 s.
std::optional<TimePoint> t0_from_file_name(const std::string& file_name)
{
    // Posiciones fijas: AAAA-MM-DD(0-9) '-'(10) HHMM(11-14) '_'(15) d(16) '-'(17)
    if (file_name.size() < 18 || file_name[10] != '-' || file_name[15] != '_' || file_name[17] != '-')
        return std::nullopt;
    if (!all_digits(file_name.substr(11, 4)) || !all_digits(file_name.substr(16, 1)))
        return std::nullopt;

    const std::string iso = file_name.substr(0, 10) + "T" + file_name.substr(11, 2) + ":" +
                            file_name.substr(13, 2) + ":00Z";
    const auto base = parse_iso_utc(iso);
    if (!base) return std::nullopt;

    const int tenth = file_name[16] - '0';
    return shift(*base, std::chrono::seconds(6 * tenth));
}

/// Inicio de la captura desde una carpeta "AAAA-MM-DD_HH_MM_SSZ" (contrato §2.3, regla 2).
std::optional<TimePoint> session_start_from_folder(const std::string& folder)
{
    // Posiciones fijas: AAAA-MM-DD(0-9) '_'(10) HH(11-12) '_'(13) MM(14-15) '_'(16) SS(17-18) 'Z'(19)
    if (folder.size() != 20 || folder[10] != '_' || folder[13] != '_' ||
        folder[16] != '_' || folder[19] != 'Z')
        return std::nullopt;

    const std::string iso = folder.substr(0, 10) + "T" + folder.substr(11, 2) + ":" +
                            folder.substr(14, 2) + ":" + folder.substr(17, 2) + "Z";
    return parse_iso_utc(iso);
}

/// Lee los primeros 33 bytes del fichero y valida su cabecera. Después decodifica con dpot.
/// Devuelve cadena vacía si todo va bien, o el motivo del fallo.
std::string decode_png(const std::string& path, int width, int height, dpot::common::Frame& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return "no se puede abrir " + path;

    std::uint8_t head[33] = {};
    in.read(reinterpret_cast<char*>(head), sizeof(head));
    const std::string header_error =
        validate_png_header(head, static_cast<std::size_t>(in.gcount()), width, height);
    if (!header_error.empty())
        return header_error;

    std::string error;
    if (!dpot::io::loadFrame(path, out, &error))
        return "PNG ilegible: " + error;

    if (out.width != width || out.height != height)
        return "tamaño " + std::to_string(out.width) + "x" + std::to_string(out.height) +
               " distinto del de la serie";
    return {};
}

} // namespace

std::string validate_png_header(const std::uint8_t* bytes, std::size_t size,
                                int expected_width, int expected_height)
{
    static constexpr std::uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static constexpr char ihdr[4] = {'I', 'H', 'D', 'R'};

    if (!bytes || size < 33)
        return "PNG demasiado corto para su cabecera";
    if (!std::equal(std::begin(signature), std::end(signature), bytes))
        return "no es un PNG (firma incorrecta)";
    if (read_be32(bytes + 8) != 13 || !std::equal(std::begin(ihdr), std::end(ihdr), bytes + 12))
        return "cabecera IHDR no encontrada";

    const std::uint32_t width  = read_be32(bytes + 16);
    const std::uint32_t height = read_be32(bytes + 20);
    const std::uint8_t bit_depth  = bytes[24];
    const std::uint8_t color_type = bytes[25];

    if (color_type != 0)
        return "PNG en color (tipo " + std::to_string(color_type) + "): se espera escala de grises";
    if (bit_depth != 8 && bit_depth != 16)
        return "profundidad no soportada: " + std::to_string(bit_depth);
    if (expected_width > 0 &&
        (width != static_cast<std::uint32_t>(expected_width) ||
         height != static_cast<std::uint32_t>(expected_height)))
        return "tamaño " + std::to_string(width) + "x" + std::to_string(height) +
               " distinto del de la serie";
    return {};
}

PngSequenceSource::PngSequenceSource(PngSequenceConfig config)
    : config_(std::move(config))
{
}

OpenResult PngSequenceSource::open() noexcept
{
    // Un open() empieza de cero (contrato §4).
    close();
    stop_requested_ = false;
    stats_ = SourceStats{};

    try
    {
        namespace fs = std::filesystem;
        OpenResult result;

        if (config_.directory.empty())
            return OpenResult{false, "no se ha indicado la carpeta de la secuencia", {}};

        std::error_code ec;
        if (!fs::is_directory(config_.directory, ec))
            return OpenResult{false, "no es una carpeta: " + config_.directory, {}};

        // 1. Escanear la carpeta. Los .txt se ignoran; un PNG sin patrón de nombre se avisa.
        std::vector<Entry> found;
        for (fs::directory_iterator it(config_.directory, ec), last; !ec && it != last; it.increment(ec))
        {
            const fs::path p = it->path();
            const std::string name = p.filename().string();
            if (!is_png_name(name))
                continue;

            const auto number = sequence_number(name);
            if (!number)
            {
                result.warnings.push_back("fichero ignorado (no sigue el patrón de nombre): " + name);
                continue;
            }

            Entry e;
            e.number = *number;
            e.png_path = p.string();
            const std::string txt = e.png_path + ".txt";
            std::error_code ec_txt;
            if (fs::exists(txt, ec_txt))
                e.txt_path = txt;
            found.push_back(std::move(e));
        }
        if (ec)
            return OpenResult{false, "error al leer la carpeta: " + ec.message(), result.warnings};
        if (found.empty())
            return OpenResult{false, "no hay fotogramas PNG en la carpeta", result.warnings};

        // 2. Ordenar por NNNN. Si un número se repite, se conserva el primero y se avisa (§7).
        std::sort(found.begin(), found.end(),
                  [](const Entry& a, const Entry& b) { return a.number < b.number; });

        std::vector<Entry> unique;
        for (auto& e : found)
        {
            if (!unique.empty() && unique.back().number == e.number)
            {
                result.warnings.push_back("NNNN repetido, se ignora el duplicado: " + e.png_path);
                continue;
            }
            unique.push_back(std::move(e));
        }
        entries_ = std::move(unique);
        first_number_ = entries_.front().number;

        // 3. Metadatos de la serie: el .txt indicado en la configuración o el primero que exista
        std::string txt_path = config_.series_txt.value_or("");
        if (txt_path.empty())
            for (const auto& e : entries_)
                if (!e.txt_path.empty()) { txt_path = e.txt_path; break; }

        if (txt_path.empty())
            return OpenResult{false,
                              "no hay ningún .txt de ASICap en la serie (la configuración mínima aún no está soportada)",
                              result.warnings};

        const AsicapParseResult txt = parse_asicap_txt(txt_path);
        result.warnings.insert(result.warnings.end(), txt.warnings.begin(), txt.warnings.end());
        if (!txt.ok)
            return OpenResult{false, txt.error, result.warnings};

        // 4. Identificador de cámara: manda la configuración; si no hay, el del .txt
        const std::string camera = config_.camera_id.value_or(txt.series.camera_id);
        if (config_.camera_id && !txt.series.camera_id.empty() && *config_.camera_id != txt.series.camera_id)
            result.warnings.push_back("camera_id de la configuración ('" + *config_.camera_id +
                                      "') distinto del de la cabecera ('" + txt.series.camera_id + "')");
        if (camera.empty())
            return OpenResult{false, "no se puede identificar la cámara: configure camera_id", result.warnings};

        auto series = std::make_shared<SeriesInfo>(txt.series);
        series->source_name = config_.directory;
        series->camera_id   = camera;
        series->is_live     = false;
        series->frame_period = config_.frame_period;
        if (!series->output_format)
            series->output_format = "PNG";

        const auto geometry = check_geometry(camera, series->width, series->height,
                                             series->roi_start_x, series->roi_start_y);
        result.warnings.insert(result.warnings.end(), geometry.begin(), geometry.end());

        // 5. Bases para las horas: carpeta de sesión y nombre del primer fichero (contrato §2.3)
        fs::path dir_path(config_.directory);
        if (dir_path.filename().empty())
            dir_path = dir_path.parent_path();
        session_start_ = session_start_from_folder(dir_path.filename().string());
        filename_t0_ = t0_from_file_name(fs::path(entries_.front().png_path).filename().string());

        // 6. Estado inicial de la lectura
        series_ = series;
        last_acquisition_ = txt.acquisition;
        cursor_ = 0;
        next_index_ = 0;
        opened_ = true;

        result.ok = true;
        return result;
    }
    catch (...)
    {
        return OpenResult{false, "error inesperado al abrir la secuencia", {}};
    }
}

void PngSequenceSource::close() noexcept
{
    opened_ = false;
    entries_.clear();
    series_.reset();
    cursor_ = 0;
    next_index_ = 0;
    first_number_ = 0;
    session_start_.reset();
    filename_t0_.reset();
}

std::shared_ptr<const SeriesInfo> PngSequenceSource::series_info() const noexcept
{
    return opened_ ? series_ : std::shared_ptr<const SeriesInfo>{};
}

FrameTime PngSequenceSource::time_for(std::uint64_t index) const noexcept
{
    if (!series_)
        return FrameTime{};

    // 1. Serie convertida desde AVI: inicio y fin del .txt del vídeo. No necesita periodo.
    if (config_.series_txt && series_->start_capture && series_->end_capture && series_->frame_count)
        return time_from_avi(*series_->start_capture, *series_->end_capture, *series_->frame_count, index);

    // Las demás reglas necesitan periodo. Sin él, la hora queda Unknown (contrato §2.3, regla 4).
    if (!series_->frame_period)
        return FrameTime{};

    // 2. Carpeta de sesión
    if (session_start_)
        return time_from_session(*session_start_, *series_->frame_period, index);

    // 3. Nombre del fichero
    if (filename_t0_)
        return time_from_filename(*filename_t0_, *series_->frame_period, index);

    return FrameTime{};
}

ReadResult PngSequenceSource::read(std::chrono::milliseconds) noexcept
{
    ReadResult r;

    try
    {
        if (!opened_)
        {
            r.status = ReadStatus::Fatal;
            r.message = "read() sin open() previo";
            return r;
        }

        if (stop_requested_)
        {
            r.status = ReadStatus::EndOfSource;
            r.message = "parada solicitada";
            return r;
        }

        if (cursor_ >= entries_.size())
        {
            r.status = ReadStatus::EndOfSource;
            r.message = "fin de la serie";
            return r;
        }

        const Entry& e = entries_[cursor_];
        const std::uint64_t expected = next_index_;
        const std::uint64_t actual = e.number - first_number_;

        // Hueco en la numeración: cada índice que falta es un Corrupt. El fichero siguiente espera su turno.
        if (actual > expected)
        {
            r.status = ReadStatus::Corrupt;
            r.index = expected;
            r.message = "falta el fotograma NNNN=" + std::to_string(first_number_ + expected) +
                        " (hueco en la numeración)";
            next_index_ = expected + 1;
            ++stats_.corrupt;
            return r;
        }

        // El fichero se consume siempre, esté bien o mal, para no quedarse atascado.
        ++cursor_;
        next_index_ = actual + 1;
        r.index = actual;

        dpot::common::Frame image;
        const std::string error = decode_png(e.png_path, series_->width, series_->height, image);
        if (!error.empty())
        {
            r.status = ReadStatus::Corrupt;
            r.message = error;
            ++stats_.corrupt;
            return r;
        }

        // Ajustes de este fotograma: su .txt. Si no tiene o no se lee, los del anterior.
        if (!e.txt_path.empty())
        {
            const AsicapParseResult t = parse_asicap_txt(e.txt_path);
            if (t.ok)
                last_acquisition_ = t.acquisition;
            else
                r.warnings.push_back("ajustes no leídos, se usan los del fotograma anterior: " + t.error);
            r.warnings.insert(r.warnings.end(), t.warnings.begin(), t.warnings.end());
        }
        else
        {
            r.warnings.push_back("fotograma sin .txt: se usan los ajustes del fotograma anterior");
        }

        auto frame = std::make_shared<Frame>();
        frame->index = actual;
        frame->image = std::move(image);
        frame->series = series_;
        frame->acquisition = last_acquisition_;
        frame->pixel_format = bayer_format_at(series_->sensor_pattern,
                                              series_->roi_start_x, series_->roi_start_y);

        const bool raw16 = series_->colour_format == "RAW16";
        frame->bits_per_sample = raw16 ? 16 : 8;
        frame->white_level = raw16 ? 65535u : 255u;

        // Hora, y tiempo desde el primer fotograma de la serie si ambos usan la misma regla
        frame->time = time_for(actual);
        const FrameTime base = time_for(0);
        if (frame->time.utc && base.utc && frame->time.basis == base.basis)
            frame->time.since_series_start =
                std::chrono::duration_cast<Nanos>(*frame->time.utc - *base.utc);

        r.status = ReadStatus::Ok;
        r.frame = frame;
        ++stats_.delivered;
        return r;
    }
    catch (...)
    {
        r.status = ReadStatus::Fatal;
        r.message = "error inesperado al leer el fotograma";
        return r;
    }
}

void PngSequenceSource::request_stop() noexcept { stop_requested_ = true; }

bool PngSequenceSource::is_live() const noexcept { return false; }

SourceStats PngSequenceSource::stats() const noexcept { return stats_; }

SkippableFrameSource* PngSequenceSource::skipper() noexcept { return this; }

bool PngSequenceSource::skip_to(std::uint64_t index) noexcept
{
    // Solo hacia delante. Mueve el cursor sobre los nombres de fichero, sin abrirlos.
    if (!opened_ || index < next_index_)
        return false;

    const std::uint64_t wanted = first_number_ + index;
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), wanted,
                                     [](const Entry& e, std::uint64_t value) { return e.number < value; });

    cursor_ = static_cast<std::size_t>(it - entries_.begin());
    next_index_ = index;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// PRUEBA DE ARRANQUE

std::string hello_message()
{
    return "Hello World desde frame_source";
}

} // namespace frame_source