// C++ INCLUDES
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "check.h"                  // CHECK, requireData (dpot/testing/support)
#include "io/png_io.h"              // dpot::io::saveFrame8: generar PNG sintéticos
#include "frame_source/frame_source.hpp"

using namespace frame_source;
namespace fs = std::filesystem;

namespace
{

std::chrono::milliseconds ms(std::int64_t v) { return std::chrono::milliseconds(v); }

/// Carpeta vacía dentro de la temporal del sistema. Se borra y se vuelve a crear.
fs::path fresh_dir(const std::string& name)
{
    const fs::path p = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}

/// Escribe un fichero de texto creando antes sus carpetas.
void write_text(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << s;
}

/// PNG de 8x8, 8 bits, con todos los píxeles al valor v.
void write_png(const fs::path& p, std::uint8_t v)
{
    fs::create_directories(p.parent_path());
    dpot::common::Frame f;
    f.width = 8;
    f.height = 8;
    f.bitDepth = 8;
    f.px.assign(64, static_cast<std::uint16_t>(257 * v));   // 8 bits x257, como dpot espera
    CHECK(dpot::io::saveFrame8(p.string(), f));
}

/// Nombre de fotograma de la sesión de prueba: NNNN con cuatro cifras.
std::string png_name(int nnnn)
{
    char b[64];
    std::snprintf(b, sizeof b, "2026-10-28-1924_4-CapObj_%04d.PNG", nnnn);
    return b;
}

/// Configuración sin .txt: serie de 8x8 RAW8 con la cámara fijada.
PngSequenceConfig config_for(const fs::path& dir, std::optional<Nanos> period)
{
    PngSequenceConfig cfg;
    cfg.directory = dir.string();
    cfg.camera_id = "ASI2600MM";
    cfg.frame_period = period;
    SeriesInfo s;
    s.width = 8;
    s.height = 8;
    s.colour_format = "RAW8";
    s.acquisition_flip = FlipMode::None;
    s.bin = 1;
    cfg.manual_series = s;
    return cfg;
}

/// Reloj de prueba: solo avanza cuando el test lo pide. No hay esperas reales.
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

/// Serie en memoria de n fotogramas con el periodo indicado.
std::vector<std::shared_ptr<const Frame>> memory_frames(std::uint64_t n, std::optional<Nanos> period)
{
    auto series = std::make_shared<SeriesInfo>();
    series->frame_period = period;

    std::vector<std::shared_ptr<const Frame>> v;
    for (std::uint64_t i = 0; i < n; ++i)
    {
        auto f = std::make_shared<Frame>();
        f->index = i;
        f->series = series;
        v.push_back(f);
    }
    return v;
}

} // namespace

