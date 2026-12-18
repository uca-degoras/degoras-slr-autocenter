#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "check.h"
#include "io/png_io.h"
#include "frame_source/frame_source.hpp"

using namespace frame_source;
namespace fs = std::filesystem;

namespace
{
std::chrono::milliseconds ms(std::int64_t v) { return std::chrono::milliseconds(v); }

// Gestión limpia de directorios temporales por caso de prueba (RAII)
struct QATempDir
{
    fs::path path;

    explicit QATempDir(const std::string& tag)
        : path(fs::temp_directory_path() / ("qa_bb_" + tag))
    {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }

    ~QATempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_raw_file(const fs::path& p, const std::string& content)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    out << content;
}

void write_png8(const fs::path& p, int w, int h, std::uint8_t pixel_val)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    dpot::common::Frame f;
    f.width = w;
    f.height = h;
    f.bitDepth = 8;
    f.px.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h),
                static_cast<std::uint16_t>(257 * pixel_val));
    CHECK(dpot::io::saveFrame8(p.string(), f));
}

std::string make_txt(int w, int h, const std::string& colour = "RAW8")
{
    return "[ZWO ASI2600MM Pro]\n"
           "Exposure = 50ms\n"
           "Gain = 100\n"
           "Bin = 1\n"
           "Capture Area Size = " + std::to_string(w) + " * " + std::to_string(h) + "\n"
           "Flip = None\n"
           "Colour Format = " + colour + "\n"
           "StartX = 0\n"
           "StartY = 0\n";
}

std::string frame_filename(int nnnn, const std::string& hhmm_d = "1924_4")
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "2026-10-28-%s-CapObj_%04d.PNG", hhmm_d.c_str(), nnnn);
    return buf;
}

class FakeClock final : public Clock
{
public:
    std::chrono::steady_clock::time_point now() const override { return now_; }
    void sleep_until(std::chrono::steady_clock::time_point t) override
    {
        if (t > now_) now_ = t;
    }
    void advance(std::chrono::milliseconds d) { now_ += d; }

private:
    std::chrono::steady_clock::time_point now_{};
};

