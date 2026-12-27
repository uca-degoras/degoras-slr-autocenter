// BM_LecturaPng: coste de leer un fotograma PNG RAW8 a tamaño real (experimento
// docs/experimentos/2026-12-26_lectura_png_tamano_real.md).
//
// Uso: BM_LecturaPng <carpeta_serie> [--pasadas N] [--crudo <carpeta_temporal>] [--hilos K1,K2,...]
//
//  - <carpeta_serie>: carpeta con AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG y sus .txt (serie real o sintética).
//  - --pasadas N: veces que se recorre la serie por cada medida (por defecto 2). Antes se hace una pasada de
//    calentamiento que no se cuenta. Lecturas por medida = N × (ficheros de la serie).
//  - --crudo <carpeta>: además escribe en esa carpeta los píxeles sin comprimir (RAW8, un fichero por fotograma) y mide
//    leerlos y pasarlos a 16 bits. Es la alternativa «formato sin compresión» del simulador.
//  - --hilos K1,K2,...: además decodifica la serie con cada K hilos a la vez (cada hilo, un fotograma distinto con loadFrame) y da el
//    tiempo por fotograma que sale de dividir el tiempo total entre los fotogramas (rendimiento, no latencia). Es la
//    alternativa «decodificar por adelantado con varios hilos» del simulador.
//
// Fases medidas, cada una sobre los mismos ficheros y con la caché del sistema de ficheros ya caliente (la
// pasada de calentamiento los lee antes): el tiempo de disco frío NO se mide.
//   1. leer el fichero entero a memoria (std::ifstream)
//   2. decodificar el PNG desde memoria a 8 bits (stb_image, la misma librería que usa dpot)
//   3. pasar de 8 a 16 bits (×257) y guardar en un vector: lo que loadFrame deja en Frame::image
//   4. dpot::io::loadFrame completo (abrir + decodificar + convertir; es lo que llama PngSequenceSource)
//   5. PngSequenceSource::read completo (cabecera, loadFrame, .txt, hora, Frame)
//   6. (con --crudo) leer el fichero sin comprimir y pasarlo a 16 bits
//   7. (con --hilos) rendimiento de loadFrame con K hilos
// 4 y 5 incluyen a 1-3; la diferencia 5 − 4 es el coste de lo que añade la fuente.
//
// C++20 estándar, sin APIs de plataforma.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numeric>
#include <utility>
#include <string>
#include <thread>
#include <vector>

#include <stb_image.h>

#include "common/frame.h"
#include "frame_source/frame_source.hpp"
#include "io/png_io.h"

namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

struct Stats
{
    double mean = 0.0, median = 0.0, p95 = 0.0, max = 0.0;
    std::size_t n = 0;
};

Stats summarize(std::vector<double> v)
{
    Stats s;
    s.n = v.size();
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    s.median = v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    // Percentil 95 por el método del rango más próximo (índice ceil(0,95·n) − 1).
    const std::size_t k = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(v.size())));
    s.p95 = v[std::min(v.size() - 1, k == 0 ? 0 : k - 1)];
    s.max = v.back();
    return s;
}

void print_row(const char* name, const Stats& s)
{
    std::printf("| %-44s | %9.2f | %9.2f | %9.2f | %9.2f | %4zu |\n", name, s.mean, s.median, s.p95, s.max, s.n);
}

bool read_file(const std::string& path, std::vector<unsigned char>& out)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamsize size = f.tellg();
    f.seekg(0);
    out.resize(static_cast<std::size_t>(size));
    f.read(reinterpret_cast<char*>(out.data()), size);
    return static_cast<bool>(f);
}

std::vector<std::string> list_pngs(const std::string& dir)
{
    std::vector<std::string> v;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
    {
        const std::string ext = e.path().extension().string();
        if (e.is_regular_file() && (ext == ".PNG" || ext == ".png")) v.push_back(e.path().string());
    }
    std::sort(v.begin(), v.end());
    return v;
}

