# Experimento: Validación astrométrica de SuperNOVAS v1.8.0 frente a `dpot::pointing::toHorizon`

**Fecha:** 14 de diciembre de 2026  
**Módulo:** `libs/astrometry` (`HorizontalSolver`)  
**Ejecutable de prueba:** `IT_AstrometryVsDpot` (`ctest -R IT_AstrometryVsDpot -V`)  
**Entorno de compilación:** Windows / MSYS2 `ucrt64` (GCC, Ninja, C++20, vcpkg `x64-mingw-ucrt-dynamic-release`)  

---

## 1. Objetivo

Verificar cuantitativamente la exactitud astrométrica y el rendimiento computacional de `degoras::astrometry::HorizontalSolver` (basado en SuperNOVAS v1.8.0) frente a la referencia clásica `dpot::pointing::toHorizon`, empleando marcas de tiempo reales de captura obtenidas en la estación SLR del Real Instituto y Observatorio de la Armada (SFEL).

---

## 2. Configuración experimental

* **Observador (SFEL, San Fernando):**
  * Latitud geodésica: $36{,}4653^\circ\text{ N}$ ($0{,}636439\text{ rad}$)
  * Longitud geodésica: $-6{,}2056^\circ\text{ E}$ ($-0{,}108308\text{ rad}$)
  * Altitud elipsoidal: $64{,}0\text{ m}$
* **Datos de entrada:**
  * Catálogo estelar: FK5 (`I_149A/catalog` e `I_175/fk5e.dat` en `libs/dpot/data/catalogs`).
  * Imágenes y marcas temporales: series reales del **28 de octubre de 2026** (`frame_times.csv` extraído mediante `dpot::io::captureTime()`).
  * Parámetros EOP IERS (28–29/10/2026): $x_p \in [0{,}182'', 0{,}180'']$, $y_p \in [0{,}311'', 0{,}312'']$, $\text{UT1}-\text{UTC} \in [+0{,}042\text{ s}, +0{,}041\text{ s}]$.
* **Criterios de aceptación:**
  1. **Paso A (Geometría celeste pura, presión $P = 0\text{ hPa}$):** La discrepancia frente a `dpot::pointing::toHorizon` debe mantenerse dentro de la cota teórica $|\Delta\text{Az}\cos\text{El}| \le 40''$ y $|\Delta\text{El}| \le 40''$, atribuible a nutación ($\le 17''$), aberración anual ($\le 20''$), movimiento del polo IERS y $\text{UT1}-\text{UTC}$.
  2. **Paso B (Refracción óptica estándar vs. vacío):** El desplazamiento en elevación $\Delta\text{El}_{\text{atm}} = \text{El}_{\text{std}} - \text{El}_{\text{sin atm}}$ debe ser estrictamente positivo y seguir la ley física de refracción atmosférica ($\Delta h \approx 58'' \cot h$).
  3. **Rendimiento:** El tiempo medio combinado (`prepareFrame` + `catalogToHorizontal`) debe situarse muy por debajo del presupuesto de $1\text{ ms}$ ($1000\text{ }\mu\text{s}$) por fotograma.

---

## 3. Resultados obtenidos

### 3.1. Tabla comparativa por estrella (Sesión 28/10/2026)

| Estrella | UTC (`frame_times`) | Az `dpot` (°) | El `dpot` (°) | Az SN std (°) | El SN std (°) | $\Delta\text{Az}\cos\text{El}$ sin atm ($''$) | $\Delta\text{El}$ sin atm ($''$) | $\Delta\text{El}_{\text{atm}}$ ($''$) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Polaris** ($\alpha$ UMi) | `2026-10-28T18:36:49.000Z` | 0.771659 | 36.390009 | 0.769240 | 36.407376 | -7.01 | -15.37 | +77.90 |
| **Matar** ($\eta$ Peg) | `2026-10-28T19:24:41.000Z` | 105.657390 | 73.083743 | 105.642148 | 73.088594 | -15.97 | -0.01 | +17.48 |
| **Altair** ($\alpha$ Aql) | `2026-10-28T19:18:04.000Z` | 222.070661 | 55.759178 | 222.073193 | 55.770422 | +5.13 | +1.32 | +39.16 |
| **FK5 1481** | `2026-10-28T19:30:04.000Z` | 256.402854 | 45.513309 | 256.406404 | 45.527282 | +8.96 | -6.18 | +56.48 |

