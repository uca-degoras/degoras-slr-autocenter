// Ejecutable de tests complementario a UT_Blocking.cpp:
// valida orden NNNN, huecos, duplicados, vista sin copia, validación IHDR,
// herencia y tolerancia de .PNG.txt, bits/white_level (RAW8/RAW16), skip_to,
// request_stop, FrameCount, prioridades temporales y MemoryFrameSource.

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "check.h"
#include "frame_source/frame_source.hpp"
#include "io/png_io.h"

namespace fs = std::filesystem;
using namespace frame_source;
using namespace std::chrono_literals;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) {
        path = fs::temp_directory_path() / ("degoras_ut_fs_" + name);
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_text_file(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << content;
}

std::string make_asicap_txt(int w, int h, double gain, double exp_ms,
                            const std::string& colour_format = "RAW8",
                            const std::string& flip = "Horizon",
                            std::optional<std::uint64_t> frame_count = std::nullopt) {
    std::ostringstream oss;
    oss << "[ZWO ASI2600MM Pro]\n"
        << "Exposure = " << exp_ms << "ms\n"
        << "Gain = " << gain << "\n"
        << "Bin = 1\n"
        << "Capture Area Size = " << w << " * " << h << "\n"
        << "Colour Format = " << colour_format << "\n"
        << "StartX = 0\n"
        << "StartY = 0\n"
        << "Flip = " << flip << "\n"
        << "Debayer Type = NONE\n"
        << "Temperature = -0.5 C\n"
        << "Brightness = 1\n";
    if (frame_count) {
        oss << "FrameCount = " << *frame_count << "\n";
    }
    return oss.str();
}

void write_synthetic_png8(const fs::path& p, int w, int h, std::uint8_t base_val) {
    fs::create_directories(p.parent_path());
    dpot::common::Frame f{};
    f.width = w;
    f.height = h;
    f.bitDepth = 8;
    f.px.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto v = static_cast<std::uint8_t>((base_val + x + y) & 0xFFu);
            f.row(y)[x] = static_cast<std::uint16_t>(v) * 257u;
        }
    }
    const bool ok = dpot::io::saveFrame8(p.string(), f);
    CHECK(ok);
}

void write_synthetic_png16(const fs::path& p, int w, int h, std::uint16_t base_val) {
    fs::create_directories(p.parent_path());

    auto append_be32 = [](std::vector<std::uint8_t>& buf, std::uint32_t v) {
        buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    };

    auto crc32 = [](const std::uint8_t* data, std::size_t len) -> std::uint32_t {
        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < len; ++i) {
            crc ^= data[i];
            for (int k = 0; k < 8; ++k) {
                crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
            }
        }
        return ~crc;
    };

    auto append_chunk = [&](std::vector<std::uint8_t>& out, const char type[4],
                            const std::vector<std::uint8_t>& payload) {
        append_be32(out, static_cast<std::uint32_t>(payload.size()));
        const std::size_t type_pos = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), payload.begin(), payload.end());
        const std::uint32_t c = crc32(out.data() + type_pos, 4 + payload.size());
        append_be32(out, c);
    };

    // Datos crudos de imagen: 1 byte de filtro (0) por fila + w * 2 bytes big-endian
    std::vector<std::uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(h) * (1 + static_cast<std::size_t>(w) * 2));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0); // filtro None
        for (int x = 0; x < w; ++x) {
            const auto val = static_cast<std::uint16_t>(base_val + x + y);
            raw.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFFu));
            raw.push_back(static_cast<std::uint8_t>(val & 0xFFu));
        }
    }

    // Flujo zlib con bloque deflate almacenado (sin compresión, BFINAL=1, BTYPE=00)
    const auto len = static_cast<std::uint16_t>(raw.size());
    const auto nlen = static_cast<std::uint16_t>(~len);
    std::vector<std::uint8_t> zlib_stream = {
        0x78, 0x01,
        0x01,
        static_cast<std::uint8_t>(len & 0xFFu),
        static_cast<std::uint8_t>((len >> 8) & 0xFFu),
        static_cast<std::uint8_t>(nlen & 0xFFu),
        static_cast<std::uint8_t>((nlen >> 8) & 0xFFu)
    };
    zlib_stream.insert(zlib_stream.end(), raw.begin(), raw.end());

    // Adler-32 de raw
    std::uint32_t s1 = 1, s2 = 0;
    for (std::uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    append_be32(zlib_stream, (s2 << 16) | s1);

    // Ensamblar PNG completo
    std::vector<std::uint8_t> png = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

    std::vector<std::uint8_t> ihdr;
    append_be32(ihdr, static_cast<std::uint32_t>(w));
    append_be32(ihdr, static_cast<std::uint32_t>(h));
    ihdr.push_back(16); // bit depth = 16
    ihdr.push_back(0);  // color type = 0 (grayscale)
    ihdr.push_back(0);  // compression
    ihdr.push_back(0);  // filter
    ihdr.push_back(0);  // interlace
    append_chunk(png, "IHDR", ihdr);
    append_chunk(png, "IDAT", zlib_stream);
    append_chunk(png, "IEND", {});

    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(png.data()),
              static_cast<std::streamsize>(png.size()));
    CHECK(out.good());
}

