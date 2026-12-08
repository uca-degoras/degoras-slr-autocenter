// C++ INCLUDES
#include <algorithm>   // std::find_if_not, std::sort, std::lower_bound, std::min, std::max, std::all_of, std::equal
#include <cctype>      // std::isspace, std::isdigit, std::toupper
#include <charconv>    // std::from_chars: conversión de texto a número sin excepciones
#include <cmath>       // std::llround
#include <cstdint>     // enteros de tamaño fijo
#include <filesystem>  // std::filesystem: recorrer carpetas y comprobar ficheros
#include <fstream>     // std::ifstream
#include <iterator>    // std::begin, std::end
#include <map>         // std::map: claves del .txt
#include <memory>      // std::shared_ptr, std::make_shared
#include <optional>    // std::optional
#include <sstream>     // std::istringstream, std::ostringstream
#include <string>      // std::string
#include <system_error>// std::errc, std::error_code
#include <thread>      // std::this_thread::sleep_until
#include <utility>     // std::move
#include <vector>      // std::vector

//Para que la parte de PngSequenceSource de Manulo funcione:

#include <array>         // std::array (cabecera IHDR de 33 bytes)
#include <cstring>       // std::memcmp
#include <regex>         // std::regex (prefijo temporal AAAA-MM-DD-HHMM_d-)
#include <string_view>   // std::string_view
#include <unordered_set> // std::unordered_set (búsqueda rápida de .PNG.txt)

// THIRD PARTY INCLUDES
#include <opencv2/core.hpp>   // cv::Mat

// PROJECT INCLUDES
#include "common/utc_time.h"            // dpot::common::UtcTime
#include "io/capture_time.h"            // dpot::io::captureTime, TimeSource
#include "io/png_io.h"                  // dpot::io::loadFrame (lectura de PNG)
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace fs = std::filesystem;   // alias local de este fichero

namespace frame_source
{

// ---------------------------------------------------------------------------------------------------------------------
// AUXILIARES (privadas a este .cpp)

namespace
{

/// Devuelve una copia de s sin espacios, tabuladores ni \r al principio y al final.
std::string trim(const std::string& s)
{
    // Primer carácter que NO es espacio, contando desde el principio
    const auto begin = std::find_if_not(s.begin(), s.end(),
                                        [](unsigned char c) { return std::isspace(c) != 0; });
    // Último carácter que NO es espacio, contando desde el final (.base() lo pasa a iterador normal)
    const auto end   = std::find_if_not(s.rbegin(), s.rend(),
                                        [](unsigned char c) { return std::isspace(c) != 0; }).base();
    return (begin < end) ? std::string(begin, end) : std::string();
}

/// Parte text cada vez que aparece separator (coincidencia completa).
/// Ejemplo: "a -- b" con " -- " da {"a", "b"}. Siempre devuelve al menos un elemento.
std::vector<std::string> split_string(const std::string& text, const std::string& separator)
{
    std::vector<std::string> parts;

    // Separador vacío: no hay nada que partir, devolvemos el texto entero
    if (separator.empty())
    {
        parts.push_back(text);
        return parts;
    }

    std::size_t start = 0;                    // inicio del trozo actual
    while (true)
    {
        const std::size_t pos = text.find(separator, start);   // siguiente aparición del separador
        if (pos == std::string::npos)
        {
            parts.push_back(text.substr(start));  // no hay más: el resto es el último trozo
            break;
        }
        parts.push_back(text.substr(start, pos - start));     // trozo entre dos separadores
        start = pos + separator.size();                       // saltamos el separador entero
    }
    return parts;
}

/// Lee el fichero entero en memoria. Modo binario: los CRLF llegan tal cual y trim() los limpia.
/// Devuelve nullopt si el fichero no se puede abrir.
std::optional<std::string> read_text_file(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;

    std::ostringstream buffer;
    buffer << in.rdbuf();                     // copia todo el contenido del fichero al buffer
    return buffer.str();
}

/// Convierte el texto s en un número T. Devuelve true solo si TODO el texto es un número válido.
/// Funciona con int, std::uint64_t y double. No lanza excepciones.
template <typename T>
bool parse_number(const std::string& s, T& out)
{
    const char* first = s.data();
    const char* last  = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);   // ptr: hasta dónde ha leído
    return !s.empty() && ec == std::errc() && ptr == last;      // debe leer TODO el texto
}

/// true si el texto no está vacío y todos sus caracteres son dígitos 0-9.
bool all_digits(const std::string& s)
{
    return !s.empty() && std::all_of(s.begin(), s.end(),
                                     [](unsigned char c) { return std::isdigit(c) != 0; });
}

/// Suma una duración a un instante, convirtiéndola a la resolución de system_clock.
TimePoint shift(TimePoint t, Nanos d)
{
    return t + std::chrono::duration_cast<std::chrono::system_clock::duration>(d);
}

/// Lee las líneas "clave = valor" y la primera cabecera [modelo] del texto de un .txt.
///
/// Entrada: text (contenido completo), warnings (se añaden avisos).
/// Salida:  el mapa clave -> valor (si una clave se repite, gana la última y se avisa)
///          camera_id: "ASI2600MM", "ASI585MC" o vacío si no se identifica.
///
/// Para el id se mira primero la cabecera; si no encaja, "Capture Area Size" con sensor completo.
std::map<std::string, std::string> split_keys(const std::string& text,
                                              std::string& camera_id,
                                              std::vector<std::string>& warnings)
{
    std::map<std::string, std::string> kv;
    std::istringstream lines(text);           // permite leer el texto línea a línea
    std::string line;

    std::string header;                       // contenido de la primera cabecera, sin corchetes
    bool header_seen = false;

    // 1. Recorrer las líneas: cabecera o pares clave = valor
    while (std::getline(lines, line))
    {
        line = trim(line);                    // quita espacios y el \r de CRLF
        if (line.empty()) continue;

        // Cabecera "[ZWO ASI2600MM Pro]": solo nos quedamos con la primera
        if (line.front() == '[' && line.back() == ']')
        {
            if (!header_seen)
            {
                header = trim(line.substr(1, line.size() - 2));
                header_seen = true;
            }
            continue;
        }

        // Línea "clave = valor": partimos por el primer '='
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;            // no tiene formato: se ignora

        const std::string key   = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));