// BB-01: Robustez ante entradas malformadas ("ningún caso lanza")
void test_bb01_no_exceptions_on_garbage()
{
    QATempDir tmp("bb01_no_throw");
    bool escaped_exception = false;

    try
    {
        // 1. Nombres de fichero con desbordamientos numéricos (std::stoi) o caracteres raros
        write_png8(tmp.path / "2026-10-28-1924_4-CapObj_999999999999999999999999.PNG", 8, 8, 10);
        write_png8(tmp.path / "2026-10-28-9999_9-CapObj_0001.PNG", 8, 8, 10);
        write_raw_file(tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG", "\x89PNG\r\n\x1a\nCORRUPT_HEADER");
        write_raw_file(tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG.txt", "\x00\xff\xfe\xfd_BINARIO_ROTO");

        // 2. CSV malformado con fechas imposibles y columnas incompletas
        write_raw_file(tmp.path / "frame_times.csv",
                       "path,utc\n"
                       "sin_coma_ni_fecha\n"
                       "2026-10-28-1924_4-CapObj_0001.PNG,2026-99-99T99:99:99Z\n");

        PngSequenceConfig cfg;
        cfg.directory = tmp.path.string();
        cfg.camera_id = "ASI2600MM";
        SeriesInfo s;
        s.width = 8;
        s.height = 8;
        s.colour_format = "RAW8";
        cfg.manual_series = s;

        PngSequenceSource src(cfg);
        const OpenResult o = src.open();
        if (o.ok)
        {
            while (true)
            {
                const ReadResult r = src.read(ms(0));
                if (r.status == ReadStatus::EndOfSource || r.status == ReadStatus::Fatal)
                    break;
            }
        }
        src.close();

        // 3. Llamadas directas a utilidades públicas con basura
        (void)parse_asicap_txt((tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG.txt").string());
        (void)parse_iso_utc("");
        (void)parse_iso_utc("99999999999999999999999999999999999999999Z");
        (void)validate_png_header(nullptr, 100, 8, 8);
    }
    catch (...)
    {
        escaped_exception = true;
    }

    CHECK(!escaped_exception);
}

// BB-02: Ciclo de vida completo (open -> read -> close -> read -> open)
void test_bb02_lifecycle_reopen()
{
    QATempDir tmp("bb02_lifecycle");
    for (int i = 0; i < 3; ++i)
    {
        const fs::path p = tmp.path / frame_filename(i);
        write_png8(p, 8, 8, static_cast<std::uint8_t>(i + 1));
        write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));
    }

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    PngSequenceSource src(cfg);

    // Primera sesión: leemos 2 de 3
    CHECK(src.open().ok);
    CHECK(src.read(ms(0)).index == 0);
    CHECK(src.read(ms(0)).index == 1);
    CHECK(src.stats().delivered == 2);

    // Cerramos a mitad: cualquier lectura posterior debe ser Fatal
    src.close();
    CHECK(src.read(ms(0)).status == ReadStatus::Fatal);

    // Reabrimos: estadísticas a 0 y empieza de nuevo en el índice 0
    CHECK(src.open().ok);
    CHECK(src.stats().delivered == 0);
    const ReadResult r0 = src.read(ms(0));
    CHECK(r0.status == ReadStatus::Ok && r0.index == 0);

    src.close();
}

// BB-03: Uso indebido de la API (llamadas fuera de orden)
void test_bb03_out_of_order_calls()
{
    QATempDir tmp("bb03_api_misuse");
    const fs::path p = tmp.path / frame_filename(0);
    write_png8(p, 8, 8, 42);
    write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    PngSequenceSource src(cfg);

    // Antes de open()
    CHECK(!src.skip_to(0));
    CHECK(src.read(ms(0)).status == ReadStatus::Fatal);
    src.request_stop(); // No debe romper nada antes de abrir

    // Doble open() consecutivo
    CHECK(src.open().ok);
    CHECK(src.read(ms(0)).status == ReadStatus::Ok);
    CHECK(src.open().ok); // Reinicia limpiamente
    CHECK(src.read(ms(0)).index == 0);

    src.close();
}

// BB-04: Jerarquía temporal completa (CSV -> SessionFolder -> FileName)
void test_bb04_three_tier_time_priority()
{
    QATempDir tmp("bb04_time_tiers");

    // Escenario A: Carpeta de sesión con fecha + CSV parcial (solo fotograma 0)
    const fs::path session_dir = tmp.path / "2026-10-28_19_24_41Z";
    write_raw_file(tmp.path / "frame_times.csv",
                   "path,utc\n"
                   "2026-10-28_19_24_41Z/2026-10-28-1924_4-CapObj_0000.PNG,2026-10-28T19:24:42.000Z\n");

    for (int i : {0, 1})
    {
        const fs::path p = session_dir / frame_filename(i);
        write_png8(p, 8, 8, 10);
        write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));
    }

    PngSequenceConfig cfg_a;
    cfg_a.directory = session_dir.string();
    cfg_a.frame_period = ms(200);
    PngSequenceSource src_a(cfg_a);
    CHECK(src_a.open().ok);

    const ReadResult f0 = src_a.read(ms(0));
    CHECK(f0.status == ReadStatus::Ok);
    CHECK(f0.frame->time.basis == TimeBasis::FramesCsv);
    CHECK(f0.frame->time.uncertainty == ms(450));

    const ReadResult f1 = src_a.read(ms(0));
    CHECK(f1.status == ReadStatus::Ok);
    CHECK(f1.frame->time.basis == TimeBasis::SessionFolder);
    CHECK(f1.frame->time.uncertainty == ms(500));
    src_a.close();

    // Escenario B: Sin CSV y carpeta sin fecha -> cae al nombre del fichero (FileName)
    const fs::path plain_dir = tmp.path / "captura_sin_fecha";
    const fs::path p_b = plain_dir / frame_filename(0, "1924_4");
    write_png8(p_b, 8, 8, 10);
    write_raw_file(fs::path(p_b.string() + ".txt"), make_txt(8, 8));

    PngSequenceConfig cfg_b;
    cfg_b.directory = plain_dir.string();
    cfg_b.frame_period = ms(200);
    PngSequenceSource src_b(cfg_b);
    const OpenResult ob = src_b.open();
    CHECK(ob.ok);

    const ReadResult fb = src_b.read(ms(0));
    CHECK(fb.status == ReadStatus::Ok);
    if (fb.frame->time.basis != TimeBasis::FileName)
    {
        std::printf("BB-04 Escenario B -> basis=%d, quality=%d, warnings=%zu\n",
                    static_cast<int>(fb.frame->time.basis),
                    static_cast<int>(fb.frame->time.quality),
                    ob.warnings.size());
        for (const auto& w : ob.warnings)
            std::printf("  warning: %s\n", w.c_str());
    }
    CHECK(fb.frame->time.basis == TimeBasis::FileName);
    CHECK(fb.frame->time.uncertainty == ms(3000));
    src_b.close();
}

