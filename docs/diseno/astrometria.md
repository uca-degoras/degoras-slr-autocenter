# Issue 17 — Diseño de Apuntado Astrométrico con SuperNOVAS

## Punto 2 del Issue 17

### 1. EOP interpolados por imagen

Para esto se realizará una interpolación lineal de algunos valores de las filas de la tabla EOP (`xp`, `yp` y `UT1 - UTC`) obtenidas mediante fechas julianas (comienzo del día a las `00:00` se representa con la parte decimal `.5`) adyacentes al momento en el que se tomó la imagen.

**Instante de observación (`FrameTime`)**

* **[Propuesta]** Para el cálculo astrométrico de cada fotograma se toma directamente la marca temporal `FrameTime` definida en `docs/diseno/fuente_fotogramas.md`, descartando el uso de una marca de inicio de exposición ($t_{\text{inicio}}$) con desplazamiento al punto medio.
* **Justificación frente al tiempo de exposición:** `FrameTime` es una marca temporal estimada en captura/escritura con una incertidumbre de $\pm 0{,}45\text{ s}$. En las secuencias de calibración habituales (exposición de $100\text{ ms}$), la semiexposición supone $50\text{ ms}$ ($0{,}05\text{ s}$), un orden de magnitud inferior a la incertidumbre propia de `FrameTime`. Por ello, aplicar una corrección de mitad de exposición es despreciable frente al margen de $\pm 0{,}45\text{ s}$ y no aporta ganancia real de precisión.

Este es el momento medio de obtención de la imagen que nos servirá como referencia. Este lo convertiremos a su fecha juliana y se le resta `2400000.5` para así obtener el día (`MJD_imagen`) que buscar en la tabla EOP para así obtener la fila que se busca teniendo en cuenta la parte entera (`MJD_0`, días transcurridos desde medianoche del 17 de noviembre de 1858). La parte decimal (`f`) indica el transcurso total del día en el que se tomó la foto.

Este valor de la tabla se interpola con el día siguiente o consecuente (`MJD_1`) de la siguiente forma (por ejemplo, `xp(MJD_0)` es igual a la entrada de la tabla EOP del día en fecha juliana `MJD_0`):

$$x_p(t_{\text{imagen}}) = x_p(\text{MJD}_0) + f \cdot \big[x_p(\text{MJD}_1) - x_p(\text{MJD}_0)\big]$$

$$y_p(t_{\text{imagen}}) = y_p(\text{MJD}_0) + f \cdot \big[y_p(\text{MJD}_1) - y_p(\text{MJD}_0)\big]$$

Se emplea una interpolación lineal ya que el movimiento del polo a través del día varía de forma continua y lenta.

A su vez debemos interpolar `UT1 - UTC`, que es otro valor dentro de la fila obtenida de la tabla EOP, para conocer cuánto ha girado la Tierra alrededor de su eje en comparación a su estimación de tiempo real ya que su velocidad de giro no es constante al verse afectada por varias variables. Se obtiene de esta forma:

$$(\text{UT1}-\text{UTC})(t_{\text{imagen}}) = (\text{UT1}-\text{UTC})(\text{MJD}_0) + f \cdot \big[(\text{UT1}-\text{UTC})(\text{MJD}_1) - (\text{UT1}-\text{UTC})(\text{MJD}_0)\big]$$

De nuevo de forma lineal ya que el cambio es continuo.

### 2. `TAI − UTC`

Para obtener esta diferencia se debe acudir a una fuente oficial del IERS (si se quiere procesar imágenes de años anteriores) o directamente de la tabla EOP anteriormente mencionada, si es que de la que se obtiene lo trae.

* Esta diferencia varía de forma escalonada (en valores enteros), esto implica que no la podemos calcular. Se van introduciendo segundos intercalares (*leap seconds*) cuando se ve conveniente.
* La diferencia que se tendrá en cuenta será la más próxima sin superar la fecha de la imagen (en fecha juliana).

### 3. Flujo `novas_make_frame` $\rightarrow$ `novas_sky_pos` $\rightarrow$ `novas_app_to_hor`

