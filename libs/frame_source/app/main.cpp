// C++ INCLUDES
#include <cstdio>
#include <filesystem>

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

using namespace frame_source;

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

    std::printf("%s (%d fallos)\n", failures == 0 ? "OK" : "REVISAR", failures);
    return failures == 0 ? 0 : 1;
}