// BB-05: Cambio brusco de resolución en mitad de la secuencia
void test_bb05_resolution_mismatch_mid_stream()
{
    QATempDir tmp("bb05_res_change");

    const fs::path p0 = tmp.path / frame_filename(0);
    write_png8(p0, 8, 8, 100);
    write_raw_file(fs::path(p0.string() + ".txt"), make_txt(8, 8));

    // Fotograma 1 con resolución distinta (16x16 frente a 8x8 de la serie)
    const fs::path p1 = tmp.path / frame_filename(1);
    write_png8(p1, 16, 16, 100);

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    const ReadResult r0 = src.read(ms(0));
    CHECK(r0.status == ReadStatus::Ok);
    CHECK(r0.frame != nullptr && r0.frame->view().rows == 8 && r0.frame->view().cols == 8);

    // Debe rechazarse como Corrupt sin provocar crash ni corrupción de memoria
    const ReadResult r1 = src.read(ms(0));
    CHECK(r1.status == ReadStatus::Corrupt);
    CHECK(r1.frame == nullptr);

    src.close();
}

// BB-06: Secuencia con 100 % de fotogramas corruptos
void test_bb06_all_frames_corrupt()
{
    QATempDir tmp("bb06_all_corrupt");
    const fs::path p = tmp.path / frame_filename(5);
    write_raw_file(p, "no soy una imagen png");
    write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    PngSequenceSource src(cfg);

    CHECK(src.open().ok);
    const ReadResult r0 = src.read(ms(0));
    CHECK(r0.status == ReadStatus::Corrupt && r0.index == 0);
    CHECK(src.read(ms(0)).status == ReadStatus::EndOfSource);
    CHECK(src.stats().delivered == 0);
    CHECK(src.stats().corrupt == 1);

    src.close();
}

// BB-07: Bordes de paginación en skip_to (0, actual, fin y tras EndOfSource)
void test_bb07_skip_to_boundaries()
{
    QATempDir tmp("bb07_skip_edges");
    for (int i = 0; i < 3; ++i)
    {
        const fs::path p = tmp.path / frame_filename(i);
        write_png8(p, 8, 8, static_cast<std::uint8_t>(i));
        write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));
    }

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    // Saltar al índice actual (0) debe ser válido
    CHECK(src.skip_to(0));
    CHECK(src.read(ms(0)).index == 0);

    // Saltar al último índice exacto (2)
    CHECK(src.skip_to(2));
    CHECK(src.read(ms(0)).index == 2);

    // Ya estamos en EndOfSource
    CHECK(src.read(ms(0)).status == ReadStatus::EndOfSource);

    // Intentar volver atrás o saltar tras el final
    CHECK(!src.skip_to(0));
    CHECK(src.read(ms(0)).status == ReadStatus::EndOfSource);

    src.close();
}

// BB-08: Integración de caja negra PacedSource + PngSequenceSource en Realtime
void test_bb08_paced_png_realtime_skip()
{
    QATempDir tmp("bb08_paced_png");
    for (int i = 0; i < 5; ++i)
    {
        const fs::path p = tmp.path / frame_filename(i);
        write_png8(p, 8, 8, static_cast<std::uint8_t>(i * 10));
        write_raw_file(fs::path(p.string() + ".txt"), make_txt(8, 8));
    }

    PngSequenceConfig cfg;
    cfg.directory = tmp.path.string();
    cfg.frame_period = ms(100);

    auto clock = std::make_shared<FakeClock>();
    PacedSource paced(std::make_unique<PngSequenceSource>(cfg), PaceMode::Realtime, 1.0, clock);

    CHECK(paced.open().ok);

    // Fotograma 0 en t = 0
    const ReadResult r0 = paced.read(ms(500));
    CHECK(r0.status == ReadStatus::Ok && r0.index == 0);

    // Adelantamos el reloj 350 ms -> toca el fotograma 3; los fotogramas 1 y 2 deben descartarse
    // usando skip_to (sin decodificarlos, por tanto dropped_decoded == 0)
    clock->advance(ms(350));
    const ReadResult r3 = paced.read(ms(500));
    CHECK(r3.status == ReadStatus::Ok && r3.index == 3);
    CHECK(paced.stats().dropped == 2);
    CHECK(paced.stats().dropped_decoded == 0);

    paced.close();
}

} // namespace

int main()
{
    test_bb01_no_exceptions_on_garbage();
    test_bb02_lifecycle_reopen();
    test_bb03_out_of_order_calls();
    test_bb04_three_tier_time_priority();
    test_bb05_resolution_mismatch_mid_stream();
    test_bb06_all_frames_corrupt();
    test_bb07_skip_to_boundaries();
    test_bb08_paced_png_realtime_skip();

    std::printf("UT_QABlackBox: OK\n");
    return 0;
}