#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "common/frame.h"
#include "degoras/astrometry/horizontal_solver.hpp"
#include "detection/star_detector.h"
#include "wcs/wcs.h"

namespace degoras::astrometry {

struct PlateSolverConfig {
    std::string database_dir;           ///< Carpeta con ficheros ASTAP (d80_*.1476)
    std::string database = "d80";       ///< Prefijo del catálogo ASTAP
    std::string index_file;             ///< Caché opcional del índice quad para blind solves
    std::vector<double> index_tiers = {4, 8, 16, 32, 60, 125, 250};
};

struct PlateSolveRequest {
    std::optional<CatalogStar> hint_position; ///< Pista inicial J2000 (obligatoria salvo allow_blind = true)
    double search_radius_deg = 5.0;           ///< Radio de búsqueda alrededor de hint_position (acotado por defecto)
    bool allow_blind = false;                 ///< Debe activarse explícitamente para resolver a ciegas
    double fov_height_deg = 0.0;              ///< Altura vertical del sensor en grados (RASA: 2.25). Obligatorio > 0
    int bin = 3;                              ///< Binning software previo a detección
    int max_stars = 200;                      ///< Número máximo de estrellas enviadas al solver
    double crop = 1.0;                        ///< Fracción central del fotograma a usar (0, 1]
    bool fit_sip = true;                      ///< Ajustar distorsión polinómica SIP
};

struct PlateSolveMetrics {
    std::size_t candidates = 0;
    std::size_t stars_used = 0;
    double noise = 0.0;
    double bin_ms = 0.0;
    double background_ms = 0.0;
    double detect_ms = 0.0;
    double solve_ms = 0.0;
    double refine_ms = 0.0;
    double total_ms = 0.0;
};

struct PlateSolveOutcome {
    AstroStatus status = AstroStatus::InternalError;
    dpot::wcs::Wcs wcs{};
    std::vector<dpot::detection::DetectedStar> used_stars;
    PlateSolveMetrics metrics{};
    std::string message;
};

struct SkyPointOutcome {
    AstroStatus status = AstroStatus::InternalError;
    CatalogStar sky{};
    const char* message = "";
};

struct PixelPointOutcome {
    AstroStatus status = AstroStatus::InternalError;
    double x_px = 0.0; ///< Píxel X (0-based, izquierda a derecha)
    double y_px = 0.0; ///< Píxel Y (0-based, arriba a abajo)
    const char* message = "";
};

/// Wrapper noexcept sobre dpot::solve::Solver y dpot::wcs, integrado con HorizontalSolver.
/// Nota: No es thread-safe por instancia; abrir una instancia por hilo si se paraleliza.
class PlateSolver {
public:
    /// Abre la base de datos estelar y, si está configurado, el índice quad en memoria.
    [[nodiscard]] static AstroStatus open(
        const PlateSolverConfig& config,
        std::unique_ptr<PlateSolver>& out,
        std::string* error_message = nullptr) noexcept;

    /// Crea una instancia sin base de datos estelar (útil para tests o solo transformaciones WCS).
    [[nodiscard]] static std::unique_ptr<PlateSolver> createWithoutCatalog() noexcept;

    ~PlateSolver();
    PlateSolver(const PlateSolver&) = delete;
    PlateSolver& operator=(const PlateSolver&) = delete;

    /// Resuelve astrométricamente un fotograma (modo hinted por defecto; blind solo si allow_blind = true).
    /// Si falla, conserva el último WCS válido (si lo había) y lo marca como antiguo (isWcsStale() == true).
    [[nodiscard]] PlateSolveOutcome solve(
        const dpot::common::Frame& frame,
        const PlateSolveRequest& request) noexcept;

    /// Permite cargar manualmente una solución WCS externa (útil para reprocesado o tests).
    void setWcs(const dpot::wcs::Wcs& wcs) noexcept;
    void clearWcs() noexcept;

    [[nodiscard]] bool hasValidWcs() const noexcept;
    [[nodiscard]] bool isWcsStale() const noexcept;
    [[nodiscard]] const dpot::wcs::Wcs& currentWcs() const noexcept;

    /// Escala de placa en arcsec/píxel de la solución WCS activa (0.0 si no hay WCS válido).
    [[nodiscard]] double arcsecPerPixel() const noexcept;

    /// Tamaño en GiB del índice quad cargado en memoria (0.0 si no se usa índice).
    [[nodiscard]] double indexGigabytes() const noexcept;

    /// Transforma coordenadas de píxel (0-based, y hacia abajo) a cielo J2000 usando el WCS activo.
    [[nodiscard]] SkyPointOutcome pixelToSky(double x_px, double y_px) const noexcept;

    /// Proyecta una estrella/coordenada J2000 a píxeles del sensor usando el WCS activo + SIP inverso.
    [[nodiscard]] PixelPointOutcome skyToPixel(const CatalogStar& sky) const noexcept;

    /// Encadena pixelToSky -> horizontal_solver.catalogToHorizontal para obtener Az/El observados.
    [[nodiscard]] HorizontalOutcome pixelToHorizontal(
        double x_px,
        double y_px,
        const HorizontalSolver& horizontal_solver) const noexcept;

private:
    struct Impl;
    explicit PlateSolver(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace degoras::astrometry