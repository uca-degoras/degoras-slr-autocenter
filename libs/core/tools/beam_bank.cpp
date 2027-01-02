// Volcado por fotograma del BeamDetector sobre una carpeta de PNG. Misma salida que exportar_python.py.
#include <chrono>
#include <cstdio>
#include <string>

#include "degoras/core/beam_detector.hpp"
#include "frame_source/frame_source.hpp"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: beam_bank <carpeta> <ASI585MC|ASI2600MM> [salida.csv]\n");
        return 2;
    }

    frame_source::PngSequenceConfig cfg;
    cfg.directory = argv[1];
    cfg.camera_id = argv[2];
    // Si la carpeta no tiene .txt de ASICap, hay que rellenar manual_series y manual_acquisition.
    // Revisa los nombres exactos en frame_source.hpp.

    frame_source::PngSequenceSource fuente(cfg);
    const auto apertura = fuente.open();
    if (!apertura.ok) {
        std::fprintf(stderr, "open: %s\n", apertura.message.c_str());
        return 1;
    }

    std::FILE* out = (argc >= 4) ? std::fopen(argv[3], "w") : stdout;
    if (!out) return 1;
    std::fprintf(out, "indice,visto,x,y\n");

    degoras::core::beam::BeamDetector detector;
    for (;;) {
        const auto r = fuente.read(std::chrono::milliseconds(0));
        if (r.status == frame_source::ReadStatus::EndOfSource) break;
        if (r.status != frame_source::ReadStatus::Ok || !r.frame) {
            std::fprintf(out, "%llu,error,,\n", static_cast<unsigned long long>(r.index));
            continue;
        }
        const auto res = detector.detect(*r.frame);
        if (res) {
            std::fprintf(out, "%llu,1,%.6f,%.6f\n", static_cast<unsigned long long>(r.index),
                         res->tip_x_px, res->tip_y_px);
        } else {
            std::fprintf(out, "%llu,0,,\n", static_cast<unsigned long long>(r.index));
        }
    }
    if (out != stdout) std::fclose(out);
    return 0;
}