Antes de construir el marco de referencia con `novas_make_frame`, se deben inicializar en orden el observador topocéntrico (`observer`) y el instante de observación (`novas_timespec`):

#### 3.1. **Creación del observador (`make_observer_on_surface`, `novas.h` línea `2787`):** **[Propuesta]**
   ```c
   int make_observer_on_surface(double latitude, double longitude, double height,
                                double temperature, double pressure,
                                observer *restrict obs);
   ```
   * Se invoca una vez por sesión (o al actualizar condiciones meteorológicas) con las coordenadas de la estación obtenidas de `pointing::sfelSite()`: latitud $36{,}465258^\circ\text{ N}$, longitud $-6{,}205305^\circ\text{ E}$ ($6{,}205305^\circ\text{ W}$) y altitud $98{,}2684\text{ m}$, junto con la temperatura ($^\circ\text{C}$) y la presión barométrica medida en estación ($\text{hPa}$ / $\text{mbar}$).
   * Dado que `make_observer_on_surface` no incluye la humedad relativa en su lista de argumentos, este campo se asigna manualmente a continuación en `obs.on_surf.humidity` ($\%$).

#### 3.2. **Definición del instante de tiempo (`novas_set_time`, `novas.h` línea `3027`):** **[Propuesta]**
   ```c
   int novas_set_time(enum novas_timescale timescale, double jd, int leap,
                      double dut1, novas_timespec *restrict time);
   ```
   * Se invoca por fotograma con `timescale = NOVAS_UTC`, la Fecha Juliana UTC del fotograma (`jd`), **`leap = 37`** ($\text{TAI} - \text{UTC} = 37\text{ s}$) y `dut1` ($\text{UT1} - \text{UTC}$) interpolado linealmente en segundos.
   * **[SUPUESTO]** A partir de SuperNOVAS v1.8.0, la lista de segundos intercalares viene fijada internamente en la librería. Se incluirá una comprobación numérica en los tests unitarios (comparando el resultado de `novas_set_time` con `leap = 37` frente a `leap = 0` para un `dut1` finito) para verificar si la versión `1.8.0` utiliza el argumento `leap` recibido o si lo ignora en favor de su tabla interna.

#### 3.3. `novas_make_frame` (1 vez por imagen)

**Construcción del marco de referencia (`novas_make_frame`, `novas.h` línea `3059`):**
   ```c
   int novas_make_frame(enum novas_accuracy accuracy, const observer *obs,
                        const novas_timespec *time, double xp, double yp,
                        novas_frame *frame);
   ```

Dentro del procesamiento de una misma imagen, para lograr mayor eficiencia, `novas_make_frame` se ejecuta solo una vez por cada imagen.

* **Entradas que recibe:**
  * **Modos de precisión:** queremos `NOVAS_FULL_ACCURACY`.
  * **Ubicación del observador:** de `pointing::sfelSite()`.
  * **Escalas de tiempo:** referido a `TAI - UTC` y `UT1 - UTC`.
  * **Movimiento del polo:** interpolación calculada antes (`xp`, `yp`), ambas en miliarcosegundos (mas) comprobado en las líneas de novas.h 1972 - 1973 de la estructura novas_frame siendo `xp` a lo largo del meridiano de Greenwich (`0º`) e `yp` del de `90º Oeste` o `270º Este`.
* **Devuelve:** una estructura `novas_frame`.

#### 3.4. `novas_sky_pos` (1 vez por estrella)

A la hora de procesar las estrellas de una imagen, se llama 1 vez por estrella a `novas_sky_pos` que utiliza un catálogo moderno de coordenadas fijas de estrellas para predecir dónde se encontrará la estrella en el cielo real dado el instante de la captura.

* **Entradas que recibe:**
  * **Objeto celeste:** junto con sus valores característicos (ascensión recta, declinación, movimientos propios, paralaje y velocidad radial) en referencia a la época `J2000.0`.
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de referencia de salida:** puede ser `NOVAS_TOD` (*True of Date*, ecuador y equinoccio verdaderos de la fecha) (o `NOVAS_CIRS` (*Celestial Intermediate Reference System*)). **[Propuesta]** No mezclar debido a que si no ocurre un error de alrededor `18"`.
* **Devuelve (`sky_pos`):** ascensión recta aparente en horas (`ra`), declinación aparente en grados (`dec`) y vector unitario topocéntrico (`r_hat`).