void test_order_gaps_duplicates_and_no_copy_view() {
    TempDir tmp("order_gaps");
    const int W = 32, H = 24;

    // Serie empezando en NNNN = 0005, con hueco en 0006 y duplicado en 0007
    const fs::path p5 = tmp.path / "2026-10-28-1924_4-CapObj_0005.PNG";
    const fs::path p7a = tmp.path / "2026-10-28-1924_4-CapObj_0007.PNG";
    const fs::path p7b = tmp.path / "2026-10-28-1924_5-CapObj_0007.PNG";

    write_synthetic_png8(p5, W, H, 10);
    write_text_file(p5.string() + ".txt", make_asicap_txt(W, H, 472, 100.0, "RAW8"));

    write_synthetic_png8(p7a, W, H, 30);
    write_text_file(p7a.string() + ".txt", make_asicap_txt(W, H, 498, 100.0, "RAW8"));

    write_synthetic_png8(p7b, W, H, 99);

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    cfg.frame_period = 285ms;

    PngSequenceSource src(cfg);

    // read() antes de open() -> Fatal sin lanzar
    const auto pre = src.read(10ms);
    CHECK(pre.status == ReadStatus::Fatal);

    const auto open_res = src.open();
    CHECK(open_res.ok);
    CHECK(!open_res.warnings.empty()); // Aviso por duplicado 0007

    // Fotograma 0005 -> index 0
    const auto r0 = src.read(10ms);
    CHECK(r0.status == ReadStatus::Ok);
    CHECK(r0.index == 0);
    CHECK(r0.frame != nullptr);
    CHECK(r0.frame->acquisition.gain == 472.0);
    CHECK(r0.frame->bits_per_sample == 8);
    CHECK(r0.frame->white_level == 255);

    // Vista cv::Mat sin copia sobre image.px
    const cv::Mat mat = r0.frame->view();
    CHECK(mat.type() == CV_16UC1);
    CHECK(mat.rows == H && mat.cols == W);
    CHECK(reinterpret_cast<const void*>(mat.data) ==
          reinterpret_cast<const void*>(r0.frame->image.px.data()));
    CHECK(mat.at<std::uint16_t>(0, 0) == static_cast<std::uint16_t>(10u * 257u));
    CHECK(to_raw(*r0.frame, mat.at<std::uint16_t>(0, 0)) == 10u);

    // Fotograma 0006 (hueco) -> index 1, Corrupt
    const auto r1 = src.read(10ms);
    CHECK(r1.status == ReadStatus::Corrupt);
    CHECK(r1.index == 1);
    CHECK(r1.frame == nullptr);

    // Fotograma 0007 -> index 2, Ok
    const auto r2 = src.read(10ms);
    CHECK(r2.status == ReadStatus::Ok);
    CHECK(r2.index == 2);
    CHECK(r2.frame->acquisition.gain == 498.0);

    // Fin de fuente idempotente (read() tras EndOfSource)
    CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
    CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
}

