# Documentación de la librería `libs/astrometry` (`degoras::astrometry`)

**Proyecto:** `degoras-slr-autocenter`  
**Cabecera pública:** `#include "degoras/astrometry/horizontal_solver.hpp"`  
**Objetivo CMake:** `astrometry` (espacio de nombres `degoras::astrometry`)  
**Motor subyacente:** SuperNOVAS v1.8.0 (encapsulado sin exposición de `<novas.h>` en la interfaz pública)  

---

## 1. Tipos y estructuras de datos

### `enum class AstroStatus : std::uint8_t`
Códigos de retorno deterministas (sin excepciones; toda la librería es `noexcept`):
* `AstroStatus::Ok`: Cálculo completado correctamente.
* `AstroStatus::NoSolution`: Error de convergencia o proyección en `novas_sky_pos` / `novas_app_to_hor`.
* `AstroStatus::NoDatabase`: Catálogo o recurso necesario no disponible.
* `AstroStatus::NoTime`: Marco temporal no preparado (`prepareFrame()` no invocado o fallido) o sello temporal inválido.
* `AstroStatus::BadInput`: Valores no finitos (`NaN`/`Inf`), declinación fuera de $[-90^\circ, 90^\circ]$, presión negativa o muestras EOP desordenadas (`eop_day1.mjd_utc <= eop_day0.mjd_utc`).
* `AstroStatus::InternalError`: Fallo interno al inicializar el marco o el objeto celeste en SuperNOVAS.

### `struct EopSample`
Muestra diaria de parámetros de orientación de la Tierra (IERS) a las `00:00 UTC`:
* `double mjd_utc`: Fecha Juliana Modificada a las `0h UTC`.
* `double xp_arcsec`: Coordenada $x_p$ del polo celeste terrestre en segundos de arco (`arcsec`).
* `double yp_arcsec`: Coordenada $y_p$ del polo celeste terrestre en segundos de arco (`arcsec`).
* `double ut1_utc_sec`: Diferencia rotacional $\text{UT1} - \text{UTC}$ en segundos (`s`).

### `struct WeatherSample`
Parámetros meteorológicos locales de estación para el cálculo de refracción atmosférica:
* `bool available = false`: Si es `false`, el solver ignora los campos numéricos y aplica atmósfera estándar (`novas_standard_refraction`: $1013{,}25\text{ hPa}$, $15^\circ\text{C}$).
* `double pressure_qfe_hpa = 1013.25`: Presión barométrica medida en la estación (**QFE**, no reducida a nivel del mar QNH) en $\text{hPa}$. Con `available = true` y `pressure_qfe_hpa = 0.0`, `novas_optical_refraction` produce refracción nula.
* `double temperature_c = 15.0`: Temperatura ambiente en estación ($^\circ\text{C}$).
* `double humidity_pct = 50.0`: Humedad relativa ($\%$).

### `struct CatalogStar`
Parámetros astrométricos normalizados de una estrella en época `J2000.0` (FK5 / ICRS):
* `double ra_icrs_deg`: Ascensión recta `J2000.0` en grados $[0, 360)$.
* `double dec_icrs_deg`: Declinación `J2000.0` en grados $[-90, 90]$.
* `double pm_ra_mas_yr`: Movimiento propio en ascensión recta multiplicado por $\cos\delta$ ($\mu_{\alpha*} = \dot{\alpha}\cos\delta$, en $\text{mas/año}$).
* `double pm_dec_mas_yr`: Movimiento propio en declinación ($\mu_\delta$, en $\text{mas/año}$).
* `double parallax_mas`: Paralaje anual ($\text{mas}$).
* `double radial_vel_km_s`: Velocidad radial heliocéntrica ($\text{km/s}$).

### `struct HorizontalCoords` y `struct HorizontalOutcome`
* `HorizontalCoords`: contiene `azimuth_deg` (acimut topocéntrico observado en $[0, 360)^\circ$, con $\text{N} = 0^\circ$, $\text{E} = 90^\circ$) y `elevation_deg` (elevación topocéntrica observada en $[-90, 90]^\circ$).
* `HorizontalOutcome`: agrupa `status` (`AstroStatus`), `coords` (`HorizontalCoords`) y `message` (`const char*`, literal estático seguro en `noexcept`).

---

## 2. Funciones auxiliares

### `CatalogStar fromFk5Star(const dpot::catalog::Fk5Star& fk5) noexcept`
Convierte una entrada base en época `J2000.0` del catálogo FK5 de `dpot` (coordenadas en radianes y velocidades propias en $\text{rad/año}$) a `CatalogStar`:
* Convierte `ra` y `dec` de radianes a grados.
* Aplica el factor $\cos(\text{dec})$ sobre `fk5.pmRa` (ya que `Fk5Star` guarda $\dot{\alpha}$ sin multiplicar por $\cos\delta$) y transforma tanto `pmRa` como `pmDec` a $\text{mas/año}$.
* Fija `parallax_mas = 0.0` y `radial_vel_km_s = 0.0`.