int main()
{
    // ===== BLOQUE 1: el parser lee el .txt real de vídeo =====
    // Si este falla, toda la fuente de ASICap está rota.
    {
        const std::string avi = "tests/data/asicap/asi2600mm_serie_avi.txt";
        CHECK(fs::exists(avi));   // bloqueante: si falta el dato, el test FALLA; no se salta

        const AsicapParseResult r = parse_asicap_txt(avi);
        CHECK(r.ok);
        CHECK(r.series.camera_id == "ASI2600MM");
        CHECK(r.series.width == 6248 && r.series.height == 4176);
        CHECK(r.series.output_format.has_value() && *r.series.output_format == "AVI");
        CHECK(r.acquisition.gain > 0.0);
    }

    // ===== BLOQUE 2: una clave obligatoria ausente se reporta por nombre =====
    {
        const fs::path p = fresh_dir("fs_blk_parser") / "sin_gain.txt";
        write_text(p,
                   "[ZWO ASI2600MM Pro]\nExposure = 100ms\nBin = 1\nCapture Area Size = 8 * 8\n"
                   "Flip = None\nColour Format = RAW8\nStartX = 0\nStartY = 0\n");

        const AsicapParseResult r = parse_asicap_txt(p.string());
        CHECK(!r.ok);
        CHECK(r.error.find("Gain") != std::string::npos);
    }

    // ===== BLOQUE 3: lectura de una secuencia con corrupto, hueco y final =====
    // Ficheros: NNNN 5 bueno, NNNN 6 corrupto, NNNN 7 ausente (hueco), NNNN 8 bueno.
    // Índices esperados: 0 Ok, 1 Corrupt, 2 Corrupt (hueco), 3 Ok, luego EndOfSource fijo.
    {
        const fs::path dir = fresh_dir("fs_blk_seq") / "seq";
        write_png(dir / png_name(5), 50);
        write_text(dir / png_name(6), "esto no es un PNG");
        write_png(dir / png_name(8), 80);

        PngSequenceSource seq(config_for(dir, std::nullopt));
        CHECK(seq.read(ms(0)).status == ReadStatus::Fatal);     // antes de open(): Fatal

        CHECK(seq.open().ok);

        const ReadResult a = seq.read(ms(0));
        CHECK(a.status == ReadStatus::Ok && a.index == 0);

        const ReadResult b = seq.read(ms(0));
        CHECK(b.status == ReadStatus::Corrupt && b.index == 1);

        const ReadResult c = seq.read(ms(0));
        CHECK(c.status == ReadStatus::Corrupt && c.index == 2); // el hueco

        const ReadResult d = seq.read(ms(0));
        CHECK(d.status == ReadStatus::Ok && d.index == 3);

        CHECK(seq.read(ms(0)).status == ReadStatus::EndOfSource);
        CHECK(seq.read(ms(0)).status == ReadStatus::EndOfSource);   // definitivo
    }

    // ===== BLOQUE 4: horas por captureTime =====
    // frame_times.csv en la raíz; el fotograma 33 tiene fila, el 34 no.
    //  - 33: hora de escritura 19:24:52.125 menos 0,65 s -> 19:24:51.475, basis FramesCsv.
    //  - 34: sin fila -> cae a la carpeta de sesión: 19:24:41 + 0,5 s + 1 × 0,285 s = 19:24:41.785.
    //  - Como las bases difieren, since_series_start no se calcula para el 34.
    {
        const fs::path root = fresh_dir("fs_blk_csv");
        write_text(root / "frame_times.csv",
                   "path,utc\n"
                   "MATAR/2026-10-28_19_24_41Z/2026-10-28-1924_4-CapObj_0033.PNG,2026-10-28T19:24:52.125Z\n");

        const fs::path dir = root / "MATAR" / "2026-10-28_19_24_41Z";
        write_png(dir / png_name(33), 10);
        write_png(dir / png_name(34), 20);

        PngSequenceSource seq(config_for(dir, ms(285)));
        CHECK(seq.open().ok);

        const ReadResult f0 = seq.read(ms(0));
        CHECK(f0.status == ReadStatus::Ok);
        CHECK(f0.frame->time.basis == TimeBasis::FramesCsv);
        CHECK(f0.frame->time.quality == TimeQuality::Estimated);
        CHECK(f0.frame->time.utc.has_value());
        CHECK(*f0.frame->time.utc == *parse_iso_utc("2026-10-28T19:24:51.475Z"));
        CHECK(f0.frame->time.uncertainty == ms(450));

        const ReadResult f1 = seq.read(ms(0));
        CHECK(f1.status == ReadStatus::Ok);
        CHECK(f1.frame->time.basis == TimeBasis::SessionFolder);
        CHECK(f1.frame->time.utc.has_value());
        CHECK(*f1.frame->time.utc == *parse_iso_utc("2026-10-28T19:24:41.785Z"));
        CHECK(!f1.frame->time.since_series_start.has_value());

        bool warned = false;
        for (const auto& w : f1.warnings)
            if (w.find("frame_times") != std::string::npos) warned = true;
        CHECK(warned);
    }

    // ===== BLOQUE 5: ritmo =====
    // 5a. Fast: entrega todo sin avanzar el reloj.
    {
        auto clock = std::make_shared<FakeClock>();
        PacedSource fast(std::make_unique<MemoryFrameSource>(memory_frames(5, ms(100))),
                         PaceMode::Fast, 1.0, clock);
        CHECK(fast.open().ok);

        const auto start = clock->now();
        for (std::uint64_t i = 0; i < 5; ++i)
        {
            const ReadResult r = fast.read(ms(0));
            CHECK(r.status == ReadStatus::Ok && r.index == i);
        }
        CHECK(clock->now() == start);
        CHECK(fast.stats().dropped == 0);
    }

    // 5b. Realtime: entrega a su hora y descarta lo atrasado.
    //     Reloj a 0 -> índice 0; a 100 ms -> índice 1; reloj a 450 ms -> toca el 4 y se descartan 2 y 3.
    {
        auto clock = std::make_shared<FakeClock>();
        PacedSource rt(std::make_unique<MemoryFrameSource>(memory_frames(5, ms(100))),
                       PaceMode::Realtime, 1.0, clock);
        CHECK(rt.open().ok);

        const auto start = clock->now();
        const ReadResult a = rt.read(ms(1000));
        CHECK(a.status == ReadStatus::Ok && a.index == 0);

        const ReadResult b = rt.read(ms(1000));
        CHECK(b.status == ReadStatus::Ok && b.index == 1);
        CHECK(clock->now() - start == ms(100));

        clock->advance(ms(350));
        const ReadResult c = rt.read(ms(1000));
        CHECK(c.status == ReadStatus::Ok && c.index == 4);
        CHECK(rt.stats().dropped == 2);

        CHECK(rt.read(ms(1000)).status == ReadStatus::EndOfSource);
    }

    // 5c. Realtime sin frame_period: open() falla (no hay valor por defecto, §4).
    {
        PacedSource nope(std::make_unique<MemoryFrameSource>(memory_frames(3, std::nullopt)),
                         PaceMode::Realtime, 1.0, std::make_shared<FakeClock>());
        CHECK(!nope.open().ok);
    }

    // ===== BLOQUE 6: skip_to salta sin decodificar =====
    // El fichero NNNN 6 está corrupto. Si skip_to lo decodificara, contaría como corrupt.
    {
        const fs::path dir = fresh_dir("fs_blk_skip") / "seq";
        write_png(dir / png_name(5), 1);
        write_text(dir / png_name(6), "corrupto");
        write_png(dir / png_name(7), 3);

        PngSequenceSource seq(config_for(dir, std::nullopt));
        CHECK(seq.open().ok);
        CHECK(seq.skip_to(2));                       // salta índices 0 y 1 (el corrupto)

        const ReadResult r = seq.read(ms(0));
        CHECK(r.status == ReadStatus::Ok && r.index == 2);
        CHECK(seq.stats().corrupt == 0);
        CHECK(!seq.skip_to(1));                      // hacia atrás: no se permite
    }

    // ===== BLOQUE 7: escalas y vista sin copia =====
    {
        Frame f;
        f.image.width = 2;
        f.image.height = 2;
        f.image.bitDepth = 8;
        f.image.px.assign(4, 65535);

        CHECK(to_scaled(f, 255) == 65535);
        CHECK(to_raw(f, 65535) == 255);

        const cv::Mat view = f.view();
        CHECK(view.type() == CV_16UC1);
        CHECK(static_cast<const void*>(view.data) == static_cast<const void*>(f.image.px.data()));
    }

    std::printf("UT_Blocking: OK\n");
    return 0;
}