void test_raw16_bits_and_white_level() {
    TempDir tmp("raw16_bits");
    const int W = 16, H = 16;

    const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
    write_synthetic_png16(p0, W, H, 1000);
    write_text_file(p0.string() + ".txt", make_asicap_txt(W, H, 300, 50.0, "RAW16"));

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";

    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    const auto r0 = src.read(10ms);
    CHECK(r0.status == ReadStatus::Ok);
    CHECK(r0.frame != nullptr);
    CHECK(r0.frame->bits_per_sample == 16);
    CHECK(r0.frame->white_level == 65535u);
}

void test_ihdr_validation_and_txt_inheritance() {
    TempDir tmp("ihdr_inherit");
    const int W = 16, H = 16;

    // 0000: sin .txt (debe heredar gain = 519 de 0001)
    const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
    write_synthetic_png8(p0, W, H, 5);

    // 0001: con .txt válido (gain = 519)
    const fs::path p1 = tmp.path / "2026-10-28-1924_4-CapObj_0001.PNG";
    write_synthetic_png8(p1, W, H, 15);
    write_text_file(p1.string() + ".txt", make_asicap_txt(W, H, 519, 100.0));

    // 0002: PNG corrupto/truncado
    const fs::path p2 = tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG";
    write_text_file(p2, "NOT_A_VALID_PNG_FILE");

    // 0003: PNG con dimensiones distintas en IHDR (8x8 en vez de 16x16)
    const fs::path p3 = tmp.path / "2026-10-28-1924_4-CapObj_0003.PNG";
    write_synthetic_png8(p3, 8, 8, 20);

    // 0004: PNG válido sin .txt (debe heredar gain = 519 de 0001)
    const fs::path p4 = tmp.path / "2026-10-28-1924_4-CapObj_0004.PNG";
    write_synthetic_png8(p4, W, H, 25);

    // 0005: PNG válido con .txt ilegible/corrupto -> Ok con warning y hereda gain = 519
    const fs::path p5 = tmp.path / "2026-10-28-1924_4-CapObj_0005.PNG";
    write_synthetic_png8(p5, W, H, 35);
    write_text_file(p5.string() + ".txt", "TEXTO_CORRUPTO_SIN_CABECERA_NI_CLAVES");

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    const auto r0 = src.read(10ms);
    CHECK(r0.status == ReadStatus::Ok && r0.frame->acquisition.gain == 519.0);
    CHECK(!r0.warnings.empty()); // Aviso por ausencia de .txt propio

    const auto r1 = src.read(10ms);
    CHECK(r1.status == ReadStatus::Ok && r1.frame->acquisition.gain == 519.0);
    CHECK(r1.warnings.empty());

    const auto r2 = src.read(10ms);
    CHECK(r2.status == ReadStatus::Corrupt && r2.index == 2);

    const auto r3 = src.read(10ms);
    CHECK(r3.status == ReadStatus::Corrupt && r3.index == 3);

    const auto r4 = src.read(10ms);
    CHECK(r4.status == ReadStatus::Ok && r4.frame->acquisition.gain == 519.0);
    CHECK(!r4.warnings.empty()); // Aviso por herencia del anterior

    const auto r5 = src.read(10ms);
    CHECK(r5.status == ReadStatus::Ok);
    CHECK(r5.frame != nullptr && r5.frame->acquisition.gain == 519.0);
    CHECK(!r5.warnings.empty()); // Aviso por fallo leyendo .txt del fotograma
}

void test_skip_to_and_beyond_end() {
    TempDir tmp("skip_to");
    const int W = 16, H = 16;

    const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
    write_synthetic_png8(p0, W, H, 1);
    write_text_file(p0.string() + ".txt", make_asicap_txt(W, H, 500, 100.0));

    // Fotograma 1 deliberadamente corrupto que vamos a saltar
    const fs::path p1 = tmp.path / "2026-10-28-1924_4-CapObj_0001.PNG";
    write_text_file(p1, "CORRUPTED_BYTES");

    const fs::path p2 = tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG";
    write_synthetic_png8(p2, W, H, 2);

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    // Salto directo al índice 2: no toca ni decodifica el índice 1
    CHECK(src.skip_to(2));
    CHECK(!src.skip_to(1)); // Hacia atrás devuelve false

    const auto r2 = src.read(10ms);
    CHECK(r2.status == ReadStatus::Ok);
    CHECK(r2.index == 2);
    CHECK(src.stats().corrupt == 0);

    // Saltar más allá del final (p. ej. índice 99) -> true y siguiente read() da EndOfSource
    CHECK(src.skip_to(99));
    CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
    CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
}

