// Ejecutable de tests complementario a UT_Blocking.cpp:
// valida orden NNNN, huecos, duplicados, vista sin copia, validación IHDR,
// herencia de .PNG.txt, skip_to, prioridades temporales y MemoryFrameSource.

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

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

std::string make_asicap_txt(int w, int h, double gain, double exp_ms, const std::string& flip = "Horizon") {
    return "[ZWO ASI2600MM Pro]\n"
           "Exposure = " + std::to_string(exp_ms) + "ms\n"
           "Gain = " + std::to_string(gain) + "\n"
           "Bin = 1\n"
           "Capture Area Size = " + std::to_string(w) + " * " + std::to_string(h) + "\n"
           "Colour Format = RAW8\n"
           "StartX = 0\n"
           "StartY = 0\n"
           "Flip = " + flip + "\n"
           "Debayer Type = NONE\n"
           "Temperature = -0.5 C\n"
           "Brightness = 1\n";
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
    assert(ok);
}

void test_order_gaps_duplicates_and_no_copy_view() {
    TempDir tmp("order_gaps");
    const int W = 32, H = 24;

    // Serie empezando en NNNN = 0005, con hueco en 0006 y duplicado en 0007
    const fs::path p5 = tmp.path / "2026-10-28-1924_4-CapObj_0005.PNG";
    const fs::path p7a = tmp.path / "2026-10-28-1924_4-CapObj_0007.PNG";
    const fs::path p7b = tmp.path / "2026-10-28-1924_5-CapObj_0007.PNG";

    write_synthetic_png8(p5, W, H, 10);
    write_text_file(fs::path(p5).concat(".txt"), make_asicap_txt(W, H, 472, 100.0));

    write_synthetic_png8(p7a, W, H, 30);
    write_text_file(fs::path(p7a).concat(".txt"), make_asicap_txt(W, H, 498, 100.0));

    write_synthetic_png8(p7b, W, H, 99);

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    cfg.frame_period = 285ms;

    PngSequenceSource src(cfg);

    // read() antes de open() -> Fatal sin lanzar
    const auto pre = src.read(10ms);
    assert(pre.status == ReadStatus::Fatal);

    const auto open_res = src.open();
    assert(open_res.ok);
    assert(!open_res.warnings.empty()); // Aviso por duplicado 0007

    // Fotograma 0005 -> index 0
    const auto r0 = src.read(10ms);
    assert(r0.status == ReadStatus::Ok);
    assert(r0.index == 0);
    assert(r0.frame != nullptr);
    assert(r0.frame->acquisition.gain == 472.0);
    assert(r0.frame->bits_per_sample == 8);
    assert(r0.frame->white_level == 255);

    // Vista cv::Mat sin copia sobre image.px
    const cv::Mat mat = r0.frame->view();
    assert(mat.type() == CV_16UC1);
    assert(mat.rows == H && mat.cols == W);
    assert(reinterpret_cast<const void*>(mat.data) ==
           reinterpret_cast<const void*>(r0.frame->image.px.data()));
    assert(mat.at<std::uint16_t>(0, 0) == static_cast<std::uint16_t>(10u * 257u));
    assert(to_raw(*r0.frame, mat.at<std::uint16_t>(0, 0)) == 10u);

    // Fotograma 0006 (hueco) -> index 1, Corrupt
    const auto r1 = src.read(10ms);
    assert(r1.status == ReadStatus::Corrupt);
    assert(r1.index == 1);
    assert(r1.frame == nullptr);

    // Fotograma 0007 -> index 2, Ok
    const auto r2 = src.read(10ms);
    assert(r2.status == ReadStatus::Ok);
    assert(r2.index == 2);
    assert(r2.frame->acquisition.gain == 498.0);

    // Fin de fuente idempotente
    assert(src.read(10ms).status == ReadStatus::EndOfSource);
    assert(src.read(10ms).status == ReadStatus::EndOfSource);
}

void test_ihdr_validation_and_txt_inheritance() {
    TempDir tmp("ihdr_inherit");
    const int W = 16, H = 16;

    // 0000: sin .txt (debe heredar gain = 519 de 0001)
    const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
    write_synthetic_png8(p0, W, H, 5);

    // 0001: con .txt (gain = 519)
    const fs::path p1 = tmp.path / "2026-10-28-1924_4-CapObj_0001.PNG";
    write_synthetic_png8(p1, W, H, 15);
    write_text_file(fs::path(p1).concat(".txt"), make_asicap_txt(W, H, 519, 100.0));

    // 0002: PNG corrupto/truncado
    const fs::path p2 = tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG";
    write_text_file(p2, "NOT_A_VALID_PNG_FILE");

    // 0003: PNG con dimensiones distintas en IHDR (8x8 en vez de 16x16)
    const fs::path p3 = tmp.path / "2026-10-28-1924_4-CapObj_0003.PNG";
    write_synthetic_png8(p3, 8, 8, 20);

    // 0004: PNG válido sin .txt (debe heredar gain = 519 de 0001)
    const fs::path p4 = tmp.path / "2026-10-28-1924_4-CapObj_0004.PNG";
    write_synthetic_png8(p4, W, H, 25);

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    PngSequenceSource src(cfg);
    assert(src.open().ok);

    const auto r0 = src.read(10ms);
    assert(r0.status == ReadStatus::Ok && r0.frame->acquisition.gain == 519.0);
    assert(!r0.warnings.empty()); // Aviso por ausencia de .txt propio

    const auto r1 = src.read(10ms);
    assert(r1.status == ReadStatus::Ok && r1.frame->acquisition.gain == 519.0);
    assert(r1.warnings.empty());

    const auto r2 = src.read(10ms);
    assert(r2.status == ReadStatus::Corrupt && r2.index == 2);

    const auto r3 = src.read(10ms);
    assert(r3.status == ReadStatus::Corrupt && r3.index == 3);

    const auto r4 = src.read(10ms);
    assert(r4.status == ReadStatus::Ok && r4.frame->acquisition.gain == 519.0);
    assert(!r4.warnings.empty()); // Aviso por herencia del anterior
}