### 3.2. Rendimiento computacional
* **Estrellas evaluadas:** 4 (con recomputación completa de marco por muestra).
* **Tiempo medio por fotograma (`prepareFrame` + `catalogToHorizontal`):** **`3,67 µs`** (`0,0037 ms`).
* **Tiempo total de ejecución de `IT_AstrometryVsDpot` (incluyendo carga de catálogo FK5 y escaneo de disco):** `0,21 s`.

---

## 4. Análisis y conclusiones

1. **Coherencia geométrica (Paso A):** Las diferencias sin atmósfera se sitúan entre $-15{,}97''$ y $+8{,}96''$ en acimut proyectado ($\Delta\text{Az}\cos\text{El}$) y entre $-15{,}37''$ y $+1{,}32''$ en elevación, confirmando que el modelo analítico `NOVAS_REDUCED_ACCURACY` de SuperNOVAS concuerda con `dpot` dentro de los márgenes físicos esperados por precesión/nutación IAU, aberración anual y parámetros EOP del IERS.
2. **Validación de la refracción atmosférica (Paso B):** El incremento en elevación por refracción óptica reproduce con fidelidad la dependencia teórica con la distancia cenital: desde $+17{,}48''$ cerca del cenit (**Matar**, $\text{El} = 73{,}08^\circ$) hasta $+77{,}90''$ a menor altura (**Polaris**, $\text{El} = 36{,}39^\circ$). Esto corrige de raíz el sesgo sistemático que presentaba el pipeline anterior al carecer de modelo atmosférico.
3. **Viabilidad en tiempo real:** Con un coste de **$3{,}67\text{ }\mu\text{s}$** por fotograma, el solver consume menos del **$0{,}4\,\%$** de un presupuesto de $1\text{ ms}$, dejando margen amplio para la detección de estrellas y el *plate solving* dentro del lazo de control del telescopio.

---

## Actualización (15/12/2026) — Validación de `PlateSolver` y encadenamiento WCS $\rightarrow$ Horizonte

* **Suite unitaria (`UT_PlateSolver`):**
  * **Gestión de catálogos:** `PlateSolver::open` devuelve `AstroStatus::BadInput` ante ruta vacía y `AstroStatus::NoDatabase` si no encuentra los ficheros `d80_*.1476`.
  * **Geometría WCS gnomónica (sensor RASA $3008 \times 3008\text{ px}$, FOV vertical $2{,}25^\circ$):** escala de placa verificada en $2{,}6928''/\text{px}$ y error de ida y vuelta `skyToFrame` $\leftrightarrow$ `frameToSky` inferior a $0{,}001''$.
  * **Encadenamiento con `HorizontalSolver`:** proyección del centro óptico de Altair (`2026-10-28 19:18:04 UTC`, SFEL) validada en $\text{Az} \in (220^\circ, 224^\circ)$ y $\text{El} \in (54^\circ, 57^\circ)$.
* **Suite de integración (`IT_PlateSolver`):**
  * Implementada y enlazada con `dpot::io::loadFrame` (`io/png_io.h`). En entornos sin el catálogo binario ASTAP `d80` en disco (`ASTAP_DATABASE_DIR` vacío), CTest registra la prueba como `Skipped` (código de retorno `77`) sin bloquear la ejecución de la batería completa (`19` tests totales: `16` `Passed`, `3` `Skipped`).