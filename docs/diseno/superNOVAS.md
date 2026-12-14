# Issue 17 — Diseño de Apuntado Astrométrico con SuperNOVAS

## Punto 2 del Issue 17

### 1. EOP interpolados por imagen

Para cada fotograma se realiza una interpolación lineal de los parámetros de orientación de la Tierra (`xp`, `yp` y `UT1 - UTC`) a partir de las filas de la tabla EOP correspondientes a las fechas julianas modificadas (`MJD`, donde las `00:00 UTC` tienen parte decimal `.0` y la Fecha Juliana `JD` tiene parte decimal `.5`) adyacentes al instante de observación.

**Instante de observación (`FrameTime`)**

* **[Propuesta]** Para el cálculo astrométrico de cada fotograma se toma directamente la marca temporal `FrameTime` definida en `docs/diseno/fuente_fotogramas.md`, descartando el uso de una marca de inicio de exposición ($t_{\text{inicio}}$) con desplazamiento al punto medio.
* **Justificación frente al tiempo de exposición:** `FrameTime` (procedente de `frame_times.csv`) es una marca temporal estimada en captura/escritura con una incertidumbre de $\pm 0{,}45\text{ s}$. En las secuencias de calibración habituales (exposición de $100\text{ ms}$), la semiexposición supone $50\text{ ms}$ ($0{,}05\text{ s}$, equivalente a $\approx 0{,}75'' \cdot \cos\delta$), un orden de magnitud inferior a la incertidumbre propia de `FrameTime`. Por ello, aplicar una corrección de mitad de exposición es despreciable frente al margen de $\pm 0{,}45\text{ s}$ y no aporta ganancia real de precisión.
* **Consecuencia de la incertidumbre horaria en el apuntado:** debido a la rotación terrestre ($\omega_\oplus \approx 15''/\text{s}$), los $\pm 0{,}45\text{ s}$ de incertidumbre de `FrameTime` equivalen a $\approx 6{,}8'' \cdot \cos\delta$ en ángulo horario ($\approx 6{,}8''$ en ángulo horario puro). Cuando la hora cae al respaldo por nombre de fichero (`TimeBasis::FileName`, incertidumbre de $\pm 3\text{ s}$), el error en ángulo horario asciende a $\approx 45''$ ($\approx 45'' \cdot \cos\delta$ en cielo). Esta incertidumbre temporal constituye la **mayor fuente de error del presupuesto astrométrico**, muy por encima de la corrección de media exposición.

El instante `FrameTime` (UTC) se convierte a su fecha juliana (`JD`) y se le resta `2400000.5` para obtener $\text{MJD}_{\text{imagen}}$ y localizar la fila correspondiente en la tabla EOP teniendo en cuenta su parte entera ($\text{MJD}_0$, días transcurridos desde las `00:00 UTC` del 17 de noviembre de 1858). La parte decimal ($f \in [0, 1)$) indica la fracción transcurrida del día en el que se tomó la imagen.

Este valor de la tabla se interpola linealmente con el día siguiente ($\text{MJD}_1 = \text{MJD}_0 + 1$):

$$x_p(t_{\text{imagen}}) = x_p(\text{MJD}_0) + f \cdot \big[x_p(\text{MJD}_1) - x_p(\text{MJD}_0)\big]$$

$$y_p(t_{\text{imagen}}) = y_p(\text{MJD}_0) + f \cdot \big[y_p(\text{MJD}_1) - y_p(\text{MJD}_0)\big]$$

$$(\text{UT1}-\text{UTC})(t_{\text{imagen}}) = (\text{UT1}-\text{UTC})(\text{MJD}_0) + f \cdot \big[(\text{UT1}-\text{UTC})(\text{MJD}_1) - (\text{UT1}-\text{UTC})(\text{MJD}_0)\big]$$

Se emplea interpolación lineal porque tanto el movimiento del polo como $\text{UT1} - \text{UTC}$ varían de forma suave y continua a lo largo de un día.

### 2. `TAI − UTC` (segundos intercalares)

* La diferencia $\text{TAI} - \text{UTC}$ varía de forma escalonada (en valores enteros) conforme el IERS introduce segundos intercalares (*leap seconds*); actualmente su valor es de $37\text{ s}$.
* En SuperNOVAS v1.8.0 los segundos intercalares se resuelven automáticamente desde la tabla interna de la librería (`src/c99/timescale.c`), por lo que no es necesario mantener ni consultar una tabla externa de `TAI - UTC` para fechas históricas o actuales.