void test_skip_to_without_decoding_corrupt() {
    TempDir tmp("skip_to");
    const int W = 16, H = 16;

    const fs::path p0 = tmp.path / "2026-10-28-1924_4-CapObj_0000.PNG";
    write_synthetic_png8(p0, W, H, 1);
    write_text_file(fs::path(p0).concat(".txt"), make_asicap_txt(W, H, 500, 100.0));

    // Fotograma 1 deliberadamente corrupto que vamos a saltar
    const fs::path p1 = tmp.path / "2026-10-28-1924_4-CapObj_0001.PNG";
    write_text_file(p1, "CORRUPTED_BYTES");

    const fs::path p2 = tmp.path / "2026-10-28-1924_4-CapObj_0002.PNG";
    write_synthetic_png8(p2, W, H, 2);

    PngSequenceConfig cfg{};
    cfg.directory = tmp.path.string();
    cfg.camera_id = "ASI2600MM";
    PngSequenceSource src(cfg);
    assert(src.open().ok);

    // Salto directo al índice 2: no toca ni decodifica el índice 1
    assert(src.skip_to(2));
    assert(!src.skip_to(1)); // Hacia atrás devuelve false

    const auto r2 = src.read(10ms);
    assert(r2.status == ReadStatus::Ok);
    assert(r2.index == 2);
    assert(src.stats().corrupt == 0);
}

void test_time_priorities() {
    TempDir tmp("time_prio");
    const int W = 8, H = 8;

    // Carpeta de sesión: 2026-10-28_19_24_41Z
    const fs::path session_dir = tmp.path / "images" / "2026-10-28_19_24_41Z";
    const fs::path p0 = session_dir / "2026-10-28-1924_4-CapObj_0000.PNG";
    const fs::path p1 = session_dir / "2026-10-28-1924_4-CapObj_0001.PNG";
    write_synthetic_png8(p0, W, H, 1);
    write_synthetic_png8(p1, W, H, 2);
    write_text_file(fs::path(p0).concat(".txt"), make_asicap_txt(W, H, 500, 100.0));

    // CSV solo con entrada para p0 (p1 deberá caer a SessionFolder con aviso)
    write_text_file(
        tmp.path / "images" / "frame_times.csv",
        "path,utc\n2026-10-28_19_24_41Z/2026-10-28-1924_4-CapObj_0000.PNG,2026-10-28T19:24:42.000Z\n");

    PngSequenceConfig cfg{};
    cfg.directory = session_dir.string();
    cfg.camera_id = "ASI2600MM";
    cfg.frame_period = 285ms;

    PngSequenceSource src(cfg);
    assert(src.open().ok);

    const auto r0 = src.read(10ms);
    assert(r0.status == ReadStatus::Ok);
    assert(r0.frame->time.basis == TimeBasis::FramesCsv);
    assert(r0.frame->time.quality == TimeQuality::Estimated);
    assert(r0.frame->time.uncertainty == 450ms);

    const auto r1 = src.read(10ms);
    assert(r1.status == ReadStatus::Ok);
    assert(r1.frame->time.basis == TimeBasis::SessionFolder);
    assert(r1.frame->time.uncertainty == 500ms);
    assert(!r1.warnings.empty()); // Aviso por fila ausente en frame_times.csv
}

void test_memory_source_and_bayer_shift() {
    assert(bayer_format_at(PixelFormat::BayerRGGB, 0, 0) == PixelFormat::BayerRGGB);
    assert(bayer_format_at(PixelFormat::BayerRGGB, 1, 0) == PixelFormat::BayerGRBG);
    assert(bayer_format_at(PixelFormat::BayerRGGB, 0, 1) == PixelFormat::BayerGBRG);
    assert(bayer_format_at(PixelFormat::BayerRGGB, 1, 1) == PixelFormat::BayerBGGR);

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
    assert(mem.open().ok);
    assert(mem.read(1ms).status == ReadStatus::Ok);
    const auto corrupt_res = mem.read(1ms);
    assert(corrupt_res.status == ReadStatus::Corrupt && corrupt_res.index == 1);
    assert(mem.read(1ms).status == ReadStatus::EndOfSource);
}

} // namespace

int main() {
    test_order_gaps_duplicates_and_no_copy_view();
    test_ihdr_validation_and_txt_inheritance();
    test_skip_to_without_decoding_corrupt();
    test_time_priorities();
    test_memory_source_and_bayer_shift();
    std::cout << "UT_FrameSource: todas las pruebas superadas.\n";
    return 0;
}