void test_request_stop_and_read_after_end() {
    TempDir tmp("req_stop");
    const int W = 16, H = 16;

    for (int i = 0; i < 3; ++i) {
        const fs::path p = tmp.path / ("2026-10-28-1924_4-CapObj_000" + std::to_string(i) + ".PNG");
        write_synthetic_png8(p, W, H, static_cast<std::uint8_t>(10 + i));
        if (i == 0) {
            write_text_file(p.string() + ".txt", make_asicap_txt(W, H, 450, 80.0));
        }
    }

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";

    PngSequenceSource src(cfg);
    CHECK(src.open().ok);

    const auto r0 = src.read(10ms);
    CHECK(r0.status == ReadStatus::Ok);
    CHECK(r0.index == 0);

    // Detener antes de agotar la carpeta
    src.request_stop();
    const auto r_stopped = src.read(10ms);
    CHECK(r_stopped.status == ReadStatus::EndOfSource);

    // Lecturas repetidas tras EndOfSource siguen devolviendo EndOfSource
    CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
    CHECK(src.stats().delivered == 1);
}

void test_mismatched_frame_count_and_no_txt_open() {
    // 1) FrameCount en .txt (10) distinto al total de fotogramas reales (2) -> open() Ok con warning
    {
        TempDir tmp("frame_count_diff");
        const int W = 16, H = 16;

        const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
        const fs::path p1 = tmp.path / "2026-10-28-1924_4-CapObj_0001.PNG";
        write_synthetic_png8(p0, W, H, 1);
        write_synthetic_png8(p1, W, H, 2);
        write_text_file(p0.string() + ".txt",
                        make_asicap_txt(W, H, 400, 50.0, "RAW8", "Horizon", 10));

        PngSequenceConfig cfg{};
        cfg.directory = tmp.path.string();
        cfg.camera_id = "ASI2600MM";

        PngSequenceSource src(cfg);
        const auto res = src.open();
        CHECK(res.ok);
        CHECK(!res.warnings.empty());
    }

    // 2) open() sin ningún .txt ni manual_series -> falla limpiamente
    {
        TempDir tmp("no_txt");
        const int W = 16, H = 16;

        const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
        write_synthetic_png8(p0, W, H, 1);

        PngSequenceConfig cfg{};
        cfg.directory = tmp.path.string();
        cfg.camera_id = "ASI2600MM";

        PngSequenceSource src(cfg);
        const auto res = src.open();
        CHECK(!res.ok);
    }
    // 3) Serie cuyo único fichero .PNG tiene contenido no-PNG -> open() Ok y read() da Corrupt (§5, §7)
    {
        TempDir tmp("single_non_png");
        const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
        write_text_file(p0, "ESTO_NO_ES_UN_PNG");
        write_text_file(p0.string() + ".txt", make_asicap_txt(16, 16, 400, 50.0));

        PngSequenceConfig cfg{};
        cfg.directory = tmp.path.string();
        cfg.camera_id = "ASI2600MM";

        PngSequenceSource src(cfg);
        CHECK(src.open().ok);

        const auto r0 = src.read(10ms);
        CHECK(r0.status == ReadStatus::Corrupt);
        CHECK(r0.index == 0);
        CHECK(src.read(10ms).status == ReadStatus::EndOfSource);
    }
}