#### 3.5. `novas_app_to_hor` (1 vez por estrella)

También se llama una vez por estrella a `novas_app_to_hor` con lo que, dada la posición aparente, obtiene las coordenadas aparentes en azimut y elevación (horizonte local).

* **Entradas que recibe:**
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de entrada:** debe coincidir con el usado en `novas_sky_pos` (`NOVAS_TOD` o `NOVAS_CIRS`).
  * **Posición aparente:** `ra` y `dec` calculados antes en `novas_sky_pos`.
  * **Modelo de refracción:** `NOVAS_NO_ATMOSPHERE` (no hace ningún cálculo, devuelve posición geométrica pura), `NOVAS_STANDARD_ATMOSPHERE` o `NOVAS_WEATHER_AT_LOCATION` (aplica corrección por refracción empleando presión y temperatura estándar o las que estén registradas). Se utilizará la indicada por el cliente, ya sea la *standard* o la *weather_at_location* dependiendo de si se quiere con los valores del día específico o los estándares.
* **Devuelve:** `az` (azimut, `[0º, 360º)`) y `el` (elevación, `[-90º, +90º]`), ambos en grados.

> **Nota sobre ángulo paraláctico:** Para obtener el ángulo paraláctico si se sigue requiriendo, SuperNOVAS implementa `novas_epa(&frame, ra, dec)`.

### 4. Unidades de `xp`/`yp` comprobadas en `novas.h`

Como ya se indicó antes, ambas deben estar en miliarcosegundos siendo `xp` a lo largo del meridiano de Greenwich (`0º`) e `yp` del de `90º Oeste` o `270º Este`.

* Además: `|xp| < 1000 mas` y `|yp| < 1000 mas`.
* Tener cuidado si se cargan archivos IERS que los proporcionen en segundos de arco (″), ya que requieren multiplicar por 1000.0 antes de pasarlos a novas_make_frame.

### 5. Ejemplo numérico de referencia (`2026-10-28 19:12:00 UTC`)

A partir de los parámetros de orientación de la Tierra recogidos en `docs/contexto_proyecto.md` §9 para la sesión del `28/10/2026`:

| Fecha (`0h UTC`) | $x_p$ (`″`) | $y_p$ (`″`) | $\text{UT1} - \text{UTC}$ (`s`) |
| :--- | :---: | :---: | :---: |
| `2026-10-28` | $0{,}144251$ | $0{,}318440$ | $-0{,}0517904$ |
| `2026-10-29` | $0{,}142830$ | $0{,}318192$ | $-0{,}0526037$ |

Para una captura tomada a las **`19:12:00 UTC`** del `28/10/2026`, la fracción del día transcurrida desde las $0^{\text{h}}\text{ UTC}$ es:

$$f = \frac{19 + 12/60}{24} = \frac{19{,}2}{24} = 0{,}8$$

Aplicando la interpolación lineal y la conversión a `mas` ($\times 1000$) requerida por `novas_make_frame` (`novas.h`, línea `3059`):

* **Movimiento del polo en $X$:**
  $$x_p = 0{,}144251 + 0{,}8 \cdot (0{,}142830 - 0{,}144251) = 0{,}1431142'' \approx 0{,}143114'' \longrightarrow \mathbf{143{,}114\text{ mas}}$$
* **Movimiento del polo en $Y$:**
  $$y_p = 0{,}318440 + 0{,}8 \cdot (0{,}318192 - 0{,}318440) = 0{,}3182416'' \approx 0{,}318242'' \longrightarrow \mathbf{318{,}242\text{ mas}}$$
* **Diferencia rotacional $\text{UT1} - \text{UTC}$:**
  $$\text{UT1} - \text{UTC} = -0{,}0517904 + 0{,}8 \cdot (-0{,}0526037 - (-0{,}0517904)) = -0{,}05244104\text{ s} \approx \mathbf{-0{,}052441\text{ s}}$$
