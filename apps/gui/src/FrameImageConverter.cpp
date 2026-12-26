#include "FrameImageConverter.h"

// C++ INCLUDES
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace degoras::gui
{

QImage frameToQImage(const frame_source::Frame* frame, bool autoStretch, int maxDisplayWidth) noexcept
{
    try {
        if (!frame) {
            return {};
        }

        const auto& img = frame->image;
        if (img.width <= 0 || img.height <= 0) {
            return {};
        }

        const auto expectedSize =
            static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height);
        if (img.px.size() < expectedSize) {
            return {};
        }

        int step = 1;
        if (maxDisplayWidth > 0 && img.width > maxDisplayWidth) {
            step = (img.width + maxDisplayWidth - 1) / maxDisplayWidth;
        }

        const int outW = (img.width + step - 1) / step;
        const int outH = (img.height + step - 1) / step;

        QImage out(outW, outH, QImage::Format_Grayscale8);
        if (out.isNull()) {
            return {};
        }

        // Para submuestreo (`step > 1`), usar el máximo de cada bloque `step x step` preserva
        // estrellas puntuales de 2-3 px en sensores de gran formato (6248x4176).
        auto sampleBlockMax = [&img, step](int ox, int oy) -> std::uint16_t {
            const int y0 = oy * step;
            const int y1 = std::min(y0 + step, img.height);
            const int x0 = ox * step;
            const int x1 = std::min(x0 + step, img.width);
            std::uint16_t best = 0;
            for (int y = y0; y < y1; ++y) {
                const std::uint16_t* row = img.row(y);
                for (int x = x0; x < x1; ++x) {
                    if (row[x] > best) {
                        best = row[x];
                    }
                }
            }
            return best;
        };

        if (!autoStretch) {
            for (int oy = 0; oy < outH; ++oy) {
                uchar* dstRow = out.scanLine(oy);
                if (step == 1) {
                    const std::uint16_t* srcRow = img.row(oy);
                    for (int x = 0; x < outW; ++x) {
                        dstRow[x] = static_cast<uchar>(srcRow[x] >> 8);
                    }
                } else {
                    for (int ox = 0; ox < outW; ++ox) {
                        dstRow[ox] = static_cast<uchar>(sampleBlockMax(ox, oy) >> 8);
                    }
                }
            }
            return out;
        }

        std::uint16_t minVal = 65535;
        std::uint16_t maxVal = 0;

        if (step > 1) {
            // Cachea los máximos por bloque una sola vez para no recorrer los 26 MP dos veces.
            std::vector<std::uint16_t> blockMax(
                static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH));
            for (int oy = 0; oy < outH; ++oy) {
                const auto rowOffset = static_cast<std::size_t>(oy) * static_cast<std::size_t>(outW);
                for (int ox = 0; ox < outW; ++ox) {
                    const std::uint16_t v = sampleBlockMax(ox, oy);
                    blockMax[rowOffset + static_cast<std::size_t>(ox)] = v;
                    if (v < minVal) minVal = v;
                    if (v > maxVal) maxVal = v;
                }
            }

            const std::uint32_t range =
                static_cast<std::uint32_t>(maxVal) - static_cast<std::uint32_t>(minVal);
            if (range == 0) {
                const uchar fillVal = static_cast<uchar>(minVal >> 8);
                for (int oy = 0; oy < outH; ++oy) {
                    std::memset(out.scanLine(oy), fillVal, static_cast<std::size_t>(outW));
                }
                return out;
            }

            for (int oy = 0; oy < outH; ++oy) {
                const auto rowOffset = static_cast<std::size_t>(oy) * static_cast<std::size_t>(outW);
                uchar* dstRow = out.scanLine(oy);
                for (int ox = 0; ox < outW; ++ox) {
                    const std::uint16_t v = blockMax[rowOffset + static_cast<std::size_t>(ox)];
                    const std::uint32_t norm =
                        ((static_cast<std::uint32_t>(v - minVal)) * 255u) / range;
                    dstRow[ox] = static_cast<uchar>(std::min<std::uint32_t>(norm, 255u));
                }
            }
            return out;
        }

        for (int y = 0; y < outH; ++y) {
            const std::uint16_t* srcRow = img.row(y);
            for (int x = 0; x < outW; ++x) {
                const std::uint16_t v = srcRow[x];
                if (v < minVal) minVal = v;
                if (v > maxVal) maxVal = v;
            }
        }

        const std::uint32_t range =
            static_cast<std::uint32_t>(maxVal) - static_cast<std::uint32_t>(minVal);
        if (range == 0) {
            const uchar fillVal = static_cast<uchar>(minVal >> 8);
            for (int y = 0; y < outH; ++y) {
                std::memset(out.scanLine(y), fillVal, static_cast<std::size_t>(outW));
            }
            return out;
        }

        for (int y = 0; y < outH; ++y) {
            const std::uint16_t* srcRow = img.row(y);
            uchar* dstRow = out.scanLine(y);
            for (int x = 0; x < outW; ++x) {
                const std::uint32_t norm =
                    ((static_cast<std::uint32_t>(srcRow[x] - minVal)) * 255u) / range;
                dstRow[x] = static_cast<uchar>(std::min<std::uint32_t>(norm, 255u));
            }
        }

        return out;
    } catch (...) {
        return {};
    }
}

} // namespace degoras::gui