---

## 3. Clase `HorizontalSolver`

### Constructores y configuración
* `HorizontalSolver(double lat_deg, double lon_deg, double height_m) noexcept`  
  Construye el solucionador con las coordenadas geodésicas del observador (latitud y longitud en grados, altitud elipsoidal en metros), inicializa el almacenamiento interno alineado (`frame_storage_`) y desactiva una única vez la descarga automática de EOP por red (`novas_set_auto_fetch_eop(0)`).
* `explicit HorizontalSolver(const dpot::pointing::Site& site) noexcept`  
  Sobrecarga que convierte directamente una estructura `dpot::pointing::Site` (en radianes y metros) a grados y metros.
* `void setWeather(const WeatherSample& weather) noexcept`  
  Establece las condiciones meteorológicas locales que se aplicarán en las siguientes llamadas a `prepareFrame()`.

### Cálculo por fotograma y por estrella
* `AstroStatus prepareFrame(std::chrono::system_clock::time_point frame_time, const EopSample& eop_day0, const EopSample& eop_day1) noexcept`  
  Prepara el marco astrométrico (`novas_frame`) para el instante `frame_time`:
  1. Valida que las coordenadas del sitio y los campos de `eop_day0` y `eop_day1` sean finitos y que `eop_day1.mjd_utc > eop_day0.mjd_utc`.
  2. Interpola linealmente $x_p$, $y_p$ (escalándolos a `mas`) y $\text{UT1}-\text{UTC}$ (en `s`) para el MJD del fotograma.
  3. Configura `novas_timespec` (`NOVAS_UTC`, `leap = -1`), el observador (`make_observer_on_surface` + `obs.on_surf.humidity`) y el marco (`novas_make_frame` con `NOVAS_REDUCED_ACCURACY`).
* `AstroStatus prepareFrame(const dpot::common::UtcTime& utc_time, const EopSample& eop_day0, const EopSample& eop_day1) noexcept`  
  Sobrecarga directa a partir de `dpot::common::UtcTime`.
* `HorizontalOutcome catalogToHorizontal(const CatalogStar& star) const noexcept`  
  Proyecta `star` desde `J2000.0` hasta posición aparente verdadera de fecha (`NOVAS_TOD` mediante `novas_sky_pos`) y la transforma a horizonte topocéntrico observado (`novas_app_to_hor`) usando `novas_optical_refraction` (si `weather_.available == true`) o `novas_standard_refraction` (si `weather_.available == false`). Devuelve `AstroStatus::NoTime` si no se ha ejecutado previamente un `prepareFrame()` válido.

### Consultas de estado
* `bool isReady() const noexcept`: Indica si existe un marco válido preparado listo para consultar.
* `bool usesLocalWeather() const noexcept`: Indica si está activo el modelo con meteorología local (`true`) o atmósfera estándar (`false`).

---

## 4. Ejemplo de uso

```cpp
#include <memory>

#include "degoras/astrometry/astrometry.hpp"
#include "pointing/horizon.h"

using namespace degoras::astrometry;

HorizontalSolver solver(dpot::pointing::sfelSite());

WeatherSample wx{};
wx.available = true;
wx.pressure_qfe_hpa = 1008.4; // Presión QFE medida en estación
wx.temperature_c = 16.2;
wx.humidity_pct = 68.0;
solver.setWeather(wx);

const EopSample eop0{61341.0, 0.144251, 0.318440, -0.0517904};
const EopSample eop1{61342.0, 0.142830, 0.318192, -0.0526037};

if (solver.prepareFrame(utc_time, eop0, eop1) == AstroStatus::Ok) {
    const CatalogStar star = fromFk5Star(fk5_entry);
    const HorizontalOutcome res = solver.catalogToHorizontal(star);
    if (res.status == AstroStatus::Ok) {
        // res.coords.azimuth_deg y res.coords.elevation_deg listos
    }
}

// Ejemplo de encadenamiento PlateSolver -> HorizontalSolver
PlateSolverConfig plate_cfg{};
plate_cfg.database_dir = "/ruta/catalogo/astap_d80";

std::unique_ptr<PlateSolver> plate_solver;
if (PlateSolver::open(plate_cfg, plate_solver) == AstroStatus::Ok) {
    PlateSolveRequest req{};
    req.fov_height_deg = 2.25; // Campo vertical RASA

    const PlateSolveOutcome solve_res = plate_solver->solve(frame, req);
    if (solve_res.status == AstroStatus::Ok) {
        const double cx = (frame.width - 1.0) * 0.5;
        const double cy = (frame.height - 1.0) * 0.5;
        const HorizontalOutcome center_hor = plate_solver->pixelToHorizontal(cx, cy, solver);
        if (center_hor.status == AstroStatus::Ok) {
            // center_hor.coords.azimuth_deg y center_hor.coords.elevation_deg observados
        }
    }
}
```

---

## 5. Clase `PlateSolver` (`plate_solver.hpp`)