* **Segundos intercalares:** $\text{TAI} - \text{UTC} = \mathbf{37\text{ s}}$ (pasado en `novas_set_time`, `novas.h` línea `3027`).

---

### 6. Ubicación en la arquitectura (`libs/astrometria/`) y firma orientativa

* **\[Propuesta\]** El módulo reside en la librería CMake `astrometria` (`libs/astrometria/`), manteniendo la separación de responsabilidades respecto a `libs/dpot` (que conserva `pointing/horizon.h` únicamente para aproximaciones rápidas sin nutación, aberración ni refracción, como $\cos(\text{El})$ en la corrección de encoder):
  * Cabeceras públicas: `libs/astrometria/includes/astrometria/horizontal_solver.hpp`
  * Implementación: `libs/astrometria/sources/horizontal_solver.cpp`
* **\[Propuesta\]** Respetando las convenciones del proyecto (C++ portable sin excepciones `try/catch/throw`), toda la interfaz es `noexcept` y comunica errores mediante un `enum class` de estado explícito:

#### Código hecho por IA
```cpp
#pragma once

#include <chrono>
#include <cstdint>

namespace astrometria {

enum class Status : std::uint8_t {
    Ok = 0,
    InvalidTime,
    InvalidEopData,
    InvalidCoordinates,
    NovasError
};

struct EopSample {
    double mjd_utc = 0.0;       ///< MJD a las 0h UTC
    double xp_arcsec = 0.0;     ///< Movimiento del polo X [arcsec]
    double yp_arcsec = 0.0;     ///< Movimiento del polo Y [arcsec]
    double ut1_utc_sec = 0.0;   ///< UT1 - UTC [s]
    int leap_seconds = 37;      ///< TAI - UTC [s]
};

struct WeatherSample {
    bool available = false;            ///< false -> NOVAS_STANDARD_ATMOSPHERE
    double pressure_qfe_hpa = 1013.25; ///< Presión en estación (no QNH) [hPa/mbar]
    double temperature_c = 15.0;       ///< Temperatura en estación [°C]
    double humidity_pct = 50.0;        ///< Humedad relativa [%]
};

struct HorizontalCoords {
    double azimuth_deg = 0.0;   ///< Acimut topocéntrico observado [0, 360) deg (N=0, E=90)
    double elevation_deg = 0.0; ///< Elevación topocéntrica observada [-90, 90] deg
};

class HorizontalSolver {
public:
    HorizontalSolver(double lat_deg, double lon_deg, double height_m) noexcept;

    void setWeather(const WeatherSample& weather) noexcept;

    [[nodiscard]] Status prepareFrame(
        std::chrono::system_clock::time_point frame_time,
        const EopSample& eop_day0,
        const EopSample& eop_day1) noexcept;

    [[nodiscard]] Status catalogToHorizontal(
        double ra_icrs_deg,
        double dec_icrs_deg,
        HorizontalCoords& out_hor) const noexcept;
};

} // namespace astrometria
```

---

### 7. Verificación frente a `pointing/horizon.h` **[Propuesta]**

Dado que `libs/dpot` implementa una conversión geométrica rápida (`pointing/horizon.h`) sin precesión/nutación IAU, aberración anual/diurna ni refracción atmosférica, se empleará como referencia de sanidad geométrica y contraste físico en la prueba de integración `IT_AstrometriaVsDpot`:

1. **Escenario de entrada:**
   * Coordenadas de la estación extraídas de `pointing::sfelSite()` ($36{,}465258^\circ\text{ N}$, $-6{,}205305^\circ\text{ E}$, $98{,}2684\text{ m}$).
   * Estrellas de calibración de la sesión del `28/10/2026` (Polaris, Matar, Altair y FK5 1481) evaluadas en varios instantes `FrameTime` de la noche (incluyendo `2026-10-28 19:12:00 UTC`).
2. **Paso A — Sin atmósfera (`NOVAS_NO_ATMOSPHERE` vs. `horizon.h`):**
   * **Convenio de signos y cuadrantes:** $|\Delta\text{Az}| \ll 1^\circ$ (acimut medido desde el Norte hacia el Este, $[0^\circ, 360^\circ)$), descartando inversiones en la longitud oeste ($-6{,}205305^\circ$) o desfases de $180^\circ$.
   * **Diferencia física esperada:** la separación angular total $\Delta\theta$ debe situarse en el orden de **$20''$ a $45''$**, debida exclusivamente a la precesión/nutación desde J2000.0 hasta la fecha de observación y a la aberración estelar que SuperNOVAS modela y `horizon.h` omite.
