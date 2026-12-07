// C++ INCLUDES
#include <cstdio>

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

    std::printf("%s (%d fallos)\n", failures == 0 ? "OK" : "REVISAR", failures);
    return failures == 0 ? 0 : 1;
}