void test_time_priorities() {
    const int W = 8, H = 8;

    // 1) FramesCsv (1er escalón) y SessionFolder (2º escalón)
    {
        TempDir tmp("time_prio_csv_session");
        const fs::path session_dir = tmp.path / "images" / "2026-10-28_19_24_41Z";
        const fs::path p0 = session_dir / "2026-10-28-1924_4-CapObj_0000.PNG";
        const fs::path p1 = session_dir / "2026-10-28-1924_4-CapObj_0001.PNG";
        write_synthetic_png8(p0, W, H, 1);
        write_synthetic_png8(p1, W, H, 2);
        write_text_file(p0.string() + ".txt", make_asicap_txt(W, H, 500, 100.0));

        // CSV solo con entrada para p0 (p1 deberá caer a SessionFolder con aviso)
        write_text_file(
            tmp.path / "images" / "frame_times.csv",
            "path,utc\n2026-10-28_19_24_41Z/2026-10-28-1924_4-CapObj_0000.PNG,2026-10-28T19:24:42.000Z\n");

        PngSequenceConfig cfg{};
        cfg.directory = session_dir.string();
        cfg.camera_id = "ASI2600MM";
        cfg.frame_period = 285ms;

        PngSequenceSource src(cfg);
        CHECK(src.open().ok);

        const auto r0 = src.read(10ms);
        CHECK(r0.status == ReadStatus::Ok);
        CHECK(r0.frame->time.basis == TimeBasis::FramesCsv);
        CHECK(r0.frame->time.quality == TimeQuality::Estimated);
        CHECK(r0.frame->time.uncertainty == 450ms);

        const auto r1 = src.read(10ms);
        CHECK(r1.status == ReadStatus::Ok);
        CHECK(r1.frame->time.basis == TimeBasis::SessionFolder);
        CHECK(r1.frame->time.uncertainty == 500ms);
        CHECK(!r1.warnings.empty()); // Aviso por fila ausente en frame_times.csv
    }

    // 2) FileName (3er escalón, sin CSV ni carpeta con fecha) y Unknown (sin décima)
    {
        TempDir tmp("time_prio_filename");
        const fs::path plain_dir = tmp.path / "captura_sin_fecha";
        const fs::path p0 = plain_dir / "2026-10-28-1924_4-CapObj_0000.PNG";
        const fs::path p1 = plain_dir / "2026-10-28-1924-CapObj_0001.PNG"; // sin décima _d-
        write_synthetic_png8(p0, W, H, 1);
        write_synthetic_png8(p1, W, H, 2);
        write_text_file(p0.string() + ".txt", make_asicap_txt(W, H, 500, 100.0));

        PngSequenceConfig cfg{};
        cfg.directory = plain_dir.string();
        cfg.camera_id = "ASI2600MM";
        cfg.frame_period = 285ms;

        PngSequenceSource src(cfg);
        CHECK(src.open().ok);

        // 0000 tiene AAAA-MM-DD-HHMM_4-... -> debe usar TimeBasis::FileName
        const auto r0 = src.read(10ms);
        CHECK(r0.status == ReadStatus::Ok);
        CHECK(r0.frame->time.basis == TimeBasis::FileName);
        CHECK(r0.frame->time.quality == TimeQuality::Estimated);
        CHECK(r0.frame->time.uncertainty >= 3000ms);

        // 0001 no tiene décima _d- -> §2.3 exige TimeBasis::Unknown (sin fallback al minuto)
        const auto r1 = src.read(10ms);
        CHECK(r1.status == ReadStatus::Ok);
        CHECK(r1.frame->time.basis == TimeBasis::None);
        CHECK(r1.frame->time.quality == TimeQuality::Unknown);
    }
}

