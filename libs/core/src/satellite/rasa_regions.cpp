/// @file rasa_regions.cpp
/// Etiquetado de regiones conexas por tramos.

// C++ INCLUDES
#include <algorithm>    // std::max, std::min
#include <cstdint>      // std::uint8_t, std::uint64_t
#include <cstring>      // std::memcpy
#include <utility>      // std::move

// PROJECT INCLUDES
#include "satellite/rasa_regions.hpp"

// NAMESPACES
namespace degoras::core::satellite
{

namespace
{

/// Raíz de un tramo. Mientras se etiqueta, `region` es el índice de otro tramo de la misma región.
std::size_t find_root(std::vector<RegionRun>& runs, std::size_t i)
{
    while (runs[i].region != i)
    {
        runs[i].region = runs[runs[i].region].region;
        i = runs[i].region;
    }
    return i;
}

/// Añade los tramos de una fila.
void scan_row(const std::uint8_t* row, int cols, int y, std::vector<RegionRun>& runs)
{
    int x = 0;
    while (x < cols)
    {
        std::uint64_t eight = 1;
        if (x + 8 <= cols) std::memcpy(&eight, row + x, sizeof(eight));
        if (eight == 0)
        {
            x += 8;
            continue;
        }
        if (row[x] == 0)
        {
            ++x;
            continue;
        }
        const int x0 = x;
        while (x < cols && row[x] != 0) ++x;
        runs.push_back({y, x0, x, runs.size()});
    }
}

}   // namespace

Regions find_regions(const cv::Mat& mask, Connectivity connectivity)
{
    Regions out;
    if (mask.empty()) return out;
    CV_Assert(mask.type() == CV_8UC1);
    std::vector<RegionRun>& runs = out.runs;
    const int reach = connectivity == Connectivity::Eight ? 1 : 0;      // las diagonales alargan un píxel el contacto
    std::size_t prev = 0;
    for (int y = 0; y < mask.rows; ++y)
    {
        const std::size_t cur = runs.size();
        scan_row(mask.ptr<std::uint8_t>(y), mask.cols, y, runs);
        std::size_t a = prev;
        std::size_t b = cur;
        while (a < cur && b < runs.size())
        {
            if (runs[a].x0 < runs[b].x1 + reach && runs[b].x0 < runs[a].x1 + reach)
            {
                const std::size_t ra = find_root(runs, a);
                const std::size_t rb = find_root(runs, b);
                runs[std::max(ra, rb)].region = std::min(ra, rb);
            }
            if (runs[a].x1 < runs[b].x1) ++a;
            else ++b;
        }
        prev = cur;
    }

    // La raíz es el tramo más antiguo, así que al llegar a un tramo su región ya está numerada.
    for (std::size_t i = 0; i < runs.size(); ++i)
    {
        RegionRun& r = runs[i];
        if (r.region == i)
        {
            r.region = out.regions.size();
            out.regions.push_back({0, r.x0, r.y, r.x1, r.y + 1});
        }
        else r.region = runs[r.region].region;
        Region& g = out.regions[r.region];
        g.area += r.x1 - r.x0;
        g.x0 = std::min(g.x0, r.x0);
        g.x1 = std::max(g.x1, r.x1);
        g.y1 = r.y + 1;
    }
    return out;
}

}   // namespace degoras::core::satellite