3. **Paso B — Con refracción (`NOVAS_WEATHER_AT_LOCATION` / `NOVAS_STANDARD_ATMOSPHERE` vs. `horizon.h`):**
   * **Signo físico:** $\text{El}_{\text{NOVAS}} > \text{El}_{\text{dpot}}$ para toda estrella sobre el horizonte (la refracción siempre eleva la posición aparente).
   * **Magnitud esperada:** $\Delta\text{El} = \text{El}_{\text{NOVAS}} - \text{El}_{\text{dpot}}$ sigue la curva física de refracción (alrededor de $\sim 1'$ a elevaciones medias, aumentando progresivamente hacia elevaciones bajas y tendiendo a $0''$ cerca del cénit).

## Punto 3 del Issue 17

**Refracción atmosférica y datos meteorológicos**

Modelos de refracción en SuperNOVAS v1.8.0 (`novas.h`)

En `enum novas_refraction_model` (`novas.h`, líneas `1013–1040`), la API de SuperNOVAS v1.8.0 define las siguientes opciones ópticas aplicables en `novas_app_to_hor`:

* `NOVAS_NO_ATMOSPHERE` (`novas.h`, línea `1015`): no aplica corrección por refracción atmosférica.
* `NOVAS_STANDARD_ATMOSPHERE` (`novas.h`, línea `1020`): emplea un modelo atmosférico estándar, ignorando los datos meteorológicos locales del observador.
* `NOVAS_WEATHER_AT_LOCATION` (`novas.h`, línea `1024`): calcula la refracción óptica (`novas_optical_refraction()`) a partir de los parámetros meteorológicos registrados en `obs.on_surf`.
* `NOVAS_WAVE_REFRACTION` (`novas.h`, línea `1038`): modelo IAU/SOFA dependiente de longitud de onda ($550\text{ nm}$ por defecto) con las condiciones locales de `obs.on_surf`.

Criterio de aplicación meteorológica

1. **[Propuesta] Con datos meteorológicos reales (`28/10/2026`):** se seleccionará `NOVAS_WEATHER_AT_LOCATION`, alimentando `obs.on_surf` con los registros históricos del ROA correspondientes a la noche del `28/10/2026`:
   * **Presión barométrica en la estación (`QFE`):** medida directamente a la cota del observatorio ($98{,}2684\text{ m}$) en $\text{hPa}$ ($\text{mbar}$). **No se debe utilizar `QNH`** (presión reducida al nivel del mar habitual en partes METAR), ya que introduciría un sesgo sistemático en la densidad del aire local y en el ángulo de refracción.
   * **Temperatura ambiente:** medida en estación en grados Celsius ($^\circ\text{C}$), pasada en `make_observer_on_surface` (`novas.h`, línea `2787`).
   * **Humedad relativa:** medida en estación en porcentaje ($\%$), asignada explícitamente en `obs.on_surf.humidity` tras crear el observador (dado que `make_observer_on_surface` no incluye la humedad en su firma).
2. **[Propuesta] Respaldo en ausencia de datos reales:** mientras no estén disponibles o integrados los datos meteorológicos de la sesión del `28/10/2026`, se utilizará `NOVAS_STANDARD_ATMOSPHERE`.
3. **[SUPUESTO]** Se asume que el histórico meteorológico del ROA del `28/10/2026` proporciona presión local en estación (`QFE`), temperatura y humedad con resolución temporal suficiente para cubrir la sesión nocturna.

> **Fuente oficial del ROA:** <https://www2.roa.es/cgi-bin/meteosf.cgi>

En `novas_app_to_hor` se utiliza directamente la presión y temperatura debido a que la humedad tiene un efecto de variación menor a `1"`, pero es importante dejar marcadas las 3 puesto que caracterizan en su completitud el momento de la observación (en nuestro caso `28/10`).