Cabecera pública: `#include "degoras/astrometry/plate_solver.hpp"` (o `#include "degoras/astrometry/astrometry.hpp"`)  
Motor subyacente: `dpot::solve::Solver` (faster-astap) + `dpot::wcs` (proyección gnomónica TAN + distorsión SIP).

### Estructuras principales
* `PlateSolverConfig`: ruta a la base de datos estelar ASTAP (`database_dir`, prefijo `"d80"`), fichero caché opcional del índice *quad* (`index_file`) y niveles de profundidad (`index_tiers`).
* `PlateSolveRequest`: configuración de resolución por fotograma:
  * `hint_position` (`std::optional<CatalogStar>`): posición aproximada J2000 de los *encoders* de la montura (`std::nullopt` o `search_radius_deg >= 180.0` activa búsqueda ciega *blind solve*).
  * `fov_height_deg`: altura angular vertical del sensor en grados (obligatorio `> 0`; `2.25` deg para cámara RASA en SFEL).
  * `bin`, `max_stars`, `crop`, `fit_sip`: parámetros de preprocesado y ajuste polinómico SIP.
* `PlateSolveOutcome`: estado unificado (`AstroStatus`), solución `dpot::wcs::Wcs`, estrellas utilizadas (`used_stars`) y tiempos de ejecución (`PlateSolveMetrics`).

### Métodos de `PlateSolver`
* `static AstroStatus open(const PlateSolverConfig& config, std::unique_ptr<PlateSolver>& out, std::string* error_message = nullptr) noexcept`  
  Carga el catálogo ASTAP y construye/lee el índice *quad* en memoria. Devuelve `AstroStatus::NoDatabase` si no encuentra los ficheros `d80_*.1476`.
* `PlateSolveOutcome solve(const dpot::common::Frame& frame, const PlateSolveRequest& request) noexcept`  
  Ejecuta la resolución astrométrica (*blind* o *hinted*) y almacena la solución WCS activa.
* `void setWcs(const dpot::wcs::Wcs& wcs) noexcept` / `void clearWcs() noexcept` / `bool hasValidWcs() const noexcept`  
  Gestión del WCS activo y consultas `currentWcs()`, `arcsecPerPixel()` e `indexGigabytes()`.
* `SkyPointOutcome pixelToSky(double x_px, double y_px) const noexcept`  
  Convierte coordenadas de píxel (`0-based`, eje Y hacia abajo) a cielo `J2000.0` (`CatalogStar`) aplicando la proyección TAN y la distorsión SIP directa.
* `PixelPointOutcome skyToPixel(const CatalogStar& sky) const noexcept`  
  Proyecta una coordenada celeste `J2000.0` a píxeles del sensor usando el WCS activo y el polinomio SIP inverso.
* `HorizontalOutcome pixelToHorizontal(double x_px, double y_px, const HorizontalSolver& horizontal_solver) const noexcept`  
  Encadena `pixelToSky(x_px, y_px)` con `horizontal_solver.catalogToHorizontal(...)` para obtener directamente acimut y elevación observados ($\text{Az}, \text{El}$) con SuperNOVAS.

  ---

## 6. Verificación y pruebas

El módulo cuenta con cuatro suites registradas en CTest bajo las etiquetas `unit` e `integration`:

1. **`UT_Astrometry` (`unit`):** Valida el rechazo de EOP no finitos o desordenados (`BadInput`), el estado previo a `prepareFrame()` (`NoTime`), la proyección física del factor $\cos\delta$ en Polaris, la diferencia entre refracción estándar y meteorología local a baja elevación, y la validación de declinaciones fuera de $[-90^\circ, 90^\circ]$.
2. **`IT_AstrometryVsDpot` (`integration`):** Contrasta `HorizontalSolver` frente a `dpot::pointing::toHorizon` sobre series reales del catálogo FK5 y tiempos de captura (`frame_times.csv`). Si no se proporcionan las rutas de datos (`DPOT_CATALOGS_DIR` / `DPOT_IMAGES_DIR`), retorna el código estándar `77` (*Skipped*).
3. **`UT_PlateSolver` (`unit`):** Valida el manejo de errores al abrir catálogos vacíos o inexistentes (`BadInput` / `NoDatabase`), la escala de placa (`arcsecPerPixel`), la proyección gnomónica directa e inversa (`frameToSky` $\leftrightarrow$ `skyToFrame` con residuo $< 0{,}001''$) y el encadenamiento de coordenadas WCS hacia `HorizontalSolver`.
4. **`IT_PlateSolver` (`integration`):** Ejecuta el *plate solving* sobre fotogramas `.PNG` reales (`DPOT_IMAGES_DIR`) con el catálogo ASTAP (`ASTAP_DATABASE_DIR`) y proyecta el centro óptico a $(\text{Az}, \text{El})$ mediante `pixelToHorizontal()`. Retorna código `77` (*Skipped*) si no están presentes el catálogo `d80` o las imágenes.