std::string cpu_name()
{
    // Windows exporta el nombre en una variable de entorno; en Linux se lee de /proc/cpuinfo.
    if (const char* e = std::getenv("PROCESSOR_IDENTIFIER")) return e;
    std::ifstream f("/proc/cpuinfo");
    for (std::string line; std::getline(f, line);)
        if (line.rfind("model name", 0) == 0 && line.find(':') != std::string::npos) return line.substr(line.find(':') + 2);
    return "desconocida";
}

}   // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "Uso: %s <carpeta_serie> [--pasadas N] [--crudo <carpeta_temporal>] [--hilos K1,K2,...]\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    int passes = 2;
    std::string raw_dir;
    std::vector<int> thread_counts;
    for (int i = 2; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--pasadas" && i + 1 < argc) passes = std::max(1, std::atoi(argv[++i]));
        else if (a == "--crudo" && i + 1 < argc) raw_dir = argv[++i];
        else if (a == "--hilos" && i + 1 < argc)
        {
            const std::string list = argv[++i];
            for (std::size_t pos = 0; pos < list.size();)
            {
                const std::size_t comma = list.find(',', pos);
                const int k = std::atoi(list.substr(pos, comma == std::string::npos ? comma : comma - pos).c_str());
                if (k > 0) thread_counts.push_back(k);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        else { std::fprintf(stderr, "Argumento no reconocido: %s\n", a.c_str()); return 2; }
    }

    const std::vector<std::string> files = list_pngs(dir);
    if (files.empty()) { std::fprintf(stderr, "Sin PNG en %s\n", dir.c_str()); return 2; }

    std::printf("Serie: %s (%zu ficheros), %d pasadas por medida\n", dir.c_str(), files.size(), passes);
    std::printf("CPU: %s; hilos de hardware: %u (la medida usa un solo hilo)\n", cpu_name().c_str(),
                std::thread::hardware_concurrency());
#ifdef NDEBUG
    std::printf("Compilación: NDEBUG (Release)\n");
#else
    std::printf("Compilación: SIN NDEBUG (no es Release; los tiempos no valen)\n");
#endif

    std::vector<double> t_file, t_decode, t_convert, t_loadframe, t_source, t_raw;
    std::vector<unsigned char> bytes;
    std::vector<std::uint16_t> wide;
    int width = 0, height = 0;
    std::uintmax_t png_bytes = 0;

    // Sin compresión: se escribe una vez, fuera de las medidas, a partir del primer decodificado de cada fichero.
    std::vector<std::string> raw_files;
    if (!raw_dir.empty())
    {
        std::error_code ec;
        fs::create_directories(raw_dir, ec);
        for (std::size_t i = 0; i < files.size(); ++i)
        {
            if (!read_file(files[i], bytes)) return 1;
            int w = 0, h = 0, n = 0;
            unsigned char* p = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 1);
            if (!p) return 1;
            const std::string name = (fs::path(raw_dir) / ("crudo_" + std::to_string(i) + ".raw8")).string();
            std::ofstream o(name, std::ios::binary);
            o.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(static_cast<std::size_t>(w) * h));
            stbi_image_free(p);
            raw_files.push_back(name);
        }
    }

    for (int pass = -1; pass < passes; ++pass)   // pass == -1: calentamiento, no se cuenta
    {
        const bool count = pass >= 0;

        for (const auto& f : files)
        {
            auto t0 = Clock::now();
            if (!read_file(f, bytes)) { std::fprintf(stderr, "No se pudo leer %s\n", f.c_str()); return 1; }
            const double a = ms_since(t0);
            png_bytes = bytes.size();

            t0 = Clock::now();
            int w = 0, h = 0, n = 0;
            unsigned char* p = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 1);
            const double b = ms_since(t0);
            if (!p) { std::fprintf(stderr, "No se pudo decodificar %s\n", f.c_str()); return 1; }
            width = w; height = h;

            t0 = Clock::now();
            wide.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
            for (std::size_t i = 0; i < wide.size(); ++i) wide[i] = static_cast<std::uint16_t>(p[i] * 257u);
            const double c = ms_since(t0);
            stbi_image_free(p);

            if (count) { t_file.push_back(a); t_decode.push_back(b); t_convert.push_back(c); }
        }

        for (const auto& f : files)
        {
            dpot::common::Frame fr;
            const auto t0 = Clock::now();
            const bool ok = dpot::io::loadFrame(f, fr);
            const double d = ms_since(t0);
            if (!ok) { std::fprintf(stderr, "loadFrame falló en %s\n", f.c_str()); return 1; }
            if (count) t_loadframe.push_back(d);
        }

        {
            frame_source::PngSequenceConfig cfg;
            cfg.directory = dir;
            cfg.frame_period = std::chrono::duration_cast<frame_source::Nanos>(std::chrono::milliseconds(285));
            frame_source::PngSequenceSource src(cfg);
            const auto o = src.open();
            if (!o.ok) { std::fprintf(stderr, "open() falló: %s\n", o.message.c_str()); return 1; }
            for (;;)
            {
                const auto t0 = Clock::now();
                const auto r = src.read(std::chrono::milliseconds(0));
                const double d = ms_since(t0);
                if (r.status == frame_source::ReadStatus::EndOfSource) break;
                if (r.status != frame_source::ReadStatus::Ok)
                {
                    std::fprintf(stderr, "read() devolvió estado %d: %s\n", static_cast<int>(r.status), r.message.c_str());
                    return 1;
                }
                if (count) t_source.push_back(d);
            }
        }

        for (const auto& f : raw_files)
        {
            const auto t0 = Clock::now();
            if (!read_file(f, bytes)) return 1;
            wide.resize(bytes.size());
            for (std::size_t i = 0; i < bytes.size(); ++i) wide[i] = static_cast<std::uint16_t>(bytes[i] * 257u);
            const double d = ms_since(t0);
            if (count) t_raw.push_back(d);
        }
    }

    // Rendimiento con varios hilos: cada pasada reparte los ficheros entre K hilos y se anota wall / fotogramas.
    std::vector<std::pair<int, std::vector<double>>> t_par;
    for (const int threads : thread_counts)
    {
        std::vector<double> samples;
        for (int pass = -1; pass < passes; ++pass)
        {
            std::atomic<std::size_t> next{0};
            std::atomic<bool> failed{false};
            const auto t0 = Clock::now();
            std::vector<std::thread> pool;
            for (int k = 0; k < threads; ++k)
                pool.emplace_back([&] {
                    for (std::size_t i = next.fetch_add(1); i < files.size(); i = next.fetch_add(1))
                    {
                        dpot::common::Frame fr;
                        if (!dpot::io::loadFrame(files[i], fr)) failed = true;
                    }
                });
            for (auto& t : pool) t.join();
            if (failed) { std::fprintf(stderr, "loadFrame falló en el reparto por hilos\n"); return 1; }
            if (pass >= 0) samples.push_back(ms_since(t0) / static_cast<double>(files.size()));
        }
        t_par.emplace_back(threads, std::move(samples));
    }

    std::printf("Tamaño de imagen: %d×%d (%.2f Mpx); PNG de %.1f MB (último fichero)\n", width, height,
                static_cast<double>(width) * height / 1e6, static_cast<double>(png_bytes) / 1e6);
    std::printf("\n| Fase (ms por fotograma)                      |     media |   mediana |       p95 |    máximo |    n |\n");
    std::printf("| --- | ---: | ---: | ---: | ---: | ---: |\n");
    print_row("1. leer el fichero a memoria", summarize(t_file));
    print_row("2. decodificar PNG (desde memoria, 8 bits)", summarize(t_decode));
    print_row("3. pasar a 16 bits (×257) en un vector", summarize(t_convert));
    print_row("4. dpot::io::loadFrame (todo junto)", summarize(t_loadframe));
    print_row("5. PngSequenceSource::read (todo junto)", summarize(t_source));
    if (!t_raw.empty()) print_row("6. fichero sin compresión: leer + pasar a 16 b", summarize(t_raw));
    for (const auto& [k, samples] : t_par)
    {
        char name[64];
        std::snprintf(name, sizeof name, "7. loadFrame, %d hilos (rendimiento)", k);
        print_row(name, summarize(samples));   // una muestra por pasada: n = pasadas
    }
    return 0;
}
