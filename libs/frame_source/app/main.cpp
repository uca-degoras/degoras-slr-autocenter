// C++ INCLUDES
#include <cstdio>
#include <filesystem>
#include <fstream>
#include "io/png_io.h"

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

using namespace frame_source;

// Reloj de prueba: solo avanza cuando el test lo pide, así que no hay esperas reales.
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

static int failures = 0;

#define EXPECT(cond)                                                              \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::printf("FALLA linea %d: %s\n", __LINE__, #cond);                 \
            ++failures;                                                           \
        }                                                                         \
    } while (false)

int main()
{
    // ---- Paso 2: valores por defecto de Frame ----
    Frame f;
    EXPECT(f.index == 0);
    EXPECT(f.bits_per_sample == 8);
    EXPECT(f.white_level == 255);
    EXPECT(f.pixel_format == PixelFormat::Mono);
    EXPECT(f.time.quality == TimeQuality::Unknown);
    EXPECT(!f.time.utc.has_value());
    EXPECT(f.series == nullptr);
    EXPECT(f.view().empty());

    // ---- Paso 3: escalas ----
    f.image.bitDepth = 8;
    EXPECT(to_scaled(f, 255) == 65535);
    EXPECT(to_raw(f, 65535) == 255);
    f.image.bitDepth = 16;
    EXPECT(to_scaled(f, 255) == 255);
    EXPECT(to_raw(f, 65535) == 65535);

    // ---- Paso 4: fase Bayer con las cuatro paridades ----
    EXPECT(bayer_format_at(PixelFormat::BayerRGGB, 0, 0) == PixelFormat::BayerRGGB);
    EXPECT(bayer_format_at(PixelFormat::BayerRGGB, 1, 0) == PixelFormat::BayerGRBG);
    EXPECT(bayer_format_at(PixelFormat::BayerRGGB, 0, 1) == PixelFormat::BayerGBRG);
    EXPECT(bayer_format_at(PixelFormat::BayerRGGB, 1, 1) == PixelFormat::BayerBGGR);
    EXPECT(bayer_format_at(PixelFormat::Mono, 1, 1) == PixelFormat::Mono);

    // ---- Paso 5: parser (ruta relativa a S:\workspace\libs\frame_source) ----
    const AsicapParseResult avi = parse_asicap_txt("C:/Users/javio/Documents/DATOS_PINF/CopiaParcialDisco/Celestron/CapObj/BEACONC/2026-10-28Z/2026-10-28-1820_2-CapObj.AVI.txt");
    std::printf("error: '%s'\n", avi.error.c_str());
    for (const auto& w : avi.warnings)
        std::printf("aviso: %s\n", w.c_str());
    EXPECT(avi.ok);
    EXPECT(avi.series.camera_id == "ASI2600MM");
    EXPECT(avi.series.width == 6248);
    EXPECT(avi.series.height == 4176);
    EXPECT(avi.series.acquisition_flip == FlipMode::Horizontal);
    EXPECT(avi.series.sensor_pattern == PixelFormat::Mono);
    EXPECT(avi.series.output_format.has_value() && *avi.series.output_format == "AVI");
    EXPECT(avi.acquisition.exposure_s > 0.0);
    EXPECT(avi.acquisition.gain > 0.0);
    EXPECT(avi.error.empty());

    const AsicapParseResult noexist = parse_asicap_txt("no_existe.txt");
    EXPECT(!noexist.ok);
    EXPECT(!noexist.error.empty());

    // ---- Paso 5: casos negativos (§8.10) ----
     
    auto write_tmp = [](const std::string& name, const std::string& content) {
        const auto p = std::filesystem::temp_directory_path() / name;
        std::ofstream out(p);
        out << content;
        return p.string();
    };
    auto has_warning = [](const AsicapParseResult& r, const std::string& part) {
        for (const auto& w : r.warnings)
            if (w.find(part) != std::string::npos) return true;
        return false;
    };

    const std::string base =
        "[ZWO ASI2600MM Pro]\n"
        "Exposure = 100ms\n"
        "Gain = 517\n"
        "Bin = 1\n"
        "Capture Area Size = 6248 * 4176\n"
        "Flip = Horizon\n"
        "Colour Format = RAW8\n"
        "Debayer Type = NONE\n"
        "StartX = 0\n"
        "StartY = 0\n"
        "Timestamp Frames = OFF\n";

    // Sin Gain: debe fallar y nombrar la clave
    {
        const std::string no_gain =
            "[ZWO ASI2600MM Pro]\nExposure = 100ms\nBin = 1\nCapture Area Size = 6248 * 4176\n"
            "Flip = Horizon\nColour Format = RAW8\nStartX = 0\nStartY = 0\n";
        const auto r = parse_asicap_txt(write_tmp("sin_gain.txt", no_gain));
        EXPECT(!r.ok);
        EXPECT(r.error.find("Gain") != std::string::npos);
    }

    // Timestamp Frames = ON: no es error, pero debe avisar
    {
        const std::string ts_on = base;   // cambiamos la línea en la copia:
        std::string on = ts_on;
        on.replace(on.find("Timestamp Frames = OFF"), 22, "Timestamp Frames = ON");
        const auto r = parse_asicap_txt(write_tmp("timestamp_on.txt", on));
        EXPECT(r.ok);
        EXPECT(has_warning(r, "Timestamp Frames"));
    }

    // Debayer RGGB con Raw Format = OFF: debe avisar
    {
        std::string d = base;
        d.replace(d.find("Debayer Type = NONE"), 19, "Debayer Type = RGGB\nRaw Format = OFF");
        const auto r = parse_asicap_txt(write_tmp("debayer_off.txt", d));
        EXPECT(r.ok);
        EXPECT(has_warning(r, "Raw Format = OFF"));
    }

    // ---- Paso 6: validación de geometría ----

    // Casos buenos: no deben dar ningún aviso
    EXPECT(check_geometry("ASI2600MM", 6248, 4176, 0, 0).empty());        // sensor completo, cámara correcta
    EXPECT(check_geometry("ASI585MC", 3840, 2160, 0, 0).empty());         // sensor completo de la otra cámara
    EXPECT(check_geometry("ASI585MC", 1920, 1080, 100, 50).empty());      // recorte que cabe
    EXPECT(check_geometry("ASI585MC", 1920, 1080, 1920, 1080).empty());   // recorte pegado al borde: 3840 y 2160 exactos
    EXPECT(check_geometry("ASI2600MM", 1000, 1000, 5248, 3176).empty());  // recorte en la esquina inferior derecha exacta
    EXPECT(check_geometry("ID_DESCONOCIDO", 1920, 1080, 0, 0).empty());   // id fuera de la tabla: no se avisa (§3)

    // Casos malos: deben dar aviso
    EXPECT(!check_geometry("ASI585MC", 6248, 4176, 0, 0).empty());        // cámara incorrecta para sensor completo
    EXPECT(!check_geometry("ASI2600MM", 6248, 4176, 1, 0).empty());       // sensor completo con StartX distinto de 0
    EXPECT(!check_geometry("ASI2600MM", 6248, 4176, 0, 1).empty());       // sensor completo con StartY distinto de 0
    EXPECT(!check_geometry("ASI585MC", 1920, 1080, 2000, 0).empty());     // 2000 + 1920 > 3840: se sale por la derecha
    EXPECT(!check_geometry("ASI585MC", 1920, 1080, 0, 1100).empty());     // 1100 + 1080 > 2160: se sale por abajo
    EXPECT(!check_geometry("ASI585MC", 1920, 1080, 1921, 0).empty());     // un píxel de más que el borde
    EXPECT(!check_geometry("ASI585MC", 0, 1080, 0, 0).empty());           // ancho cero
    EXPECT(!check_geometry("ASI585MC", 1920, 1080, -1, 0).empty());       // origen negativo

    // ---- Paso 7: horas ----

    // Convierte un instante a milisegundos desde 1970, para comparar sin problemas de precisión
    auto ms_of = [](TimePoint t) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count();
    };
    auto unc_ms = [](Nanos n) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(n).count();
    };

    // parse_iso_utc: anclas conocidas
    auto e0 = parse_iso_utc("1970-01-01T00:00:00.000Z");
    EXPECT(e0 && ms_of(*e0) == 0);
    auto e1 = parse_iso_utc("1970-01-02T00:00:01.5Z");                 // 86401,5 s
    EXPECT(e1 && ms_of(*e1) == 86401500);
    auto f1 = parse_iso_utc("2026-10-28T19:16:31.5Z");
    auto f2 = parse_iso_utc("2026-10-28T19:16:31.500Z");                // misma hora, distinta cantidad de cifras
    EXPECT(f1 && f2 && ms_of(*f1) == ms_of(*f2));

    // parse_iso_utc: formatos y fechas inválidas deben devolver nullopt
    EXPECT(!parse_iso_utc("2026-02-30T00:00:00Z"));                    // no existe el 30 de febrero
    EXPECT(!parse_iso_utc("2026-13-01T00:00:00Z"));                    // mes 13
    EXPECT(!parse_iso_utc("2026-10-28 19:16:31Z"));                    // separador incorrecto
    EXPECT(!parse_iso_utc("2026-10-28T19:16:31.237"));                 // sin Z
    EXPECT(!parse_iso_utc("2026-10-28T19:16:3a.237Z"));                // carácter no numérico

    // AVI del ejemplo: 226 fotogramas, 19:16:31,237 -> 19:17:35,494
    const TimePoint avi_start = *parse_iso_utc("2026-10-28T19:16:31.237Z");
    const TimePoint avi_end   = *parse_iso_utc("2026-10-28T19:17:35.494Z");

    FrameTime a0   = time_from_avi(avi_start, avi_end, 226, 0);
    FrameTime a225 = time_from_avi(avi_start, avi_end, 226, 225);
    EXPECT(a0.utc && ms_of(*a0.utc) == ms_of(avi_start));                 // fotograma 0 en el inicio
    EXPECT(a225.utc && std::abs(ms_of(*a225.utc) - ms_of(avi_end)) <= 1); // último en el fin (±1 ms por redondeo de ns)
    EXPECT(unc_ms(a0.uncertainty) == 285);                                 // periodo ~0,2856 s
    EXPECT(a0.quality == TimeQuality::Estimated && a0.basis == TimeBasis::SeriesStartEnd);

    FrameTime a1 = time_from_avi(avi_start, avi_end, 1, 0);                // caso de un solo fotograma
    EXPECT(a1.utc && ms_of(*a1.utc) == ms_of(avi_start));
    FrameTime a_none = time_from_avi(avi_start, avi_end, 0, 0);
    EXPECT(a_none.quality == TimeQuality::Unknown && !a_none.utc.has_value());

    // CSV: escritura a las 12:00:00,000 -> exposición a las 11:59:59,350, ±0,45 s
    const TimePoint written = *parse_iso_utc("2026-10-28T12:00:00.000Z");
    FrameTime c = time_from_frames_csv(written);
    EXPECT(c.utc && ms_of(*c.utc) == ms_of(written) - 650);
    EXPECT(unc_ms(c.uncertainty) == 450);
    EXPECT(c.quality == TimeQuality::Estimated && c.basis == TimeBasis::FramesCsv);

    // Carpeta de sesión 2026-10-28_19_24_41Z, periodo 0,285 s
    const TimePoint session = *parse_iso_utc("2026-10-28T19:24:41.000Z");
    const Nanos period_285 = std::chrono::milliseconds(285);
    FrameTime s0  = time_from_session(session, period_285, 0);
    FrameTime s10 = time_from_session(session, period_285, 10);
    EXPECT(s0.utc && ms_of(*s0.utc) - ms_of(session) == 500);             // 19:24:41,5
    EXPECT(s10.utc && ms_of(*s10.utc) - ms_of(session) == 3350);          // 19:24:44,35
    EXPECT(unc_ms(s0.uncertainty) == 500);
    EXPECT(s0.basis == TimeBasis::SessionFolder);

    // Nombre "…-1924_4-…": t0 = 19:24:24 (HHMM + 4 × 6 s). Fotograma 0 en 19:24:27 ± 3 s.
    const TimePoint t0_1924 = *parse_iso_utc("2026-10-28T19:24:24.000Z");
    FrameTime n0  = time_from_filename(t0_1924, period_285, 0);
    FrameTime n10 = time_from_filename(t0_1924, period_285, 10);
    EXPECT(n0.utc && ms_of(*n0.utc) - ms_of(t0_1924) == 3000);            // 19:24:27
    EXPECT(n10.utc && ms_of(*n10.utc) - ms_of(t0_1924) == 5850);
    EXPECT(unc_ms(n0.uncertainty) == 3000);
    EXPECT(n0.basis == TimeBasis::FileName);

    // Nombre "…-1916_5-…": t0 = 19:16:30. El intervalo [19:16:30, 19:16:36] debe contener
    // el StartCapture real (19:16:31,237), que es lo que comprueba la regla de §8.4.
    const TimePoint t0_1916 = *parse_iso_utc("2026-10-28T19:16:30.000Z");
    FrameTime n_1916 = time_from_filename(t0_1916, period_285, 0);
    EXPECT(n_1916.utc &&
       std::abs(ms_of(*n_1916.utc) - ms_of(avi_start)) <= unc_ms(n_1916.uncertainty));


    // ---- Paso 8: interfaz ----
    {
        // Valores por defecto de los resultados
        OpenResult open_default;
        EXPECT(!open_default.ok);
        EXPECT(open_default.message.empty());
        EXPECT(open_default.warnings.empty());

        ReadResult read_default;
        EXPECT(read_default.status == ReadStatus::Fatal);
        EXPECT(read_default.frame == nullptr);
        EXPECT(read_default.index == 0);

        SourceStats stats_default;
        EXPECT(stats_default.delivered == 0);
        EXPECT(stats_default.corrupt == 0);
        EXPECT(stats_default.dropped == 0);
        EXPECT(stats_default.dropped_decoded == 0);

        // Capacidad opcional
        std::vector<std::shared_ptr<const Frame>> no_frames;
        MemoryFrameSource mem8(no_frames);
        EXPECT(mem8.skipper() == nullptr);
        EXPECT(!mem8.is_live());

        PngSequenceSource png(PngSequenceConfig{"tests/data/png"});
        EXPECT(png.skipper() != nullptr);
        EXPECT(!png.is_live());

        FrameSource* as_base = &png;
        EXPECT(dynamic_cast<SkippableFrameSource*>(as_base) == png.skipper());

        // read() sin open() previo: Fatal
        EXPECT(mem8.read(std::chrono::milliseconds(0)).status == ReadStatus::Fatal);
    }

    // ---- Paso 9: MemoryFrameSource ----

    // Fotograma sintético: índice conocido y un píxel con ese mismo valor
    auto make_frame = [](std::uint64_t index) {
        auto f = std::make_shared<Frame>();
        f->index = index;
        f->image.width = 2;
        f->image.height = 2;
        f->image.bitDepth = 16;
        f->image.px.assign(4, static_cast<std::uint16_t>(index));
        return f;
    };

    // Lista vacía: open() debe fallar
    {
        MemoryFrameSource empty({});
        EXPECT(!empty.open().ok);
        EXPECT(empty.series_info() == nullptr);
    }

    // Lista de tres fotogramas
    std::vector<std::shared_ptr<const Frame>> frames = {make_frame(0), make_frame(1), make_frame(2)};
    MemoryFrameSource mem(frames);

    // Antes de open(): Fatal, y sin metadatos
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::Fatal);
    EXPECT(mem.series_info() == nullptr);

    EXPECT(mem.open().ok);

    // Los tres fotogramas, en orden, con el mismo puntero que se dio en la lista
    for (std::uint64_t i = 0; i < 3; ++i)
    {
        ReadResult r = mem.read(std::chrono::milliseconds(0));
        EXPECT(r.status == ReadStatus::Ok);
        EXPECT(r.index == i);
        EXPECT(r.frame == frames[i]);
    }

    // Final de la serie, definitivo e idempotente
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::EndOfSource);
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::EndOfSource);
    EXPECT(mem.stats().delivered == 3);
    EXPECT(mem.stats().corrupt == 0);

    // close() y open() vuelven al primer fotograma
    mem.close();
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::Fatal);
    EXPECT(mem.open().ok);
    EXPECT(mem.read(std::chrono::milliseconds(0)).index == 0);
    EXPECT(mem.stats().delivered == 1);   // open() reinicia los contadores

    // request_stop(): EndOfSource hasta un nuevo open()
    mem.request_stop();
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::EndOfSource);
    EXPECT(mem.open().ok);                // open() borra la parada
    EXPECT(mem.read(std::chrono::milliseconds(0)).status == ReadStatus::Ok);

    // Puntero nulo en medio: Corrupt con su posición, y la lectura continúa
    {
        std::vector<std::shared_ptr<const Frame>> with_hole = {make_frame(0), nullptr, make_frame(2)};
        MemoryFrameSource holed(with_hole);
        EXPECT(holed.open().ok);
        EXPECT(holed.read(std::chrono::milliseconds(0)).status == ReadStatus::Ok);

        ReadResult bad = holed.read(std::chrono::milliseconds(0));
        EXPECT(bad.status == ReadStatus::Corrupt);
        EXPECT(bad.index == 1);

        ReadResult last = holed.read(std::chrono::milliseconds(0));
        EXPECT(last.status == ReadStatus::Ok);
        EXPECT(last.index == 2);
        EXPECT(holed.stats().corrupt == 1);
        EXPECT(holed.stats().delivered == 2);
    }

    // Metadatos: con la fuente abierta, series_info() devuelve la serie del primer fotograma
    {
        auto series = std::make_shared<SeriesInfo>();
        series->camera_id = "ASI2600MM";
        auto f0 = make_frame(0);
        const_cast<Frame&>(*f0).series = series;   // solo en el test: el Frame se construye aquí y se comparte
        MemoryFrameSource with_series({f0});
        EXPECT(with_series.open().ok);
        EXPECT(with_series.series_info() == series);
    }

    // ---- Paso 10: PacedSource con reloj de prueba ----
    {
        // Serie de n fotogramas con el periodo indicado (nullopt = sin periodo)
        auto make_seq = [](std::uint64_t n, std::optional<Nanos> period) {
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
        };
        const auto ms = [](std::int64_t v) { return std::chrono::milliseconds(v); };

        // Fast: entrega todo, sin esperar y sin descartar
        {
            auto clock = std::make_shared<FakeClock>();
            PacedSource fast(std::make_unique<MemoryFrameSource>(make_seq(5, std::nullopt)),
                            PaceMode::Fast, 1.0, clock);
            EXPECT(fast.open().ok);
            const auto start = clock->now();
            for (std::uint64_t i = 0; i < 5; ++i)
            {
                ReadResult r = fast.read(ms(0));
                EXPECT(r.status == ReadStatus::Ok && r.index == i);
            }
            EXPECT(fast.read(ms(0)).status == ReadStatus::EndOfSource);
            EXPECT(clock->now() == start);          // no ha esperado
            EXPECT(fast.stats().dropped == 0);
        }

        // Realtime sin frame_period: open() falla y lo dice
        {
            PacedSource nope(std::make_unique<MemoryFrameSource>(make_seq(3, std::nullopt)),
                            PaceMode::Realtime, 1.0, std::make_shared<FakeClock>());
            const OpenResult o = nope.open();
            EXPECT(!o.ok);
            EXPECT(o.message.find("frame_period") != std::string::npos);
        }

        // Antes de open(): Fatal
        {
            PacedSource rt(std::make_unique<MemoryFrameSource>(make_seq(3, ms(100))),
                        PaceMode::Realtime, 1.0, std::make_shared<FakeClock>());
            EXPECT(rt.read(ms(0)).status == ReadStatus::Fatal);
        }

        // Realtime: ritmo normal, descarte y espera
        {
            auto clock = std::make_shared<FakeClock>();
            PacedSource rt(std::make_unique<MemoryFrameSource>(make_seq(5, ms(100))),
                        PaceMode::Realtime, 1.0, clock);
            EXPECT(rt.open().ok);
            const auto start = clock->now();

            // t = 0: el primer fotograma se entrega de inmediato
            ReadResult a = rt.read(ms(1000));
            EXPECT(a.status == ReadStatus::Ok && a.index == 0);

            // El siguiente toca a los 100 ms: el reloj avanza hasta allí
            ReadResult b = rt.read(ms(1000));
            EXPECT(b.status == ReadStatus::Ok && b.index == 1);
            EXPECT(clock->now() - start == ms(100));

            // El reloj salta a 450 ms: el que toca es el 4. Se descartan el 2 y el 3.
            clock->advance(ms(350));
            ReadResult c = rt.read(ms(1000));
            EXPECT(c.status == ReadStatus::Ok && c.index == 4);
            EXPECT(rt.stats().dropped == 2);
            EXPECT(rt.stats().dropped_decoded == 2);   // MemoryFrameSource no sabe saltar

            // El siguiente toca a los 500 ms: se espera hasta allí y ya no quedan fotogramas
            ReadResult d = rt.read(ms(1000));
            EXPECT(d.status == ReadStatus::EndOfSource);
            EXPECT(clock->now() - start == ms(500));
        }

        // Timeout: el fotograma no llega dentro del plazo y no se espera
        {
            auto clock = std::make_shared<FakeClock>();
            PacedSource rt(std::make_unique<MemoryFrameSource>(make_seq(10, ms(100))),
                        PaceMode::Realtime, 1.0, clock);
            EXPECT(rt.open().ok);
            const auto start = clock->now();
            EXPECT(rt.read(ms(50)).status == ReadStatus::Ok);     // índice 0
            EXPECT(rt.read(ms(50)).status == ReadStatus::Timeout); // índice 1 llega a 100 ms, espera 100 > 50
            EXPECT(clock->now() == start);                         // no ha esperado
            ReadResult ok = rt.read(ms(1000));
            EXPECT(ok.status == ReadStatus::Ok && ok.index == 1);
        }

        // Velocidad x2: el fotograma 1 toca a los 50 ms
        {
            auto clock = std::make_shared<FakeClock>();
            PacedSource rt2(std::make_unique<MemoryFrameSource>(make_seq(4, ms(100))),
                            PaceMode::Realtime, 2.0, clock);
            EXPECT(rt2.open().ok);
            const auto start = clock->now();
            EXPECT(rt2.read(ms(1000)).index == 0);
            clock->advance(ms(50));
            ReadResult second = rt2.read(ms(0));                  // no debe necesitar esperar
            EXPECT(second.status == ReadStatus::Ok && second.index == 1);
            EXPECT(clock->now() - start == ms(50));
        }

        // request_stop: EndOfSource hasta un nuevo open()
        {
            auto clock = std::make_shared<FakeClock>();
            PacedSource rt(std::make_unique<MemoryFrameSource>(make_seq(3, ms(100))),
                        PaceMode::Realtime, 1.0, clock);
            EXPECT(rt.open().ok);
            rt.request_stop();
            EXPECT(rt.read(ms(1000)).status == ReadStatus::EndOfSource);
            EXPECT(rt.open().ok);
            EXPECT(rt.read(ms(1000)).status == ReadStatus::Ok);
        }
    }

    // ---- Paso 11: PngSequenceSource ----
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "frame_source_png_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);

        auto make_png = [](const fs::path& p, std::uint8_t value) {
            dpot::common::Frame f;
            f.width = 8;
            f.height = 8;
            f.bitDepth = 8;
            f.px.assign(64, static_cast<std::uint16_t>(257 * value));
            return dpot::io::saveFrame8(p.string(), f);
        };
        auto write_text = [](const fs::path& p, const std::string& s) {
            std::ofstream out(p);
            out << s;
        };

        // .txt sin cabecera de modelo: la cámara se fija en la configuración
        const std::string txt_body =
            "Exposure = 100ms\nGain = 517\nBin = 1\nCapture Area Size = 8 * 8\n"
            "Flip = None\nColour Format = RAW8\nStartX = 0\nStartY = 0\n";

        // t0 = 19:24:24 (HHMM 1924 + d = 4 × 6 s)
        const std::string stem = "2026-10-28-1924_4-CapObj_";

        // Números 0005, 0006, 0007 y 0009 buenos; 0008 ausente (hueco)
        for (int n : {5, 6, 7, 9})
        {
            char num[16];
            std::snprintf(num, sizeof num, "%04d", n);
            const fs::path png = dir / (stem + num + ".PNG");
            EXPECT(make_png(png, static_cast<std::uint8_t>(n)));
            write_text(fs::path(png.string() + ".txt"), txt_body);
        }
        // 0010: fichero corrupto (no es un PNG)
        write_text(dir / (stem + "0010.PNG"), "esto no es un png");
        // Ruido en la carpeta: uno ignorado en silencio y otro que debe avisar
        write_text(dir / "basura.avi", "x");
        write_text(dir / "foto.PNG", "x");

        PngSequenceConfig cfg;
        cfg.directory = dir.string();
        cfg.camera_id = "ASI2600MM";
        cfg.frame_period = std::chrono::milliseconds(285);

        // open(): correcto, con el aviso de foto.PNG
        PngSequenceSource seq(cfg);
        const OpenResult o = seq.open();
        EXPECT(o.ok);
        bool foto_warned = false;
        for (const auto& w : o.warnings)
            if (w.find("foto.PNG") != std::string::npos) foto_warned = true;
        EXPECT(foto_warned);
        EXPECT(seq.series_info() != nullptr && seq.series_info()->camera_id == "ASI2600MM");
        EXPECT(seq.series_info() != nullptr && seq.series_info()->is_live == false);

        const auto ms0 = std::chrono::milliseconds(0);

        // Lectura completa: 0 ok, 1 ok, 2 ok, 3 hueco, 4 ok (0009), 5 corrupto (0010), fin
        ReadResult r0 = seq.read(ms0);
        EXPECT(r0.status == ReadStatus::Ok && r0.index == 0);
        EXPECT(seq.read(ms0).index == 1);
        EXPECT(seq.read(ms0).index == 2);
        ReadResult gap = seq.read(ms0);
        EXPECT(gap.status == ReadStatus::Corrupt && gap.index == 3);
        ReadResult nine = seq.read(ms0);
        EXPECT(nine.status == ReadStatus::Ok && nine.index == 4);
        ReadResult bad = seq.read(ms0);
        EXPECT(bad.status == ReadStatus::Corrupt && bad.index == 5);
        EXPECT(seq.read(ms0).status == ReadStatus::EndOfSource);
        EXPECT(seq.read(ms0).status == ReadStatus::EndOfSource);
        EXPECT(seq.stats().delivered == 4);
        EXPECT(seq.stats().corrupt == 2);

        // Metadatos y horas (regla del nombre): t0 + 3 s en el fotograma 0
        const TimePoint t0 = *parse_iso_utc("2026-10-28T19:24:24Z");
        PngSequenceSource seq2(cfg);
        EXPECT(seq2.open().ok);
        ReadResult f0 = seq2.read(ms0);
        EXPECT(f0.frame != nullptr);
        EXPECT(f0.frame->image.width == 8 && f0.frame->image.height == 8);
        EXPECT(f0.frame->pixel_format == PixelFormat::Mono);
        EXPECT(f0.frame->bits_per_sample == 8);
        EXPECT(f0.frame->white_level == 255);
        EXPECT(f0.frame->acquisition.exposure_s > 0.0);
        EXPECT(f0.frame->time.quality == TimeQuality::Estimated);
        EXPECT(f0.frame->time.basis == TimeBasis::FileName);
        EXPECT(f0.frame->time.utc &&
            std::chrono::duration_cast<std::chrono::milliseconds>(*f0.frame->time.utc - t0).count() == 3000);
        EXPECT(f0.frame->time.since_series_start &&
            f0.frame->time.since_series_start->count() == 0);

        // Fotograma 2 (número 0007): tiempo desde el primero = 2 × 285 ms
        seq2.read(ms0);
        ReadResult f2 = seq2.read(ms0);
        EXPECT(f2.frame != nullptr && f2.index == 2);
        EXPECT(f2.frame->time.since_series_start &&
            std::chrono::duration_cast<std::chrono::milliseconds>(*f2.frame->time.since_series_start).count() == 570);

        // skip_to: solo hacia delante; el hueco y el corrupto saltados no se decodifican
        PngSequenceSource seq3(cfg);
        EXPECT(seq3.open().ok);
        EXPECT(seq3.skip_to(2));
        EXPECT(seq3.read(ms0).index == 2);
        EXPECT(!seq3.skip_to(1));                        // hacia atrás: no
        EXPECT(seq3.skip_to(4));
        EXPECT(seq3.read(ms0).index == 4);
        EXPECT(seq3.skip_to(6));                         // salta el 5 (corrupto) sin abrirlo
        EXPECT(seq3.read(ms0).status == ReadStatus::EndOfSource);
        EXPECT(seq3.stats().corrupt == 0);

        // Carpeta sin PNG: open() falla
        const fs::path empty_dir = dir / "vacia";
        fs::create_directories(empty_dir);
        PngSequenceConfig empty_cfg;
        empty_cfg.directory = empty_dir.string();
        empty_cfg.camera_id = "ASI2600MM";
        EXPECT(!PngSequenceSource(empty_cfg).open().ok);

        // Cabecera IHDR: válida para 8x8, inválida para otro tamaño y para basura
        {
            std::ifstream in(dir / (stem + "0005.PNG"), std::ios::binary);
            std::vector<std::uint8_t> head(33);
            in.read(reinterpret_cast<char*>(head.data()), 33);
            EXPECT(validate_png_header(head.data(), head.size(), 8, 8).empty());
            EXPECT(!validate_png_header(head.data(), head.size(), 16, 16).empty());
        }
        EXPECT(!validate_png_header(nullptr, 0, 0, 0).empty());

        fs::remove_all(dir, ec);
    }

    std::printf("%s (%d fallos)\n", failures == 0 ? "OK" : "REVISAR", failures);
    return failures == 0 ? 0 : 1;
}