### 3. Flujo `novas_make_frame` $\rightarrow$ `novas_sky_pos` $\rightarrow$ `novas_app_to_hor`

Antes de construir el marco de referencia con `novas_make_frame`, se inicializan en orden el observador topocéntrico (`observer`) y el instante de observación (`novas_timespec`):

#### 3.1. Creación del observador (`make_observer_on_surface`, `novas.h` línea `2787`) **[Propuesta]**
```c
int make_observer_on_surface(double latitude, double longitude, double height,
                             double temperature, double pressure,
                             observer *restrict obs);
```
* Se invoca una vez por sesión (o al actualizar condiciones meteorológicas) con las coordenadas de la estación obtenidas de `pointing::sfelSite()`: latitud $36{,}465258^\circ\text{ N}$, longitud $-6{,}205305^\circ\text{ E}$ ($6{,}205305^\circ\text{ W}$) y altitud $98{,}2684\text{ m}$, junto con la temperatura ($^\circ\text{C}$) y la presión barométrica medida en estación ($\text{hPa}$ / $\text{mbar}$).
* Dado que `make_observer_on_surface` no incluye la humedad relativa en su lista de argumentos, este campo se asigna manualmente a continuación en `obs.on_surf.humidity` ($\%$).

#### 3.2. Definición del instante de tiempo (`novas_set_time`, `novas.h` línea `3027`) **[Propuesta]**
```c
int novas_set_time(enum novas_timescale timescale, double jd, int leap,
                   double dut1, novas_timespec *restrict time);
```
* Se invoca por fotograma con `timescale = NOVAS_UTC`, la Fecha Juliana UTC del fotograma (`jd`), **`leap = -1`** (resolución automática) y `dut1` ($\text{UT1} - \text{UTC}$) interpolado linealmente en segundos.
* **Comportamiento de `leap` en SuperNOVAS v1.8.0:** según la documentación de `novas_set_time` en `src/c99/timescale.c` líneas `438-442`, a partir de la versión 1.8 el parámetro `leap` no se utiliza porque los segundos intercalares se toman automáticamente de su tabla interna; la propia documentación recomienda pasar `0` o `-1` (en la implementación se emplea `-1`, comprobado en v1.8.0 que pasando `0`, `-1` o `37` se obtiene exactamente el mismo tiempo terrestre `TT`).

#### 3.3. `novas_make_frame` (1 vez por imagen)

**Construcción del marco de referencia (`novas_make_frame`, `novas.h` línea `3059`):**
```c
int novas_make_frame(enum novas_accuracy accuracy, const observer *obs,
                     const novas_timespec *time, double xp, double yp,
                     novas_frame *frame);
```

Dentro del procesamiento de una misma imagen, para lograr mayor eficiencia, `novas_make_frame` se ejecuta solo una vez por cada imagen.

* **Entradas que recibe:**
  * **Modo de precisión:** **`NOVAS_REDUCED_ACCURACY`**. En SuperNOVAS v1.8.0, `NOVAS_FULL_ACCURACY` exige registrar previamente un fichero binario externo de efemérides planetarias JPL (DE405/DE440) mediante `set_planet_provider()` para calcular la posición baricéntrica de la Tierra, devolviendo error (`-1`) si no existe. Por el contrario, `NOVAS_REDUCED_ACCURACY` utiliza el modelo analítico interno integrado en SuperNOVAS sin dependencias de ficheros externos, con una discrepancia máxima frente a efemérides JPL DE440 inferior a **$0{,}1\text{ mas}$ ($0{,}0001''$)** en posiciones estelares aparentes (cuatro órdenes de magnitud por debajo del presupuesto de error de apuntado de $\sim 1''$).
  * **Ubicación del observador:** estructura `observer` inicializada desde `pointing::sfelSite()`.
  * **Escalas de tiempo:** estructura `novas_timespec` inicializada con `novas_set_time`.
  * **Movimiento del polo (`xp`, `yp`):** valores interpolados en **miliarcosegundos (`mas`)**, según la documentación de `novas_make_frame` en `src/c99/frames.c` líneas `478-485` (`xp` a lo largo del meridiano de Greenwich `0°` e `yp` a lo largo de `90° Oeste` / `270° Este`; las líneas `1972–1973` de `novas.h` corresponden a los campos internos `dx`/`dy` de `struct novas_frame`).