        if (kv.count(key))
            warnings.push_back("clave repetida: " + key); // aviso; gana la última
        kv.insert_or_assign(key, value);
    }

    // 2. Identificador por cabecera (tabla del contrato §3.1)
    camera_id.clear();
    if (header_seen)
    {
        if (header == "ZWO ASI2600MM Pro")     camera_id = "ASI2600MM";
        else if (header == "ZWO ASI585MC Pro") camera_id = "ASI585MC";
        else warnings.push_back("Cabecera de cámara desconocida: '" + header + "'");
    }

    // 3. Respaldo: resolución de sensor completo, solo si la cabecera no dio identificador
    if (camera_id.empty())
    {
        const auto area_it = kv.find("Capture Area Size");
        if (area_it != kv.end())
        {
            // "6248 * 4176" -> {"6248", "4176"}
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
        return cv::Mat();                     // sin píxeles, nada que mostrar

    // Vista sobre el mismo buffer: sin copiar. OpenCV pide un puntero no const, por eso el const_cast.
    // Es de solo lectura por convención (contrato §2.2): no escribir a través de ella.
    return cv::Mat(image.height, image.width, CV_16UC1,
                   const_cast<std::uint16_t*>(image.px.data()));
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 3: CONVERSIÓN DE ESCALAS

std::uint32_t scale_factor(const Frame& frame) noexcept
{
    // 8 bits: el dato se guardó multiplicado por 257 (255 -> 65535). 16 bits: sin cambio.
    return frame.image.bitDepth == 8 ? 257u : 1u;
}

std::uint32_t to_raw(const Frame& frame, std::uint32_t scaled) noexcept
{
    return scaled / scale_factor(frame);      // deshace el factor
}

std::uint32_t to_scaled(const Frame& frame, std::uint32_t raw) noexcept
{
    return raw * scale_factor(frame);         // aplica el factor
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 4: FASE BAYER

namespace
{

/// Color ('R', 'G' o 'B') del píxel (x, y) dentro de un patrón de 2x2. x e y valen 0 o 1.
char color_at(PixelFormat pattern, int x, int y)
{
    // Cada patrón se describe en el orden (0,0), (1,0), (0,1), (1,1)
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
        default:                     return '?';  // Mono u otro valor: no tiene color
    }
}

} // namespace

PixelFormat bayer_format_at(PixelFormat sensor_pattern, int roi_start_x, int roi_start_y) noexcept
{
    if (sensor_pattern == PixelFormat::Mono)
        return PixelFormat::Mono;

    // La paridad de StartX/StartY indica qué píxel del sensor cae en la esquina del recorte
    const int px = roi_start_x & 1;
    const int py = roi_start_y & 1;

    // Colores de la esquina (0,0) del recorte y de sus dos vecinos
    const char c00 = color_at(sensor_pattern, px, py);
    const char c10 = color_at(sensor_pattern, px ^ 1, py);
    const char c01 = color_at(sensor_pattern, px, py ^ 1);

    // Se identifica el patrón resultante por esos tres colores
    if (c00 == 'R' && c10 == 'G' && c01 == 'G') return PixelFormat::BayerRGGB;
    if (c00 == 'G' && c10 == 'R' && c01 == 'B') return PixelFormat::BayerGRBG;
    if (c00 == 'G' && c10 == 'B' && c01 == 'R') return PixelFormat::BayerGBRG;
    if (c00 == 'B' && c10 == 'G' && c01 == 'G') return PixelFormat::BayerBGGR;
    return sensor_pattern;                    // no reconocido: se devuelve sin cambios
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 5: PARSER DEL .txt DE ASICAP

namespace
{

/// Convierte StartCapture o EndCapture a UTC.
/// Si la hora trae 'Z' es UTC y se usa tal cual.
/// Si no la trae, se toma como hora local del equipo y se resta TimeZone horas.
/// SUPUESTO sin verificar (contrato §2.3): el signo del desfase.
std::optional<TimePoint> capture_time(const std::string& text, int time_zone)
{
    if (!text.empty() && text.back() == 'Z')
        return parse_iso_utc(text);

    const auto local = parse_iso_utc(text + "Z");   // se parsea como si fuera UTC
    if (!local) return std::nullopt;

    return *local - std::chrono::duration_cast<std::chrono::system_clock::duration>(
                        std::chrono::hours(time_zone));
}

} // namespace

AsicapParseResult parse_asicap_txt(const std::string& path)
{
    AsicapParseResult res;

    // ---- 1. Leer el fichero completo ----
    const std::optional<std::string> text = read_text_file(path);
    if (!text)
    {
        res.error = "No se puede abrir el fichero: " + path;
        return res;
    }

    // ---- 2. Separar claves y obtener camera_id ----
    std::string camera_id;
    const std::map<std::string, std::string> keys = split_keys(*text, camera_id, res.warnings);

    // ---- 3. Claves obligatorias (§3.1). Si falta alguna, se nombran todas ----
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

    // Lee un número obligatorio. Si no se entiende, deja en res.error el nombre de la clave.
    auto required_number = [&](const char* key, auto& out) -> bool
    {
        if (parse_number(keys.at(key), out))
            return true;
        res.error = std::string("Valor no válido en '") + key + "': '" + keys.at(key) + "'";
        return false;
    };

    // ---- 4. Campos de SeriesInfo ----
    res.series.source_name = path;
    res.series.camera_id   = camera_id;       // vacío si no se identificó (ya hay aviso)

    // "Capture Area Size = 6248 * 4176" -> ancho y alto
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

    // Opcionales, con valor por defecto si faltan
    const std::string raw_format = keys.count("Raw Format")   ? keys.at("Raw Format")   : "OFF";
    const std::string debayer    = keys.count("Debayer Type") ? keys.at("Debayer Type") : "NONE";

    res.series.raw_mosaic = (raw_format == "ON");

    // Debayer Type = NONE: sensor monocromo. RGGB: sensor en color con mosaico
    if (debayer == "NONE")
        res.series.sensor_pattern = PixelFormat::Mono;
    else if (debayer == "RGGB")
        res.series.sensor_pattern = PixelFormat::BayerRGGB;
    else
        res.warnings.push_back("Debayer Type desconocido: '" + debayer + "'; se trata como Mono");

    // Con Raw Format OFF, el fichero podría venir ya con debayer aplicado
    if (raw_format == "OFF" && debayer != "NONE")
        res.warnings.push_back("Debayer Type = " + debayer +
                               " con Raw Format = OFF: el fichero podría venir ya con debayer");

    // Flip: en ASICap solo aparecen Horizon y None
    const std::string flip = keys.at("Flip");
    if (flip == "None")          res.series.acquisition_flip = FlipMode::None;
    else if (flip == "Horizon")  res.series.acquisition_flip = FlipMode::Horizontal;
    else res.warnings.push_back("Flip desconocido: '" + flip + "'; se usa None");

    // ---- 5. Campos solo de vídeo (AVI) ----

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

    // TimeZone se lee ANTES que las horas, porque las horas sin 'Z' lo necesitan
    int time_zone = 0;
    if (keys.count("TimeZone"))
    {
        int tz = 0;
        if (parse_number(keys.at("TimeZone"), tz))
        {
            res.time_zone = tz;
            time_zone = tz;
        }
        else
        {
            res.warnings.push_back("TimeZone no válido: '" + keys.at("TimeZone") + "'");
        }
    }
    if (time_zone != 0)
        res.warnings.push_back("TimeZone = " + std::to_string(time_zone) +
                               ": las horas sin Z se corrigen restando " + std::to_string(time_zone) +
                               " h (signo sin verificar); las que llevan Z no se tocan");

    // Horas de inicio y fin de la captura
    if (keys.count("StartCapture"))
    {
        res.series.start_capture = capture_time(keys.at("StartCapture"), time_zone);
        if (!res.series.start_capture)
            res.warnings.push_back("StartCapture no válido: '" + keys.at("StartCapture") + "'");
    }
    if (keys.count("EndCapture"))
    {
        res.series.end_capture = capture_time(keys.at("EndCapture"), time_zone);
        if (!res.series.end_capture)
            res.warnings.push_back("EndCapture no válido: '" + keys.at("EndCapture") + "'");
    }

    // frame_period no viene en el .txt: lo configura PngSequenceConfig
    res.series.is_live = false;

    // ---- 6. Ajustes de ESTE fotograma ----

    // Exposure: "100ms", "1us" o "2s" -> segundos
    const std::string exp = keys.at("Exposure");
    const std::size_t exp_unit_at = exp.find_first_not_of("0123456789.-+");   // primer carácter de la unidad
    const std::string exp_unit = (exp_unit_at == std::string::npos) ? std::string()
                                                                   : trim(exp.substr(exp_unit_at));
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

    // Temperature: "9.5 C" -> 9.5. Si la unidad no es C, se avisa y se ignora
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

    // ---- 7. Avisos ----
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

    // ---- 0. Valores imposibles: sin sentido seguir comprobando ----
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

    // ---- 1. Tabla de sensores completos (§3.1): identificador y tamaño en píxeles ----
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

    // ---- 2. Coherencia: si el tamaño es el de un sensor completo, ¿es esa la cámara declarada? ----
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

    // ---- 3. Sin cámara conocida no se puede comprobar el recorte (el contrato no avisa aquí) ----
    if (!declared)
        return warnings;

    // ---- 4. El recorte debe caber en el sensor de la cámara declarada ----
    // Se usa '>' porque el borde derecho/inferior puede tocar el borde del sensor sin salirse.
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
// PASO 7: HORAS

std::optional<TimePoint> parse_iso_utc(const std::string& text)
{
    // Formato mínimo: AAAA-MM-DDTHH:MM:SS (20 caracteres con la Z). Debe terminar en 'Z' (UTC).
    if (text.size() < 20 || text.back() != 'Z')
        return std::nullopt;

    // Separadores en posiciones fijas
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

    // Fracción de segundo: lo que hay entre los segundos y la 'Z'. Es opcional.
    Nanos frac{0};
    const std::string tail = text.substr(19, text.size() - 20);
    if (!tail.empty())
    {
        // Debe empezar por '.', tener de 1 a 9 cifras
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

    // Rangos básicos. Los días inexistentes (30 de febrero...) los rechaza year_month_day::ok()
    if (mo < 1 || mo > 12 || h > 23 || mi > 59 || s > 59)
        return std::nullopt;

    using namespace std::chrono;
    const year_month_day ymd{year{y}, month{static_cast<unsigned>(mo)}, day{static_cast<unsigned>(d)}};
    if (!ymd.ok())
        return std::nullopt;

    // Días desde 1970-01-01 + horas + minutos + segundos, en la resolución de system_clock
    const auto whole = sys_days{ymd}.time_since_epoch() + hours{h} + minutes{mi} + seconds{s};
    return TimePoint{duration_cast<system_clock::duration>(whole) +
                     duration_cast<system_clock::duration>(frac)};
}

FrameTime time_from_frames_csv(TimePoint write_time)
{
    // Regla 1: el CSV guarda cuándo se ESCRIBIÓ el PNG. La exposición fue anterior: se resta 0,65 s.
    FrameTime t;
    t.utc = shift(write_time, std::chrono::milliseconds(-650));
    t.uncertainty = std::chrono::milliseconds(450);
    t.quality = TimeQuality::Estimated;
    t.basis = TimeBasis::FramesCsv;
    return t;
}

FrameTime time_from_session(TimePoint session_start, Nanos period, std::uint64_t index)
{
    // Regla 2: inicio de la carpeta (al segundo) + 0,5 s + índice × periodo.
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
    // Regla 3: t0 es el INICIO de la ventana de 6 s que codifica el nombre (HHMM + d × 6 s).
    // Se suman 3 s (centro de esa ventana) y el índice × periodo.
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

    // Un solo fotograma: no hay periodo, así que t = inicio (§7).
    // SUPUESTO a confirmar con Juan: el contrato no fija la incertidumbre en este caso.
    if (frame_count == 1)
    {
        t.utc = start;
        t.uncertainty = span;
        return t;
    }

    // Periodo = duración / (fotogramas - 1)
    const Nanos period = span / static_cast<std::int64_t>(frame_count - 1);
    t.utc = shift(start, period * static_cast<std::int64_t>(index));
    t.uncertainty = period;                   // el contrato: incertidumbre inicial = un periodo
    return t;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 9: MemoryFrameSource

MemoryFrameSource::MemoryFrameSource(std::vector<std::shared_ptr<const Frame>> frames)
    : frames_(std::move(frames))              // se guarda la lista; no se abre nada aquí
{
}

OpenResult MemoryFrameSource::open() noexcept
{
    // Un open() empieza siempre de cero: cursor, contadores y parada pedida antes (§4)
    stop_requested_ = false;
    cursor_ = 0;
    stats_ = SourceStats{};
    opened_ = false;

    // Sin fotogramas no hay serie que leer: se falla igual que con una carpeta vacía (§7)
    if (frames_.empty())
        return OpenResult{false, "MemoryFrameSource: la lista de fotogramas está vacía", {}};

    opened_ = true;
    return OpenResult{true, "", {}};
}

void MemoryFrameSource::close() noexcept
{
    // Los fotogramas se conservan; close() solo deja la fuente cerrada hasta el siguiente open()
    opened_ = false;
    cursor_ = 0;
}

std::shared_ptr<const SeriesInfo> MemoryFrameSource::series_info() const noexcept
{
    // Solo válido con la fuente abierta (§4). Se comprueba opened_ primero: si no, frames_.front() podría fallar
    if (!opened_ || !frames_.front())
        return nullptr;
    return frames_.front()->series;
}

ReadResult MemoryFrameSource::read(std::chrono::milliseconds) noexcept
{
    ReadResult r;

    // Leer sin open() correcto es un error fatal, no fin de serie (§5)
    if (!opened_)
    {
        r.status = ReadStatus::Fatal;
        r.message = "read() sin open() previo";
        return r;
    }

    // Parada pedida: se mantiene hasta un nuevo open()
    if (stop_requested_)
    {
        r.status = ReadStatus::EndOfSource;
        r.message = "parada solicitada";
        return r;
    }

    // Fin de la serie. Es definitivo: las llamadas siguientes también llegan aquí
    if (cursor_ >= frames_.size())
    {
        r.status = ReadStatus::EndOfSource;
        r.message = "fin de la serie";
        return r;
    }

    const std::size_t position = cursor_;
    ++cursor_;   // se avanza siempre, también si el fotograma está roto, para no quedarse atascado

    // Puntero nulo: fotograma perdido. El índice es la posición en la lista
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
    r.index = frames_[position]->index;       // el índice que ya trae el propio fotograma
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

/// Reloj real: envuelve steady_clock. Es el que se usa en producción.
class RealClock final : public Clock
{
public:
    std::chrono::steady_clock::time_point now() const override { return std::chrono::steady_clock::now(); }
    void sleep_until(std::chrono::steady_clock::time_point t) override { std::this_thread::sleep_until(t); }
};

/// Tamaño de cada trozo de espera. Entre trozos se comprueba si se ha pedido parar.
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
      clock_(clock ? std::move(clock) : make_real_clock())   // sin reloj, usamos el real
{
}

OpenResult PacedSource::open() noexcept
{
    // Un open() empieza de cero, igual que el resto de fuentes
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
        // Sin periodo no hay horas de reproducción. No hay valor por defecto (§4)
        const auto series = inner_->series_info();
        if (!series || !series->frame_period || series->frame_period->count() <= 0)
        {
            inner_->close();                  // deshacemos la apertura de la fuente interna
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
    anchor_set_ = false;                      // el siguiente open() fijará un ancla nueva
    if (inner_) inner_->close();
}

std::shared_ptr<const SeriesInfo> PacedSource::series_info() const noexcept
{
    return inner_ ? inner_->series_info() : nullptr;
}

std::chrono::steady_clock::time_point PacedSource::due_time(std::uint64_t index) const noexcept
{
    // offset = periodo × índice / velocidad, en nanosegundos
    const double offset_ns = static_cast<double>(period_.count())
                           * static_cast<double>(index) / speed_factor_;
    return anchor_ + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                         std::chrono::nanoseconds(static_cast<std::int64_t>(offset_ns)));
}

std::uint64_t PacedSource::frame_index_at(std::chrono::steady_clock::time_point now) const noexcept
{
    if (now <= anchor_)
        return 0;

    // índice = tiempo transcurrido × velocidad / periodo (se redondea hacia abajo)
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
            return true;                      // llegamos a la hora
        // Dormimos como mucho un trozo, para poder atender la parada
        clock_->sleep_until(std::min(t, now + kWaitSlice));
    }
    return false;                             // se pidió parar
}

std::optional<ReadResult> PacedSource::skip_forward(std::uint64_t target,
                                                    std::chrono::milliseconds timeout) noexcept
{
    const std::uint64_t count = target - next_index_;

    // Camino rápido: la fuente salta sin decodificar nada
    SkippableFrameSource* skipper = inner_->skipper();
    if (skipper && skipper->skip_to(target))
    {
        stats_.dropped += count;
        next_index_ = target;
        return std::nullopt;
    }

    // Camino lento: leer y descartar. Cada fotograma se decodifica y se cuenta en dropped_decoded
    while (next_index_ < target)
    {
        ReadResult skipped = inner_->read(timeout);
        // Fin, fatal o timeout: se devuelve tal cual al llamante
        if (skipped.status != ReadStatus::Ok && skipped.status != ReadStatus::Corrupt)
            return skipped;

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

    // Fast: entrega tal cual, sin ritmo y sin descartar nada
    if (mode_ == PaceMode::Fast)
        return inner_->read(timeout);

    // Realtime: el ancla es el instante de la primera lectura
    if (!anchor_set_)
    {
        anchor_ = clock_->now();
        anchor_set_ = true;
    }

    // Fotograma que toca según el reloj. Nunca retrocedemos: se toma el máximo con el pendiente
    const std::uint64_t target = std::max(next_index_, frame_index_at(clock_->now()));

    // Si el reloj va por delante, saltamos hasta el fotograma que toca
    if (target > next_index_)
    {
        if (auto error = skip_forward(target, timeout))
            return *error;
    }

    // Esperar a la hora de reproducción del fotograma, si aún no ha llegado
    const auto due = due_time(target);
    if (due > clock_->now())
    {
        if (due - clock_->now() > timeout)
        {
            r.status = ReadStatus::Timeout;   // no esperamos más que el timeout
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

    // Ya es su hora: leemos de verdad el fotograma
    ReadResult got = inner_->read(timeout);
    if (got.status == ReadStatus::Ok || got.status == ReadStatus::Corrupt)
        next_index_ = got.index + 1;          // el siguiente pendiente es el que sigue a este
    return got;
}

void PacedSource::request_stop() noexcept
{
    stop_requested_ = true;
    if (inner_) inner_->request_stop();       // también se avisa a la fuente interna
}

bool PacedSource::is_live() const noexcept
{
    return inner_ ? inner_->is_live() : false;
}

SourceStats PacedSource::stats() const noexcept
{
    // Entrega y errores vienen de la fuente; descartes los lleva este envoltorio
    SourceStats s = inner_ ? inner_->stats() : SourceStats{};
    s.dropped = stats_.dropped;
    s.dropped_decoded = stats_.dropped_decoded;
    return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// PASO 11: PngSequenceSource

/* JAVI
namespace
{

/// Lee un entero de 32 bits en orden big-endian (el que usa la cabecera PNG).
std::uint32_t read_be32(const std::uint8_t* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8)  |  static_cast<std::uint32_t>(p[3]);
}

/// true si el nombre termina en ".PNG" sin distinguir mayúsculas.
bool is_png_name(const std::string& name)
{
    if (name.size() < 4) return false;
    std::string ext = name.substr(name.size() - 4);
    for (auto& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return ext == ".PNG";
}

/// Extrae NNNN de "...CapObj_NNNN.PNG": los dígitos que siguen al último '_'.
std::optional<std::uint64_t> sequence_number(const std::string& file_name)
{
    const std::string stem = file_name.substr(0, file_name.size() - 4);   // sin ".PNG"
    const auto us = stem.rfind('_');
    if (us == std::string::npos) return std::nullopt;

    const std::string digits = stem.substr(us + 1);
    std::uint64_t n = 0;
    if (!all_digits(digits) || !parse_number(digits, n)) return std::nullopt;
    return n;
}

/// Décima de minuto del nombre "AAAA-MM-DD-HHMM_d-...". captureTime solo lee HHMM, así que la décima la leemos aquí.
/// Devuelve nullopt si la posición 16 no es un dígito.
std::optional<int> tenth_from_file_name(const std::string& file_name)
{
    if (file_name.size() < 18 || file_name[16] < '0' || file_name[16] > '9')
        return std::nullopt;
    return file_name[16] - '0';
}

/// Convierte la fecha de dpot (UtcTime) a TimePoint. nullopt si la fecha u hora no son válidas.
std::optional<TimePoint> to_time_point(const dpot::common::UtcTime& u)
{
    using namespace std::chrono;
    if (u.hour < 0 || u.hour > 23 || u.minute < 0 || u.minute > 59 || u.second < 0.0 || u.second >= 60.0)
        return std::nullopt;

    const year_month_day ymd{year{u.year}, month{static_cast<unsigned>(u.month)}, day{static_cast<unsigned>(u.day)}};
    if (!ymd.ok())
        return std::nullopt;

    // Segundos con fracción -> milisegundos enteros (la precisión de la cabecera de dpot)
    const auto ms_total = static_cast<std::int64_t>(std::llround(u.second * 1000.0));
    const auto whole = sys_days{ymd}.time_since_epoch() + hours{u.hour} + minutes{u.minute}
                     + milliseconds{ms_total};
    return TimePoint{duration_cast<system_clock::duration>(whole)};
}

/// true si hay frame_times.csv en la carpeta del fotograma o en cualquiera de sus carpetas padre.
/// Es la misma búsqueda que hace captureTime; sirve para saber si una fila que falta merece aviso.
bool frame_times_nearby(const fs::path& png)
{
    fs::path dir = png.parent_path();
    while (true)
    {
        std::error_code ec;
        if (fs::exists(dir / "frame_times.csv", ec))
            return true;
        const fs::path up = dir.parent_path();
        if (up == dir || up.empty())          // llegamos a la raíz
            return false;
        dir = up;
    }
}

/// Valida la cabecera y decodifica el PNG con dpot.
/// Devuelve cadena vacía si todo va bien, o el motivo del fallo. No lanza excepciones.
std::string decode_png(const std::string& path, int width, int height, dpot::common::Frame& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return "no se puede abrir " + path;

    // 1. Cabecera: 33 bytes bastan para firma, IHDR, tamaño, profundidad y tipo de color
    std::uint8_t head[33] = {};
    in.read(reinterpret_cast<char*>(head), sizeof(head));
    const std::string header_error =
        validate_png_header(head, static_cast<std::size_t>(in.gcount()), width, height);
    if (!header_error.empty())
        return header_error;

    // 2. Decodificar el fichero entero con dpot (no lanza; devuelve false con el motivo)
    std::string error;
    if (!dpot::io::loadFrame(path, out, &error))
        return "PNG ilegible: " + error;

    // 3. Comprobación final de tamaño contra la serie
    if (out.width != width || out.height != height)
        return "tamaño " + std::to_string(out.width) + "x" + std::to_string(out.height) +
               " distinto del de la serie";
    return {};
}

/// Compara los campos constantes de un .txt de un fotograma con los de la serie (§3).
/// Cada diferencia añade un aviso al fotograma. Los ajustes que cambian (ganancia...) no se comparan.
void compare_series(const SeriesInfo& ref, const SeriesInfo& now, std::vector<std::string>& out)
{
    if (!now.camera_id.empty() && now.camera_id != ref.camera_id)
        out.push_back("cámara distinta dentro de la serie: '" + now.camera_id + "' frente a '" + ref.camera_id + "'");
    if (now.width != ref.width || now.height != ref.height)
        out.push_back("tamaño distinto dentro de la serie");
    if (now.roi_start_x != ref.roi_start_x || now.roi_start_y != ref.roi_start_y)
        out.push_back("recorte (StartX/StartY) distinto dentro de la serie");
    if (now.acquisition_flip != ref.acquisition_flip)
        out.push_back("Flip distinto dentro de la serie");
    if (now.colour_format != ref.colour_format)
        out.push_back("formato de color distinto dentro de la serie");
}

} // namespace

std::string validate_png_header(const std::uint8_t* bytes, std::size_t size,
                                int expected_width, int expected_height)
{
    // Firma PNG fija de 8 bytes y nombre del primer chunk
    static constexpr std::uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static constexpr char ihdr[4] = {'I', 'H', 'D', 'R'};

    if (!bytes || size < 33)
        return "PNG demasiado corto para su cabecera";
    if (!std::equal(std::begin(signature), std::end(signature), bytes))
        return "no es un PNG (firma incorrecta)";
    // El chunk IHDR debe tener 13 bytes de datos y llamarse "IHDR"
    if (read_be32(bytes + 8) != 13 || !std::equal(std::begin(ihdr), std::end(ihdr), bytes + 12))
        return "cabecera IHDR no encontrada";

    // Datos de IHDR: ancho (16..19), alto (20..23), profundidad (24), tipo de color (25)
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

bool PngSequenceSource::uses_avi_rule() const
{
    // Serie convertida desde AVI: el .txt trae inicio, fin y número de fotogramas
    return series_ && series_->start_capture && series_->end_capture && series_->frame_count;
}

OpenResult PngSequenceSource::open() noexcept
{
    // Un open() empieza de cero (§4)
    close();
    stop_requested_ = false;
    stats_ = SourceStats{};

    try
    {
        OpenResult result;

        if (config_.directory.empty())
            return OpenResult{false, "no se ha indicado la carpeta de la secuencia", {}};

        std::error_code ec;
        if (!fs::is_directory(config_.directory, ec))
            return OpenResult{false, "no es una carpeta: " + config_.directory, {}};

        // ---- 1. Escanear la carpeta: solo PNG con patrón de nombre válido ----
        std::vector<Entry> found;
        for (fs::directory_iterator it(config_.directory, ec), last; !ec && it != last; it.increment(ec))
        {
            const fs::path p = it->path();
            const std::string name = p.filename().string();
            if (!is_png_name(name))
                continue;                     // .txt, .avi y otros: no son fotogramas

            const auto number = sequence_number(name);
            if (!number)
            {
                result.warnings.push_back("fichero ignorado (no sigue el patrón de nombre): " + name);
                continue;
            }

            Entry e;
            e.number = *number;
            e.png_path = p.string();
            const std::string txt = e.png_path + ".txt";   // el .txt del fotograma va al lado
            std::error_code ec_txt;
            if (fs::exists(txt, ec_txt))
                e.txt_path = txt;
            found.push_back(std::move(e));
        }
        if (ec)
            return OpenResult{false, "error al leer la carpeta: " + ec.message(), result.warnings};
        if (found.empty())
            return OpenResult{false, "no hay fotogramas PNG en la carpeta", result.warnings};

        // ---- 2. Ordenar por NNNN. Si un número se repite, se conserva el primero y se avisa (§7) ----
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
        first_number_ = entries_.front().number;   // index 0 corresponde a este NNNN

        // ---- 3. Metadatos de la serie: .txt indicado, o el primero que exista ----
        std::string txt_path = config_.series_txt.value_or("");
        if (txt_path.empty())
            for (const auto& e : entries_)
                if (!e.txt_path.empty()) { txt_path = e.txt_path; break; }

        SeriesInfo base;                      // campos de serie de partida
        AcquisitionSettings base_acq;         // ajustes de partida
        if (!txt_path.empty())
        {
            const AsicapParseResult txt = parse_asicap_txt(txt_path);
            result.warnings.insert(result.warnings.end(), txt.warnings.begin(), txt.warnings.end());
            if (!txt.ok)
                return OpenResult{false, txt.error, result.warnings};
            base = txt.series;
            base_acq = txt.acquisition;
        }
        else if (config_.manual_series)
        {
            // §6.1: sin ningún .txt, la configuración mínima sustituye a los metadatos
            base = *config_.manual_series;
            base_acq = config_.manual_acquisition.value_or(AcquisitionSettings{});
            result.warnings.push_back("sin .txt de ASICap: se usa la configuración mínima");
        }
        else
        {
            return OpenResult{false,
                              "no hay ningún .txt de ASICap en la serie ni configuración mínima",
                              result.warnings};
        }

        // ---- 4. Identificador de cámara: manda la configuración; si no, el del .txt ----
        const std::string camera = config_.camera_id.value_or(base.camera_id);
        if (config_.camera_id && !base.camera_id.empty() && *config_.camera_id != base.camera_id)
            result.warnings.push_back("camera_id de la configuración ('" + *config_.camera_id +
                                      "') distinto del de la cabecera ('" + base.camera_id + "')");
        if (camera.empty())
            return OpenResult{false, "no se puede identificar la cámara: configure camera_id", result.warnings};

        if (base.width <= 0 || base.height <= 0)
            return OpenResult{false, "tamaño de imagen de la serie no válido", result.warnings};

        // ---- 5. Construir SeriesInfo compartido ----
        auto series = std::make_shared<SeriesInfo>(base);
        series->source_name  = config_.directory;
        series->camera_id    = camera;
        series->is_live      = false;
        series->frame_period = config_.frame_period;   // el .txt no lo trae
        if (!series->output_format)
            series->output_format = "PNG";

        const auto geometry = check_geometry(camera, series->width, series->height,
                                             series->roi_start_x, series->roi_start_y);
        result.warnings.insert(result.warnings.end(), geometry.begin(), geometry.end());

        // ---- 6. Consistencia del vídeo: frame_count debe coincidir con el número de PNG (§7) ----
        avi_consistent_ = true;
        if (series->frame_count && entries_.size() != *series->frame_count)
        {
            avi_consistent_ = false;
            result.warnings.push_back("frame_count del .txt (" + std::to_string(*series->frame_count) +
                                      ") distinto del número de PNG (" + std::to_string(entries_.size()) +
                                      "): las horas por AVI quedan Unknown");
        }

        // ---- 7. Estado inicial. Hasta aquí series_ no estaba asignado, así que uses_avi_rule() dependía de nada ----
        series_ = series;
        last_acquisition_ = base_acq;
        cursor_ = 0;
        next_index_ = 0;
        opened_ = true;

        // ---- 8. Horas: avisos de configuración y búsqueda de frame_times.csv ----
        if (!config_.frame_period && !uses_avi_rule())
            result.warnings.push_back("sin frame_period: las horas por sesión y por nombre quedan Unknown");

        csv_present_ = frame_times_nearby(fs::path(entries_.front().png_path));

        // Hora de referencia para since_series_start: la del fotograma 0
        dpot::io::TimeSource base_source = dpot::io::TimeSource::NONE;
        base_time_ = time_for(entries_.front(), 0, base_source);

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
    avi_consistent_ = true;
    csv_present_ = false;
    base_time_ = FrameTime{};
    last_acquisition_ = AcquisitionSettings{};
}

std::shared_ptr<const SeriesInfo> PngSequenceSource::series_info() const noexcept
{
    return opened_ ? series_ : std::shared_ptr<const SeriesInfo>{};
}

FrameTime PngSequenceSource::time_for(const Entry& e, std::uint64_t index,
                                      dpot::io::TimeSource& source) const
{
    source = dpot::io::TimeSource::NONE;
    if (!series_)
        return FrameTime{};

    // 1. Vídeo convertido a PNG: inicio y fin de la captura. No necesita periodo
    if (uses_avi_rule())
    {
        // Si el número de PNG no cuadra con frame_count, la fórmula no vale: Unknown (§7)
        if (!avi_consistent_)
            return FrameTime{};
        return time_from_avi(*series_->start_capture, *series_->end_capture, *series_->frame_count, index);
    }

    // 2. Resto de casos: captureTime decide la fuente (CSV > sesión > nombre)
    dpot::common::UtcTime utc;
    source = dpot::io::captureTime(e.png_path, utc);

    switch (source)
    {
        case dpot::io::TimeSource::FRAME_TIMES:
        {
            // Regla 1: hora de escritura del propio fotograma. No necesita periodo
            const auto written = to_time_point(utc);
            if (!written) return FrameTime{};
            return time_from_frames_csv(*written);
        }

        case dpot::io::TimeSource::SESSION:
        {
            // Regla 2: inicio de la carpeta + índice × periodo. Necesita periodo
            if (!series_->frame_period) return FrameTime{};
            const auto start = to_time_point(utc);
            if (!start) return FrameTime{};
            return time_from_session(*start, *series_->frame_period, index);
        }

        case dpot::io::TimeSource::FILE_NAME:
        {
            // Regla 3: captureTime solo da HH:MM; sumamos la décima del nombre (× 6 s)
            if (!series_->frame_period) return FrameTime{};
            const auto tenth = tenth_from_file_name(fs::path(e.png_path).filename().string());
            const auto minute = to_time_point(utc);
            if (!tenth || !minute) return FrameTime{};
            return time_from_filename(shift(*minute, std::chrono::seconds(6 * *tenth)),
                                      *series_->frame_period, index);
        }

        case dpot::io::TimeSource::NONE:
        default:
            return FrameTime{};               // ninguna fuente: hora Unknown (§2.3, regla 4)
    }
}

ReadResult PngSequenceSource::read(std::chrono::milliseconds) noexcept
{
    ReadResult r;

    try
    {
        // Leer sin open() correcto: Fatal (§5)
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
        const std::uint64_t expected = next_index_;               // índice que toca
        const std::uint64_t actual = e.number - first_number_;    // índice que tiene el fichero actual

        // Hueco en la numeración: cada índice que falta es un Corrupt. El fichero espera su turno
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

        // Fichero desaparecido: Fatal (§5). No se consume, para que el llamante decida
        std::error_code ec;
        if (!fs::exists(e.png_path, ec))
        {
            r.status = ReadStatus::Fatal;
            r.message = "fichero desaparecido: " + e.png_path;
            return r;
        }

        // A partir de aquí el fichero se consume, esté bien o mal, para no quedarse atascado
        ++cursor_;
        next_index_ = actual + 1;
        r.index = actual;

        // Decodificar con validación de cabecera y dpot
        dpot::common::Frame image;
        const std::string error = decode_png(e.png_path, series_->width, series_->height, image);
        if (!error.empty())
        {
            r.status = ReadStatus::Corrupt;
            r.message = error;
            ++stats_.corrupt;
            return r;
        }

        // Ajustes de este fotograma: su .txt. Si no tiene o no se lee, se heredan los del anterior
        if (!e.txt_path.empty())
        {
            const AsicapParseResult t = parse_asicap_txt(e.txt_path);
            if (t.ok)
            {
                last_acquisition_ = t.acquisition;
                compare_series(*series_, t.series, r.warnings);   // avisos de cambios de serie (§3)
            }
            else
            {
                r.warnings.push_back("ajustes no leídos, se usan los del fotograma anterior: " + t.error);
            }
            r.warnings.insert(r.warnings.end(), t.warnings.begin(), t.warnings.end());
        }
        else
        {
            r.warnings.push_back("fotograma sin .txt: se usan los ajustes del fotograma anterior");
        }

        // Construir el Frame completo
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

        // §2.2: los bits de la cámara no pueden superar la profundidad del PNG
        if (frame->bits_per_sample > frame->image.bitDepth)
            r.warnings.push_back("bits_per_sample (" + std::to_string(frame->bits_per_sample) +
                                 ") mayor que la profundidad del PNG (" +
                                 std::to_string(frame->image.bitDepth) + ")");

        // Hora del fotograma (captureTime decide la fuente)
        dpot::io::TimeSource source = dpot::io::TimeSource::NONE;
        frame->time = time_for(e, actual, source);

        // Hay frame_times.csv pero no tiene fila para este fotograma: se avisa (§2.3)
        if (csv_present_ && (source == dpot::io::TimeSource::SESSION || source == dpot::io::TimeSource::FILE_NAME))
            r.warnings.push_back(std::string("sin fila en frame_times.csv para este fotograma: hora por ") +
                                 dpot::io::toString(source));
        if (source == dpot::io::TimeSource::NONE && !uses_avi_rule())
            r.warnings.push_back("sin hora utilizable para este fotograma");

        // since_series_start solo si ambas horas vienen de la misma regla (§2.3)
        if (frame->time.utc && base_time_.utc && frame->time.basis == base_time_.basis)
            frame->time.since_series_start =
                std::chrono::duration_cast<Nanos>(*frame->time.utc - *base_time_.utc);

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
    // Solo hacia delante
    if (!opened_ || index < next_index_)
        return false;

    // Busca el primer fichero con NNNN >= first + index. Solo compara nombres: no abre nada
    const std::uint64_t wanted = first_number_ + index;
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), wanted,
                                     [](const Entry& e, std::uint64_t value) { return e.number < value; });

    cursor_ = static_cast<std::size_t>(it - entries_.begin());
    next_index_ = index;
    return true;
}
*/

//MANULO

// ---------------------------------------------------------------------------------------------------------------------
// PASO 11: PngSequenceSource

namespace
{

struct ParsedPngFilename
{
    std::uint64_t nnnn = 0;
    std::optional<TimePoint> file_t0_utc; // HH:MM + d * 6 s
};

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

/// Reconoce el patrón ASICap: AAAA-MM-DD-HHMM_d-..._NNNN.PNG
std::optional<ParsedPngFilename> parse_asicap_png_name(const std::string& filename)
{
    const auto dot = filename.rfind('.');
    if (dot == std::string::npos || !iequals(std::string_view(filename).substr(dot), ".png"))
        return std::nullopt;

    const std::string stem = filename.substr(0, dot);
    const auto last_us = stem.rfind('_');
    if (last_us == std::string::npos || last_us + 1 >= stem.size())
        return std::nullopt;

    const std::string nnnn_str = stem.substr(last_us + 1);
    ParsedPngFilename out{};
    if (!all_digits(nnnn_str) || !parse_number(nnnn_str, out.nnnn))
        return std::nullopt;

    // Prefijo temporal opcional AAAA-MM-DD-HHMM_d-
    static const std::regex kTimeRe(R"(^(\d{4})-(\d{2})-(\d{2})-(\d{2})(\d{2})_(\d)-.*$)");
    std::smatch m;
    if (std::regex_match(stem, m, kTimeRe))
    {
        const int year = std::stoi(m[1].str());
        const unsigned month = static_cast<unsigned>(std::stoi(m[2].str()));
        const unsigned day = static_cast<unsigned>(std::stoi(m[3].str()));
        const unsigned hour = static_cast<unsigned>(std::stoi(m[4].str()));
        const unsigned minute = static_cast<unsigned>(std::stoi(m[5].str()));
        const unsigned tenth = static_cast<unsigned>(std::stoi(m[6].str()));

        using namespace std::chrono;
        const year_month_day ymd{std::chrono::year{year}, std::chrono::month{month}, std::chrono::day{day}};
        if (ymd.ok() && hour <= 23 && minute <= 59 && tenth <= 9)
        {
            const auto whole = sys_days{ymd}.time_since_epoch() + hours{hour} + minutes{minute} +
                               seconds{tenth * 6u};
            out.file_t0_utc = TimePoint{duration_cast<system_clock::duration>(whole)};
        }
    }
    return out;
}

std::uint32_t read_be32(const unsigned char* p) noexcept
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8)  |
           static_cast<std::uint32_t>(p[3]);
}

/// Convierte la fecha de dpot (UtcTime) a TimePoint.
std::optional<TimePoint> to_time_point(const dpot::common::UtcTime& u)
{
    using namespace std::chrono;
    if (u.hour < 0 || u.hour > 23 || u.minute < 0 || u.minute > 59 || u.second < 0.0 || u.second >= 60.0)
        return std::nullopt;

    const year_month_day ymd{year{u.year}, month{static_cast<unsigned>(u.month)}, day{static_cast<unsigned>(u.day)}};
    if (!ymd.ok())
        return std::nullopt;

    const auto ms_total = static_cast<std::int64_t>(std::llround(u.second * 1000.0));
    const auto whole = sys_days{ymd}.time_since_epoch() + hours{u.hour} + minutes{u.minute} +
                       milliseconds{ms_total};
    return TimePoint{duration_cast<system_clock::duration>(whole)};
}

/// true si hay frame_times.csv en la carpeta del fotograma o en cualquiera de sus carpetas padre.
bool frame_times_nearby(const fs::path& png)
{
    fs::path dir = png.parent_path();
    while (!dir.empty())
    {
        std::error_code ec;
        if (fs::exists(dir / "frame_times.csv", ec))
            return true;
        const fs::path up = dir.parent_path();
        if (up == dir) break;
        dir = up;
    }
    return false;
}

/// Compara los campos constantes de un .txt de un fotograma con los de la serie (§3).
void compare_series(const SeriesInfo& ref, const SeriesInfo& now, std::vector<std::string>& out)
{
    if (!now.camera_id.empty() && now.camera_id != ref.camera_id)
        out.push_back("cámara distinta dentro de la serie: '" + now.camera_id + "' frente a '" + ref.camera_id + "'");
    if (now.width != ref.width || now.height != ref.height)
        out.push_back("tamaño distinto dentro de la serie");
    if (now.roi_start_x != ref.roi_start_x || now.roi_start_y != ref.roi_start_y)
        out.push_back("recorte (StartX/StartY) distinto dentro de la serie");
    if (now.acquisition_flip != ref.acquisition_flip)
        out.push_back("Flip distinto dentro de la serie");
    if (now.colour_format != ref.colour_format)
        out.push_back("formato de color distinto dentro de la serie");
}

} // namespace

std::string validate_png_header(const std::uint8_t* bytes, std::size_t size,
                                int expected_width, int expected_height)
{
    static constexpr std::uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static constexpr char ihdr[4] = {'I', 'H', 'D', 'R'};

    if (!bytes || size < 33)
        return "Cabecera PNG truncada (< 33 bytes)";
    if (!std::equal(std::begin(signature), std::end(signature), bytes))
        return "Firma PNG inválida";
    if (read_be32(bytes + 8) != 13 || !std::equal(std::begin(ihdr), std::end(ihdr), bytes + 12))
        return "Primer chunk no es IHDR válido";

    const std::uint32_t width  = read_be32(bytes + 16);
    const std::uint32_t height = read_be32(bytes + 20);
    const std::uint8_t bit_depth  = bytes[24];
    const std::uint8_t color_type = bytes[25];

    if (color_type != 0)
        return "PNG no es monocromo (color_type=" + std::to_string(color_type) + ")";
    if (bit_depth != 8 && bit_depth != 16)
        return "Profundidad de bits no soportada: " + std::to_string(bit_depth);
    if (expected_width > 0 &&
        (width != static_cast<std::uint32_t>(expected_width) ||
         height != static_cast<std::uint32_t>(expected_height)))
        return "Dimensiones IHDR incompatibles (" + std::to_string(width) + "x" + std::to_string(height) + ")";
    return {};
}

PngSequenceSource::PngSequenceSource(PngSequenceConfig config)
    : config_(std::move(config))
{
}

bool PngSequenceSource::uses_avi_rule() const
{
    return series_ && series_->start_capture && series_->end_capture && series_->frame_count;
}

OpenResult PngSequenceSource::open() noexcept
{
    close();
    stop_requested_.store(false, std::memory_order_release);
    stats_ = SourceStats{};

    try
    {
        OpenResult result;

        if (config_.directory.empty())
            return OpenResult{false, "No se ha indicado el directorio de la secuencia PNG.", {}};

        std::error_code ec;
        if (!fs::exists(config_.directory, ec) || !fs::is_directory(config_.directory, ec))
            return OpenResult{false, "El directorio de secuencia PNG no existe: " + config_.directory, {}};

        // 1. Escaneo en una pasada: recolectar PNGs y cachear .PNG.txt en unordered_set
        std::vector<Entry> found;
        std::unordered_set<std::string> available_txts;

        for (const auto& dir_entry : fs::directory_iterator(config_.directory, ec))
        {
            if (ec) break;
            if (!dir_entry.is_regular_file(ec))
            {
                ec.clear();
                continue;
            }
            const fs::path p = dir_entry.path();
            const std::string fname = p.filename().string();

            if (fname.size() > 8 && iequals(std::string_view(fname).substr(fname.size() - 8), ".png.txt"))
            {
                available_txts.insert(fname);
                continue;
            }
            if (config_.series_txt && p == fs::path(*config_.series_txt))
                continue;

            const auto parsed = parse_asicap_png_name(fname);
            if (!parsed)
            {
                result.warnings.push_back("Fichero ignorado (no sigue patrón PNG de ASICap): " + fname);
                continue;
            }

            Entry e;
            e.number = parsed->nnnn;
            e.png_path = p.string();
            found.push_back(std::move(e));
        }

        if (ec)
            return OpenResult{false, "Error al leer la carpeta: " + ec.message(), result.warnings};
        if (found.empty())
            return OpenResult{false, "No se encontraron ficheros PNG válidos en: " + config_.directory, result.warnings};

        for (auto& e : found)
        {
            const fs::path p(e.png_path);
            const std::string expected_txt = p.filename().string() + ".txt";
            if (available_txts.contains(expected_txt))
                e.txt_path = (p.parent_path() / expected_txt).string();
        }

        // 2. Ordenar por NNNN (desempate determinista por nombre) y filtrar duplicados
        std::sort(found.begin(), found.end(), [](const Entry& a, const Entry& b) {
            if (a.number != b.number) return a.number < b.number;
            return a.png_path < b.png_path;
        });

        std::vector<Entry> unique;
        unique.reserve(found.size());
        for (auto& e : found)
        {
            if (!unique.empty() && unique.back().number == e.number)
            {
                result.warnings.push_back("Número de fotograma NNNN duplicado (" + std::to_string(e.number) +
                                          "): se ignora " + e.png_path);
                continue;
            }
            unique.push_back(std::move(e));
        }
        entries_ = std::move(unique);
        first_number_ = entries_.front().number;

        // 3. Parsear metadatos de serie usando parse_asicap_txt del módulo
        std::string txt_path = config_.series_txt.value_or("");
        if (txt_path.empty())
        {
            for (const auto& e : entries_)
            {
                if (!e.txt_path.empty())
                {
                    txt_path = e.txt_path;
                    break;
                }
            }
        }

        SeriesInfo base;
        AcquisitionSettings base_acq;
        if (!txt_path.empty())
        {
            const AsicapParseResult txt = parse_asicap_txt(txt_path);
            result.warnings.insert(result.warnings.end(), txt.warnings.begin(), txt.warnings.end());
            if (!txt.ok)
                return OpenResult{false, txt.error, result.warnings};
            base = txt.series;
            base_acq = txt.acquisition;
        }
        else if (config_.manual_series)
        {
            base = *config_.manual_series;
            base_acq = config_.manual_acquisition.value_or(AcquisitionSettings{});
            result.warnings.push_back("Sin .txt de ASICap: se usa la configuración mínima.");
        }
        else
        {
            return OpenResult{false,
                              "Ningún fotograma tiene .txt y no se aportaron parámetros mínimos en manual_series.",
                              result.warnings};
        }

        // 4. Validar cámara y geometría con check_geometry
        const std::string camera = config_.camera_id.value_or(base.camera_id);
        if (config_.camera_id && !base.camera_id.empty() && *config_.camera_id != base.camera_id)
            result.warnings.push_back("camera_id de la configuración ('" + *config_.camera_id +
                                      "') distinto del de la cabecera ('" + base.camera_id + "')");
        if (camera.empty())
            return OpenResult{false, "No se puede identificar la cámara: configure camera_id.", result.warnings};
        if (base.width <= 0 || base.height <= 0)
            return OpenResult{false, "Dimensiones de imagen de la serie no válidas.", result.warnings};

        // 5. Validar cabecera IHDR del primer PNG real
        {
            std::ifstream f(entries_.front().png_path, std::ios::binary);
            if (!f.is_open())
                return OpenResult{false, "No se pudo abrir el primer PNG: " + entries_.front().png_path, result.warnings};
            std::array<unsigned char, 33> buf{};
            f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            const std::string ihdr_err = validate_png_header(
                buf.data(), static_cast<std::size_t>(f.gcount()), base.width, base.height);
            if (!ihdr_err.empty())
                return OpenResult{false, "Primer fotograma inválido: " + ihdr_err, result.warnings};
        }

        auto series = std::make_shared<SeriesInfo>(base);
        series->source_name  = config_.directory;
        series->camera_id    = camera;
        series->is_live      = false;
        series->frame_period = config_.frame_period;
        if (!series->output_format)
            series->output_format = "PNG";

        const auto geom_warnings = check_geometry(camera, series->width, series->height,
                                                  series->roi_start_x, series->roi_start_y);
        result.warnings.insert(result.warnings.end(), geom_warnings.begin(), geom_warnings.end());

        // 6. Consistencia de vídeo (AVI convertido a PNG)
        const std::uint64_t total_span_frames = (entries_.back().number - first_number_) + 1;
        avi_consistent_ = true;
        if (series->frame_count && total_span_frames != *series->frame_count)
        {
            avi_consistent_ = false;
            result.warnings.push_back("FrameCount del .txt (" + std::to_string(*series->frame_count) +
                                      ") no coincide con los fotogramas de la serie (" +
                                      std::to_string(total_span_frames) + ")");
        }

        series_ = series;
        last_acquisition_ = base_acq;
        cursor_ = 0;
        next_index_ = 0;
        opened_ = true;

        if (!config_.frame_period && !uses_avi_rule())
            result.warnings.push_back("Sin frame_period: las horas por sesión y por nombre quedan Unknown.");

        csv_present_ = frame_times_nearby(fs::path(entries_.front().png_path));

        dpot::io::TimeSource base_source = dpot::io::TimeSource::NONE;
        base_time_ = time_for(entries_.front(), 0, base_source);

        result.ok = true;
        return result;
    }
    catch (...)
    {
        close();
        return OpenResult{false, "Error inesperado abriendo secuencia PNG.", {}};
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
    avi_consistent_ = true;
    csv_present_ = false;
    base_time_ = FrameTime{};
    last_acquisition_ = AcquisitionSettings{};
}

std::shared_ptr<const SeriesInfo> PngSequenceSource::series_info() const noexcept
{
    return opened_ ? series_ : std::shared_ptr<const SeriesInfo>{};
}

FrameTime PngSequenceSource::time_for(const Entry& e, std::uint64_t index,
                                      dpot::io::TimeSource& source) const
{
    source = dpot::io::TimeSource::NONE;
    if (!series_)
        return FrameTime{};

    if (uses_avi_rule())
    {
        if (!avi_consistent_)
            return FrameTime{};
        return time_from_avi(*series_->start_capture, *series_->end_capture, *series_->frame_count, index);
    }

    dpot::common::UtcTime utc;
    source = dpot::io::captureTime(e.png_path, utc);

    switch (source)
    {
        case dpot::io::TimeSource::FRAME_TIMES:
        {
            const auto written = to_time_point(utc);
            if (!written) return FrameTime{};
            return time_from_frames_csv(*written);
        }

        case dpot::io::TimeSource::SESSION:
        {
            if (!series_->frame_period) return FrameTime{};
            const auto start = to_time_point(utc);
            if (!start) return FrameTime{};
            return time_from_session(*start, *series_->frame_period, index);
        }

        case dpot::io::TimeSource::FILE_NAME:
        {
            if (!series_->frame_period) return FrameTime{};
            const auto parsed_name = parse_asicap_png_name(fs::path(e.png_path).filename().string());
            if (parsed_name && parsed_name->file_t0_utc)
                return time_from_filename(*parsed_name->file_t0_utc, *series_->frame_period, index);

            const auto minute = to_time_point(utc);
            if (!minute) return FrameTime{};
            return time_from_filename(*minute, *series_->frame_period, index);
        }

        case dpot::io::TimeSource::NONE:
        default:
            return FrameTime{};
    }
}

ReadResult PngSequenceSource::read(std::chrono::milliseconds) noexcept
{
    ReadResult r;
    try
    {
        if (!opened_ || !series_)
        {
            r.status = ReadStatus::Fatal;
            r.message = "read() invocado sobre PngSequenceSource cerrada.";
            return r;
        }
        if (stop_requested_.load(std::memory_order_acquire) || cursor_ >= entries_.size())
        {
            r.status = ReadStatus::EndOfSource;
            if (stop_requested_.load(std::memory_order_acquire))
                r.message = "Lectura detenida por request_stop().";
            return r;
        }

        const Entry& e = entries_[cursor_];
        const std::uint64_t expected = next_index_;
        const std::uint64_t actual = e.number - first_number_;

        // 1. Hueco de numeración NNNN -> Corrupt (§5, §7)
        if (actual > expected)
        {
            ++stats_.corrupt;
            next_index_ = expected + 1;
            r.status = ReadStatus::Corrupt;
            r.index = expected;
            r.message = "Hueco en secuencia PNG: falta el fotograma índice " + std::to_string(expected);
            return r;
        }

        // Fichero desaparecido en disco -> Fatal (§5)
        std::error_code ec;
        if (!fs::exists(e.png_path, ec))
        {
            r.status = ReadStatus::Fatal;
            r.message = "Fichero desaparecido: " + e.png_path;
            return r;
        }

        ++cursor_;
        next_index_ = actual + 1;
        r.index = actual;

        // 2. Validación previa de cabecera IHDR (33 bytes) antes de decodificar (§6.1)
        {
            std::ifstream f(e.png_path, std::ios::binary);
            if (!f.is_open())
            {
                ++stats_.corrupt;
                r.status = ReadStatus::Corrupt;
                r.message = "No se pudo abrir el PNG: " + e.png_path;
                return r;
            }
            std::array<unsigned char, 33> buf{};
            f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            const std::string ihdr_err = validate_png_header(
                buf.data(), static_cast<std::size_t>(f.gcount()), series_->width, series_->height);
            if (!ihdr_err.empty())
            {
                ++stats_.corrupt;
                r.status = ReadStatus::Corrupt;
                r.message = ihdr_err + " en " + fs::path(e.png_path).filename().string();
                return r;
            }
        }

        // 3. Decodificación con dpot::io::loadFrame
        dpot::common::Frame raw_img{};
        std::string load_err;
        if (!dpot::io::loadFrame(e.png_path, raw_img, &load_err))
        {
            ++stats_.corrupt;
            r.status = ReadStatus::Corrupt;
            r.message = load_err.empty() ? ("Fallo decodificando PNG: " + e.png_path) : load_err;
            return r;
        }
        if (raw_img.width != series_->width || raw_img.height != series_->height)
        {
            ++stats_.corrupt;
            r.status = ReadStatus::Corrupt;
            r.message = "Dimensiones decodificadas incompatibles en " + fs::path(e.png_path).filename().string();
            return r;
        }

        // 4. Ajustes por fotograma (.txt) o herencia hacia delante/atrás (§3, §6.1)
        if (!e.txt_path.empty())
        {
            const AsicapParseResult pt = parse_asicap_txt(e.txt_path);
            if (!pt.ok)
            {
                ++stats_.corrupt;
                r.status = ReadStatus::Corrupt;
                r.message = pt.error;
                return r;
            }
            r.warnings.insert(r.warnings.end(), pt.warnings.begin(), pt.warnings.end());
            compare_series(*series_, pt.series, r.warnings);
            last_acquisition_ = pt.acquisition;
        }
        else
        {
            if (actual == 0)
                r.warnings.push_back("Primer fotograma sin .txt: ajustes heredados del siguiente .txt disponible.");
            else
                r.warnings.push_back("Fotograma sin .txt: ajustes heredados del fotograma anterior.");
        }

        // 5. Marca temporal y since_series_start
        dpot::io::TimeSource source = dpot::io::TimeSource::NONE;
        const FrameTime ft = time_for(e, actual, source);

        if (csv_present_ && (source == dpot::io::TimeSource::SESSION || source == dpot::io::TimeSource::FILE_NAME))
            r.warnings.push_back("frame_times.csv existe pero no contiene entrada para este fotograma.");
        if (source == dpot::io::TimeSource::NONE && !uses_avi_rule())
            r.warnings.push_back("Sin hora utilizable para este fotograma.");

        auto out_frame = std::make_shared<Frame>();
        out_frame->index = actual;
        out_frame->image = std::move(raw_img);
        out_frame->bits_per_sample = (out_frame->image.bitDepth == 16) ? 16 : 8;
        out_frame->white_level = (out_frame->bits_per_sample == 16) ? 65535u : 255u;
        out_frame->pixel_format = bayer_format_at(
            series_->sensor_pattern, series_->roi_start_x, series_->roi_start_y);
        out_frame->acquisition = last_acquisition_;
        out_frame->time = ft;
        out_frame->series = series_;

        if (out_frame->time.utc && base_time_.utc && out_frame->time.basis == base_time_.basis)
        {
            out_frame->time.since_series_start =
                std::chrono::duration_cast<Nanos>(*out_frame->time.utc - *base_time_.utc);
        }

        ++stats_.delivered;
        r.status = ReadStatus::Ok;
        r.frame = std::move(out_frame);
        return r;
    }
    catch (...)
    {
        ++stats_.corrupt;
        r.status = ReadStatus::Corrupt;
        r.message = "Excepción capturada leyendo fotograma PNG.";
        return r;
    }
}

void PngSequenceSource::request_stop() noexcept
{
    stop_requested_.store(true, std::memory_order_release);
}

bool PngSequenceSource::is_live() const noexcept
{
    return false;
}

SourceStats PngSequenceSource::stats() const noexcept
{
    return stats_;
}

SkippableFrameSource* PngSequenceSource::skipper() noexcept
{
    return this;
}

bool PngSequenceSource::skip_to(std::uint64_t index) noexcept
{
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