void test_no_exceptions_on_malformed_inputs() {
    bool threw = false;
    try {
        // 1) Carpeta inexistente -> open() devuelve ok == false sin lanzar
        {
            PngSequenceConfig cfg{};
            cfg.directory = (fs::temp_directory_path() / "degoras_ut_no_existe_xyz_999").string();
            cfg.camera_id = "ASI2600MM";
            PngSequenceSource src(cfg);
            const auto res = src.open();
            CHECK(!res.ok);
            CHECK(src.read(5ms).status == ReadStatus::Fatal);
        }

        // 2) Nombres con enteros fuera de rango (std::stoi overflow) y .txt malformado
        {
            TempDir tmp("malformed_noexcept");
            const int W = 8, H = 8;

            // Índice NNNN gigantesco (desborda uint64/int si no se protege std::stoull/std::stoi)
            const fs::path p_overflow_idx =
                tmp.path / "2026-10-28-1924_4-CapObj_999999999999999999999999999.PNG";
            // Fecha fuera de rango en nombre tipo ASICAP
            const fs::path p_bad_date =
                tmp.path / "9999999-99-99-9999_9-CapObj_0000.PNG";
            // Nombre totalmente arbitrario sin patrón
            const fs::path p_garbage =
                tmp.path / "archivo_raro_###_sin_numero.PNG";

            write_synthetic_png8(p_overflow_idx, W, H, 1);
            write_synthetic_png8(p_bad_date, W, H, 2);
            write_synthetic_png8(p_garbage, W, H, 3);

            // .txt con números fuera de rango para probar std::stod / std::stoi
            write_text_file(
                p_bad_date.string() + ".txt",
                "[ZWO ASI2600MM Pro]\n"
                "Exposure = 999999999999999999999999999999999999999999999999999ms\n"
                "Gain = 999999999999999999999999999999999999999999999999999\n"
                "Capture Area Size = 8 * 8\n"
                "Colour Format = RAW8\n"
                "FrameCount = 999999999999999999999999999999999999999999999\n");

            PngSequenceConfig cfg{};
            cfg.directory = tmp.path.string();
            cfg.camera_id = "ASI2600MM";
            cfg.frame_period = 285ms;

            PngSequenceSource src(cfg);
            const auto open_res = src.open();
            // No debe lanzar en ningún caso; leemos todo lo que haya indexado
            if (open_res.ok) {
                while (true) {
                    const auto r = src.read(5ms);
                    if (r.status == ReadStatus::EndOfSource || r.status == ReadStatus::Fatal) {
                        break;
                    }
                }
            }
        }
    } catch (...) {
        threw = true;
    }
    CHECK(!threw);
}

void test_memory_source_and_bayer_shift() {
    CHECK(bayer_format_at(PixelFormat::BayerRGGB, 0, 0) == PixelFormat::BayerRGGB);
    CHECK(bayer_format_at(PixelFormat::BayerRGGB, 1, 0) == PixelFormat::BayerGRBG);
    CHECK(bayer_format_at(PixelFormat::BayerRGGB, 0, 1) == PixelFormat::BayerGBRG);
    CHECK(bayer_format_at(PixelFormat::BayerRGGB, 1, 1) == PixelFormat::BayerBGGR);

    auto info = std::make_shared<SeriesInfo>();
    info->camera_id = "ASI585MC";
    info->width = 4;
    info->height = 4;

    auto f0 = std::make_shared<Frame>();
    f0->index = 0;
    f0->series = info;
    f0->image.width = 4;
    f0->image.height = 4;
    f0->image.px.assign(16, 257);

    // En la API del compañero, un nullptr representa un fotograma perdido (Corrupt)
    std::vector<std::shared_ptr<const Frame>> items;
    items.push_back(f0);
    items.push_back(nullptr);

    MemoryFrameSource mem(std::move(items));
    CHECK(mem.open().ok);
    CHECK(mem.read(1ms).status == ReadStatus::Ok);
    const auto corrupt_res = mem.read(1ms);
    CHECK(corrupt_res.status == ReadStatus::Corrupt && corrupt_res.index == 1);
    CHECK(mem.read(1ms).status == ReadStatus::EndOfSource);
}

} // namespace

int main() {
    test_order_gaps_duplicates_and_no_copy_view();
    test_raw16_bits_and_white_level();
    test_ihdr_validation_and_txt_inheritance();
    test_skip_to_and_beyond_end();
    test_request_stop_and_read_after_end();
    test_mismatched_frame_count_and_no_txt_open();
    test_time_priorities();
    test_no_exceptions_on_malformed_inputs();
    test_memory_source_and_bayer_shift();
    std::cout << "UT_PngSequenceSource: todas las pruebas superadas.\n";
    return 0;
}