* **Devuelve:** una estructura `novas_frame`.

#### 3.4. `novas_sky_pos` (1 vez por estrella)

A la hora de procesar las estrellas de una imagen, se llama 1 vez por estrella a `novas_sky_pos` para calcular la posición aparente de cada estrella en el cielo real dado el instante de captura a partir de sus coordenadas de catálogo (`J2000.0`).

* **Entradas que recibe:**
  * **Objeto celeste (`object`):** ascensión recta, declinación, movimientos propios, paralaje y velocidad radial en referencia a la época `J2000.0`.
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de referencia de salida:** `NOVAS_TOD` (*True of Date*, ecuador y equinoccio verdaderos de la fecha) o `NOVAS_CIRS` (*Celestial Intermediate Reference System*). **[Propuesta]** Se usará `NOVAS_TOD` de forma consistente en todo el flujo; mezclar `NOVAS_TOD` y `NOVAS_CIRS` entre `novas_sky_pos` y `novas_app_to_hor` introduce un error del orden de la **ecuación de los orígenes ($\sim 20'$ en 2026)**.
* **Devuelve (`sky_pos`):** ascensión recta aparente en horas (`ra`), declinación aparente en grados (`dec`) y vector unitario topocéntrico (`r_hat`).

#### 3.5. `novas_app_to_hor` (1 vez por estrella)

Se llama una vez por estrella a `novas_app_to_hor` para transformar la posición aparente ecuatorial en coordenadas aparentes horizontales (`az`, `el`).

* **Entradas que recibe:**
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de entrada:** debe coincidir con el usado en `novas_sky_pos` (`NOVAS_TOD`).
  * **Posición aparente:** `ra` (horas) y `dec` (grados) calculados antes en `novas_sky_pos`.
  * **Modelo de refracción (`RefractionModel`):** en SuperNOVAS v1.8.0 este quinto argumento es un puntero a función (`double (*)(double, const novas_on_surface*, novas_refraction_type, double)`), pasándose `novas_standard_refraction` (atmósfera estándar) cuando `WeatherSample::available == false` o `novas_optical_refraction` (refracción óptica con presión `QFE`, temperatura y humedad de `obs.on_surf`) cuando `WeatherSample::available == true` (pudiendo pasar `NULL` para posición geométrica sin refracción, o bien `pressure_qfe_hpa = 0.0` con `novas_optical_refraction` para obtener refracción nula en diagnósticos).
* **Devuelve:** `az` (acimut en `[0°, 360°)`, medido desde el Norte hacia el Este) y `el` (elevación en `[-90°, +90°]`), ambos en grados.

> **Nota sobre ángulo paraláctico:** Si se requiere el ángulo paraláctico, SuperNOVAS proporciona `novas_epa(ha, dec, lat)` con `ha` en horas (`[h]`), `dec` en grados (`[deg]`) y `lat` en grados (`[deg]`).

### 4. Unidades de `xp`/`yp` y protección frente a red / `NaN`

* **Unidades (`src/c99/frames.c`):** según la documentación de `novas_make_frame` en `src/c99/frames.c`, tanto `xp` como `yp` deben expresarse en **miliarcosegundos (`mas`)**, siendo `xp` a lo largo del meridiano de Greenwich (`0°`) e `yp` a lo largo de `90° Oeste` (`270° Este`), con $\vert{}x_p\vert{} < 1000\text{ mas}$ y $\vert{}y_p\vert{} < 1000\text{ mas}$. Dado que los boletines EOP del IERS los proporcionan en segundos de arco (`″`), es obligatorio multiplicarlos por `1000.0` antes de pasarlos a `novas_make_frame`.
* **Desactivación de descarga automática de EOP y validación de finitud:** nuestra compilación de SuperNOVAS lleva `cURL` y la descarga automática de EOP viene activada por defecto: si `dut1`, `xp` o `yp` llegan en `NaN`, SuperNOVAS lanza una petición de red al IERS dentro del hilo de procesado (`src/c99/iers.c`, `timescale.c` y `frames.c`).
  * Al iniciar `astrometry`, se llama a **`novas_set_auto_fetch_eop(0)`**, que es lo que garantiza que no haya peticiones de red en el hilo de procesado.
  * Además, se comprueba que los tres valores (`dut1`, `xp` e `yp`) son finitos (`std::isfinite`) antes de llamar a SuperNOVAS: con la descarga automática desactivada, un `xp` o `yp` en `NaN` hace que `novas_make_frame` devuelva `-1`, pero un `dut1` en `NaN` pasa sin error por `novas_set_time` y sale propagado como `NaN` en el Az/El (comprobado el 13/12/2026). Ante cualquier valor no finito se devuelve `AstroStatus::BadInput` antes de invocar SuperNOVAS.

### 5. Ejemplo numérico de referencia (`2026-10-28 19:12:00 UTC`)

A partir de los parámetros de orientación de la Tierra recogidos en `docs/contexto_proyecto.md` §9 para la sesión del `28/10/2026`:

| Fecha (`0h UTC`) | $x_p$ (`″`) | $y_p$ (`″`) | $\text{UT1} - \text{UTC}$ (`s`) |
| :--- | :---: | :---: | :---: |
| `2026-10-28` | $0{,}144251$ | $0{,}318440$ | $-0{,}0517904$ |
| `2026-10-29` | $0{,}142830$ | $0{,}318192$ | $-0{,}0526037$ |

Para una captura tomada a las **`19:12:00 UTC`** del `28/10/2026`, la fracción del día transcurrida desde las $0^{\text{h}}\text{ UTC}$ es:

$$f = \frac{19 + 12/60}{24} = \frac{19{,}2}{24} = 0{,}8$$

Aplicando la interpolación lineal y la conversión a `mas` ($\times 1000$) requerida por `novas_make_frame` (`src/c99/frames.c`):

* **Movimiento del polo en $X$:**
  $$x_p = 0{,}144251 + 0{,}8 \cdot (0{,}142830 - 0{,}144251) = 0{,}1431142'' \approx 0{,}143114'' \longrightarrow \mathbf{143{,}114\text{ mas}}$$
* **Movimiento del polo en $Y$:**
  $$y_p = 0{,}318440 + 0{,}8 \cdot (0{,}318192 - 0{,}318440) = 0{,}3182416'' \approx 0{,}318242'' \longrightarrow \mathbf{318{,}242\text{ mas}}$$
* **Diferencia rotacional $\text{UT1} - \text{UTC}$:**
  $$\text{UT1} - \text{UTC} = -0{,}0517904 + 0{,}8 \cdot (-0{,}0526037 - (-0{,}0517904)) = -0{,}05244104\text{ s} \approx \mathbf{-0{,}052441\text{ s}}$$
* **Parámetro `leap` en `novas_set_time`:** `leap = -1` (SuperNOVAS v1.8.0 aplica automáticamente $\text{TAI} - \text{UTC} = 37\text{ s}$ desde su tabla interna).

---

### 6. Ubicación en la arquitectura (`libs/astrometry/`) y firma orientativa

* **[Propuesta]** Alineado con `docs/diseno/arquitectura.md` (#34, §7 y §9.2), el módulo reside en la librería CMake `astrometry` (`libs/astrometry/`), manteniendo la separación de responsabilidades respecto a `libs/dpot` (que conserva `pointing/horizon.h` únicamente para aproximaciones rápidas sin nutación, aberración ni refracción, como $\cos(\text{El})$ en la corrección de encoder):
  * Cabeceras públicas: `libs/astrometry/include/degoras/astrometry/horizontal_solver.hpp` (`#include "degoras/astrometry/horizontal_solver.hpp"`)
  * Implementación: `libs/astrometry/src/horizontal_solver.cpp`
* **[Propuesta]** Respetando las convenciones del proyecto (C++ portable sin excepciones `try/catch/throw`), toda la interfaz es `noexcept` y comunica errores mediante `AstroStatus`:

```cpp
#pragma once

#include <chrono>
#include <cstdint>

namespace degoras::astrometry {

enum class AstroStatus : std::uint8_t {
    Ok = 0,
    NoSolution,
    NoDatabase,
    NoTime,
    BadInput,
    InternalError
};

struct EopSample {
    double mjd_utc = 0.0;       ///< MJD a las 0h UTC
    double xp_arcsec = 0.0;     ///< Movimiento del polo X [arcsec]
    double yp_arcsec = 0.0;     ///< Movimiento del polo Y [arcsec]
    double ut1_utc_sec = 0.0;   ///< UT1 - UTC [s]
};

struct WeatherSample {
    bool available = false;            ///< false -> novas_standard_refraction
    double pressure_qfe_hpa = 1013.25; ///< Presión en estación QFE (no QNH) [hPa/mbar]
    double temperature_c = 15.0;       ///< Temperatura en estación [°C]
    double humidity_pct = 50.0;        ///< Humedad relativa [%]
};

struct CatalogStar {
    double ra_icrs_deg = 0.0;        ///< FK5 J2000, tratado como ICRS; diferencia < 0,1″ [deg]
    double dec_icrs_deg = 0.0;       ///< FK5 J2000, tratado como ICRS; diferencia < 0,1″ [deg]
    double pm_ra_mas_yr = 0.0;       ///< Movimiento propio en RA * cos(Dec) [mas/yr]
    double pm_dec_mas_yr = 0.0;      ///< Movimiento propio en Dec [mas/yr]
    double parallax_mas = 0.0;       ///< Paralaje anual [mas]
    double radial_vel_km_s = 0.0;    ///< Velocidad radial heliocéntrica [km/s]
};

struct HorizontalCoords {
    double azimuth_deg = 0.0;   ///< Acimut topocéntrico observado [0, 360) deg (N=0, E=90)
    double elevation_deg = 0.0; ///< Elevación topocéntrica observada [-90, 90] deg
};

struct HorizontalOutcome {
    AstroStatus status = AstroStatus::InternalError;
    HorizontalCoords coords{};
    const char* message = ""; ///< Mensaje literal estático (sin heap, seguro en noexcept)
};

class HorizontalSolver {
public:
    HorizontalSolver(double lat_deg, double lon_deg, double height_m) noexcept;

    void setWeather(const WeatherSample& weather) noexcept;

    [[nodiscard]] AstroStatus prepareFrame(
        std::chrono::system_clock::time_point frame_time,
        const EopSample& eop_day0,
        const EopSample& eop_day1) noexcept;

    [[nodiscard]] HorizontalOutcome catalogToHorizontal(
        const CatalogStar& star) const noexcept;
};

} // namespace degoras::astrometry
```

#### Conversión desde `dpot::catalog::Fk5Star` (`libs/dpot/includes/catalog/fk5.h:46-54`)

La estructura `Fk5Star` del catálogo de `dpot` almacena las coordenadas en época `J2000.0` en radianes (`ra`, `dec`) y el movimiento propio en ascensión recta como derivada directa $\dot{\alpha} = \mathrm{d}\alpha/\mathrm{d}t$ en $\text{rad/año}$ **sin multiplicar por $\cos\delta$** (*«d alpha / dt, not times cos dec»*), mientras que `pmDec` está en $\text{rad/año}$. Por el contrario, `CatalogStar` y SuperNOVAS (`make_cat_entry`) esperan $\mu_{\alpha*} = \dot{\alpha}\cos\delta$ en $\text{mas/año}$:

* **Posición en época `J2000.0`:** se toma directamente la posición base del catálogo (`ra`, `dec`), **nunca** la salida de `dpot::catalog::positionAt()`, para evitar aplicar el movimiento propio dos veces (es SuperNOVAS quien lo propaga hasta la fecha de observación).
* **Conversión de unidades:**
  * `ra_icrs_deg` $= \text{ra} \cdot \dfrac{180}{\pi}$, $\quad$ `dec_icrs_deg` $= \text{dec} \cdot \dfrac{180}{\pi}$
  * `pm_ra_mas_yr` $= \text{pmRa} \cdot \cos(\text{dec}) \cdot \dfrac{180}{\pi} \cdot 3{,}6\times 10^6$
    * *(Omitir el factor $\cos\delta$ en `pm_ra_mas_yr` amplifica el error de movimiento propio en ascensión recta por $1/\cos\delta$, unas $77\times$ en Polaris a $\delta \approx 89{,}26^\circ$).*
  * `pm_dec_mas_yr` $= \text{pmDec} \cdot \dfrac{180}{\pi} \cdot 3{,}6\times 10^6$
* **[SUPUESTO] Paralaje y velocidad radial nulos (`parallax_mas = 0.0`, `radial_vel_km_s = 0.0`):** `Fk5Star` de `dpot` no incluye paralaje ni velocidad radial. Se fijan a `0.0` al ser su efecto despreciable frente al presupuesto de error del sistema (incluso para una estrella cercana como Altair a $5{,}13\text{ pc}$, la paralaje anual máxima es $\approx 0{,}19''$ y el término secular de perspectiva por velocidad radial en $26{,}8\text{ años}$ es $< 0{,}01''$).

---

### 7. Verificación y pruebas (`UT_Astrometry` e `IT_AstrometryVsDpot`) **[Propuesta]**

#### 7.1. Tests unitarios de SuperNOVAS (`UT_Astrometry`)
1. **Protección frente a red y `NaN`/`Inf` en EOP:**
   * Verificar que al iniciar `astrometry` se ejecuta `novas_set_auto_fetch_eop(0)` y no se realiza ninguna petición de red.
   * **Caso `xp` o `yp` en `NaN`/`Inf`:** `prepareFrame` rechaza el dato no finito con `AstroStatus::BadInput` (comprobando también que con descarga desactivada `novas_make_frame` devuelve `-1` ante `xp`/`yp` en `NaN`).
   * **Caso `dut1` en `NaN`/`Inf`:** `prepareFrame` rechaza `dut1` no finito con `AstroStatus::BadInput`, evitando que atraviese sin error `novas_set_time` y contamine con `NaN` el Az/El calculado por `novas_app_to_hor`.
2. **Invariancia de `leap` en SuperNOVAS v1.8.0:**
   * Comprobar que `novas_set_time` con `leap = 0`, `leap = -1` y `leap = 37` produce exactamente el mismo tiempo terrestre `TT`.
3. **Coherencia `NOVAS_TOD` frente a `NOVAS_CIRS`:**
   * Comprobar que `NOVAS_TOD` $\rightarrow$ `NOVAS_TOD` y `NOVAS_CIRS` $\rightarrow$ `NOVAS_CIRS` coinciden, mientras que mezclar `NOVAS_TOD` con `NOVAS_CIRS` introduce un desfase en ascensión recta del orden de la ecuación de los orígenes ($\sim 20'$ en 2026).
4. **Conversión `Fk5Star` $\rightarrow$ `CatalogStar` con Polaris:**
   * Verificar con Polaris ($\delta \approx +89{,}26^\circ$, $\cos\delta \approx 0{,}0129$) que `pm_ra_mas_yr` incluye el factor $\cos(\text{dec})$ y que, al propagar $26{,}8\text{ años}$ desde `J2000.0` hasta `2026-10-28`, el error amplificado ($\sim 77\times$) de $\Delta\alpha \approx 92''$ al omitir $\cos\delta$ se proyecta al horizonte según $\Delta\text{Az} \approx (\cos\delta / \cos\text{El})\Delta H \approx 1{,}48''$, verificado con umbral `> 1.0"` frente a la precisión objetivo de $0{,}1''$.

#### 7.2. Verificación frente a `pointing/horizon.h` (`IT_AstrometryVsDpot`)

Dado que `libs/dpot` implementa una conversión geométrica rápida (`pointing/horizon.h`) que sí aplica precesión (IAU 1976) pero omite nutación ($\le \sim 17''$), aberración anual ($\le \sim 20''$) y refracción atmosférica, se empleará como referencia de sanidad geométrica y contraste físico en `IT_AstrometryVsDpot`:

1. **Escenario de entrada:**
   * Coordenadas de la estación extraídas de `pointing::sfelSite()` ($36{,}465258^\circ\text{ N}$, $-6{,}205305^\circ\text{ E}$, $98{,}2684\text{ m}$).
   * Estrellas de calibración de la sesión del `28/10/2026` (Polaris, Matar, Altair y FK5 1481) evaluadas en varios instantes `FrameTime` de la noche (incluyendo `2026-10-28 19:12:00 UTC`).
2. **Paso A — Sin atmósfera (refracción nula vs. `horizon.h`):**
   * **Convenio de signos y cuadrantes:** $|\Delta\text{Az}| \ll 1^\circ$ (acimut medido desde el Norte hacia el Este, $[0^\circ, 360^\circ)$), descartando inversiones en la longitud oeste ($-6{,}205305^\circ$) o desfases de $180^\circ$.
   * **Cota superior física esperada:** dado que `dpot` aplica precesión (IAU 1976) y únicamente omite nutación ($\le \sim 17''$) y aberración anual ($\le \sim 20''$), ambos efectos pueden sumarse o cancelarse parcialmente según la fecha y la estrella, dando una diferencia de $\sim 0''$ a $\sim 40''$. Se verifica que la separación angular total cumple la **cota superior $\Delta\theta \lesssim 40''$** (sin imponer un rango mínimo fijo).
3. **Paso B — Con refracción (`novas_optical_refraction` / `novas_standard_refraction` vs. sin atmósfera):**
   * **Comparación intra-SuperNOVAS:** se compara SuperNOVAS con atmósfera frente a SuperNOVAS sin atmósfera, ya que comparar contra `dpot` puede fallar cerca del cénit (donde la refracción tiende a $0''$ y las diferencias de nutación/aberración con `dpot` pueden invertir el signo).
   * **Signo y magnitud física:** $\Delta\text{El}_{\text{atm}} = \text{El}_{\text{NOVAS,atm}} - \text{El}_{\text{NOVAS,no\_atm}} > 0$ para toda estrella sobre el horizonte (la refracción siempre eleva la posición aparente), siguiendo la curva física de refracción ($\sim 1'$ a elevaciones medias, creciendo hacia elevaciones bajas y tendiendo a $0''$ cerca del cénit).

---

## Punto 3 del Issue 17

### Refracción atmosférica y datos meteorológicos

#### Modelos de refracción en SuperNOVAS v1.8.0 (`novas.h`)

En `enum novas_refraction_model` y las funciones `RefractionModel` (`novas.h`, líneas `1013–1040` y `3079`), la API de SuperNOVAS v1.8.0 define las siguientes opciones ópticas aplicables en `novas_app_to_hor`:

* `NULL` (`NOVAS_NO_ATMOSPHERE`): no aplica corrección por refracción atmosférica.
* `novas_standard_refraction` (`NOVAS_STANDARD_ATMOSPHERE`): emplea un modelo atmosférico estándar, ignorando los datos meteorológicos locales del observador.
* `novas_optical_refraction` (`NOVAS_WEATHER_AT_LOCATION`): calcula la refracción óptica a partir de los parámetros meteorológicos registrados en `obs.on_surf`.
* `novas_wave_refraction` (`NOVAS_WAVE_REFRACTION`): modelo IAU/SOFA dependiente de longitud de onda ($550\text{ nm}$ por defecto) con las condiciones locales de `obs.on_surf`.

#### Criterio de aplicación meteorológica

1. **Requisito (ROA, 17/11/2026) (contexto §9):** la refracción atmosférica debe calcularse con `novas_optical_refraction` (`NOVAS_WEATHER_AT_LOCATION`) empleando la presión en la estación (`QFE`), la temperatura y la humedad relativa de la sesión del `28/10/2026`:
   * **Presión barométrica en la estación (`QFE`):** medida directamente a la cota del observatorio ($98{,}2684\text{ m}$) en $\text{hPa}$ ($\text{mbar}$). **No se debe utilizar `QNH`** (presión reducida al nivel del mar habitual en partes METAR), ya que introduciría un sesgo sistemático en la densidad del aire local y en el ángulo de refracción.
   * **Temperatura ambiente:** medida en estación en grados Celsius ($^\circ\text{C}$), pasada en `make_observer_on_surface` (`novas.h`, línea `2787`).
   * **Humedad relativa:** medida en estación en porcentaje ($\%$), asignada explícitamente en `obs.on_surf.humidity` tras crear el observador (dado que `make_observer_on_surface` no incluye la humedad en su firma).
   * Aunque en `novas_app_to_hor` la humedad tiene un efecto inferior a $1''$ en el óptico, se registran las tres variables (`QFE`, temperatura y humedad) para caracterizar completamente el momento de la observación.
2. **Pregunta abierta (origen del registro meteorológico):** queda abierta la consulta al ROA sobre si existe un **registro meteorológico propio de la estación** para la noche del `28/10/2026` o si debe tomarse del histórico meteorológico público del ROA (<https://www2.roa.es/cgi-bin/meteosf.cgi>).
3. **[SUPUESTO] Respaldo con atmósfera estándar (`novas_standard_refraction`):** mientras no se disponga de registros meteorológicos locales de la sesión del `28/10/2026` ni estén integrados en el módulo, se empleará `novas_standard_refraction` como respaldo (registrando el aviso correspondiente en `warnings`, sin bloquear el procesado).