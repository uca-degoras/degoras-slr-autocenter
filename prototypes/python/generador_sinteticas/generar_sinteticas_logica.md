   # Lógica interna y modelo físico de `generar_sinteticas.py`

   Este documento describe cómo construye cada fotograma sintético [generar_sinteticas.py](file:///s:/workspace/degoras-slr-autocenter/prototypes/python/generar_sinteticas.py) y por qué cada etapa replica las propiedades de las cámaras del proyecto (`RASA-8 + ASI2600MM Pro` y `SFEL-RX600 + ASI585MC Pro`).

   ---

   ## 1. Convenciones de coordenadas y unidades

   - **Píxeles**: base `0`, `x` crece hacia la derecha (`0..width-1`), `y` crece hacia abajo (`0..height-1`). El centro del píxel superior izquierdo es `(0, 0)` (coherente con `dpot` y NumPy `img[y, x]`).
   - **Ángulos**: en CLI se pasan en grados en el sistema de imagen (`0°` = `+x`, `90°` = `+y` hacia abajo); internamente se pasan a radianes.
   - **Unidades de señal**: cuentas **ADU** en 8 bits (`0..255`). Todos los cálculos acumulados se realizan en coma flotante (`float32`) antes de añadir ruido y cuantizar a `uint8`.

   ---

   ## 2. Flujo de generación por serie y fotograma

   ```
   Parámetros cámara + RNG(seed)
      │
      ├─► Geometría fija de la serie:
      │      • Máscara del diafragma (si camera == 585MC y not --no-field-stop)
      │      • Posiciones y amplitudes de estrellas (y saturación de id=0 si --saturate)
      │      • Posición inicial del satélite y ángulo del trazo estelar
      │      • Posición base de la punta del haz y ángulo base del eje
      │
      └─► Bucle por cada fotograma idx = 0 .. num_frames - 1:
            1. objects_layer = zeros(h, w)
            2. Sumar estrellas (puntuales o con trazo) a objects_layer
            3. Sumar satélite en (sat_x0 + idx*vx, sat_y0 + idx*vy) a objects_layer
            4. laser_layer = zeros(h, w)
            5. Si --laser-beam y random() <= --beam-prob:
                  • Aplicar jitter gaussiano a tip_x, tip_y y ángulo
                  • Pintar cono (render_laser_cone) o línea (render_laser_line) en laser_layer
            6. Combinación óptica según sensor:
                  • RASA  -> combined = sky_bg + objects_layer + laser_layer
                  • 585MC -> combined = apply_bayer_rggb(sky_bg, objects_layer, laser_layer, dark_level, field_mask)
            7. Ruido físico:
                  • Shot noise: Poisson(max(0, combined))
                  • Ruido de lectura: + Normal(0, read_noise)
            8. Cuantización RAW8: clip(round(noisy), 0, 255) -> uint8
            9. Guardar <prefijo>_NNNN.PNG, <prefijo>_NNNN.PNG.txt y añadir entrada en ground_truth.json
   ```

   ---

   ## 3. Escala óptica, seeing y PSF (`main`)

   A partir de `--seeing` (por defecto `2.7"`) y la escala calibrada del perfil (`1.932 "/px` en `RASA`, `0.0758 "/px` en `585MC`):

   $$\text{FWHM}_{\text{px}} = \frac{\text{seeing}}{\text{scale\_arcsec}}, \qquad \sigma = \frac{\text{FWHM}_{\text{px}}}{2\sqrt{2\ln 2}} \approx \frac{\text{FWHM}_{\text{px}}}{2.35482}$$

   - En la `RASA`, `2.7"` equivale a `~1.40 px` FWHM ($\sigma \approx 0.59\text{ px}$): fuente **submuestreada**.
   - En la `585MC`, `2.7"` equivale a `~35.62 px` FWHM ($\sigma \approx 15.13\text{ px}$): fuente **muy sobremuestreada**.

   ---

   ## 4. Fuentes gaussianas puntuales y en trazo (`render_gaussian_source`)

   Tanto las estrellas como el satélite se modelan como perfiles gaussianos 2D:

   $$I(x, y) = A \exp\left(-\frac{(x - x_0)^2 + (y - y_0)^2}{2\sigma^2}\right)$$

   ### 4.1 Optimización por ventana
   Para no operar sobre toda la imagen, solo se evalúa una submatriz centrada en `(x0, y0)` de semiancho:

   $$\text{radius} = \left\lceil 4.5\sigma + \frac{1}{2}\sqrt{\Delta x^2 + \Delta y^2} \right\rceil$$

   Las mallas `xx` e `yy` se crean como vectores 1D con *broadcasting* (`np.arange(...)[None, :]` y `[:, None]`) en `float32`.

   ### 4.2 Simulación de trazo lineal (estrellas y satélite)
   Cuando `trail_dx != 0` o `trail_dy != 0`:
   - Se calcula el número de muestras a lo largo del segmento: `steps = max(1, ceil(2 * hypot(trail_dx, trail_dy)))` (paso de $\le 0.5\text{ px}$ para evitar nodos discretos).
   - Se evalúan `steps` gaussianas centradas en $(x_0 + t\cdot\Delta x,\ y_0 + t\cdot\Delta y)$ con $t \in [-0.5, 0.5]$.
   - La amplitud de cada paso se divide por `steps` (`amp_step = amplitude / len(ts)`), de modo que el **flujo total integrado se conserva** y el pico de brillo cae cuando el objeto se mueve rápido durante la exposición.
   - Para el satélite se usa `trail = (vx * 0.5, vy * 0.5)` porque el tiempo de exposición (`100 ms`) es menor que el periodo real entre fotogramas (`~240–286 ms`).

   ### 4.3 Amplitudes, SNR con ruido de fondo y saturación
   - Ruido total de fondo (shot noise del cielo + ruido de lectura en cuadratura):
     $$\sigma_{\text{fondo}} = \sqrt{\text{bg\_level} + \sigma_{\text{lectura}}^2}$$
     donde `bg_level = max(brightness, sky_bg)` en `585MC` y `max(0, sky_bg)` en `RASA` (`~4.27 ADU` en `RASA` con cielo `12`, `~7.16 ADU` en `585MC` con cielo `45`).
   - Estrellas normales: `rng.uniform(8.0, 65.0) * read_noise` (`20..162.5 ADU` sobre el fondo).
   - Con `--saturate`: la estrella `0` recibe `255 * 1.4 = 357 ADU` para garantizar saturación en `255` en varios píxeles centrales sin destruir la pendiente exterior. En `ground_truth.json` se marca `"saturated": true` si `sky_bg + star_amp >= 255`.
   - Satélite: `amplitude = satellite_snr * bg_noise` (SNR pico nominal respecto al ruido total del fondo).
   - Haz láser: `beam_amp = laser_snr * bg_noise * laser_gain_factor` (en `585MC`, `laser_gain_factor = 0.25`, por lo que `ground_truth.json` guarda el `peak_snr` efectivo `laser_snr * 0.25`).

   ---

   ## 5. Modelo del haz láser

   ### 5.1 Haz cónico en perspectiva (`render_laser_cone`, por defecto en `RASA`)
   En el apuntador de campo amplio (`RASA-8`), el emisor láser está desplazado respecto al eje óptico del telescopio. Por proyección perspectiva, la retrodispersión Rayleigh entra ancha y tenue desde un borde de la imagen y converge hacia un vértice brillante (`tip_x, tip_y`) en la dirección de apuntado.

   1. **Geometría de ejes**:
      Dado el ángulo $\theta$ (de la punta hacia el borde de entrada), el vector unitario del eje es $\mathbf{u} = (\cos\theta, \sin\theta)$ y su normal $\mathbf{n} = (-\sin\theta, \cos\theta)$.
      `ray_exit_distance` calcula la distancia $s_{\text{exit}}$ hasta cortar el borde del sensor y `clip_ray_to_field_stop` la recorta también contra el círculo del diafragma cuando está activo (`585MC` sin `--no-field-stop`), obteniendo los extremos visibles (`tip_x, tip_y` y `base_x, base_y`). Se construye una **caja delimitadora ajustada** alrededor del cono para no procesar la imagen entera.

   2. **Coordenadas locales en el cono**:
      Para cada píxel `(x, y)` dentro de la caja:
      $$s = (x - x_{\text{tip}})u_x + (y - y_{\text{tip}})u_y, \qquad d = |(x - x_{\text{tip}})n_x + (y - y_{\text{tip}})n_y|$$
      - $s$ es la distancia longitudinal desde la punta hacia la base ($s < 0$ está por delante de la punta).
      - $d$ es la distancia perpendicular al eje.

   3. **Expansión lineal de anchura**:
      $$\sigma(s) = \sigma_{\text{tip}} + \text{spread} \cdot \max(0, s)$$
      Con `spread = 0.24` (por defecto), el FWHM crece $\approx 2.355 \times 0.24 \approx 0.57\text{ px}$ por píxel, muy próximo al `0.60 px/px` medido en `LAGEOS2`. El radio mínimo en la punta es `sigma_tip = max(1.8, min(w, h) * 0.0012, sigma * 0.8)`.

   4. **Perfil longitudinal y punta continua**:
      $$\text{rise}(s) = \frac{1}{1 + \exp\left(-\frac{s}{s_{\text{rise}}}\right)}, \qquad s_{\text{rise}} = \max(1.5,\ 0.75\,\sigma_{\text{tip}})$$
      La sigmoide garantiza una transición continua en $s = 0$ sin muescas oscuras. A partir de la punta, la amplitud sobre el eje decae inversamente con la anchura ($\propto 1/\sigma(s)$), conservando aproximadamente el flujo por unidad de longitud:
      $$I_{\text{long}}(s) = A_{\text{beam}} \cdot \frac{\text{norm\_factor}}{\sigma(s)} \cdot \text{rise}(s)$$

   5. **Perfil transversal**:
      $$u = \frac{d}{\sigma(s)}, \qquad P_\perp(d, s) = \exp\left(-0.5\,u^{2.4}\right)\left[1 - h(s)\exp\left(-0.5\left(\frac{u}{0.52}\right)^2\right)\right]$$
      donde $h(s)$ crece suavemente de `0` en la punta a `0.22` en la zona ancha (`broadness`). Esto reproduce un núcleo casi gaussiano en la punta y un perfil ligeramente plano/hueco (bordes algo más brillantes que el centro) en la base del cono, como el observado en los cortes transversales de `LAGEOS2`.

   ### 5.2 Haz rectilíneo (`render_laser_line`, por defecto en `585MC`)
   En el campo estrecho del receptor (`4.85' × 2.73'`), la perspectiva cónica es imperceptible en unos pocos minutos de arco. Se dibuja un segmento desde `(x1, y1)` hasta `(tip_x, tip_y)` usando la distancia mínima punto-segmento $d_{\perp}$ con perfil gaussiano transversal $\exp(-d_\perp^2 / (2\sigma_{\text{line}}^2))$ y $\sigma_{\text{line}} = \max(1.8, 0.4\,\sigma)$, restringido a su caja delimitadora. Cuando el diafragma de campo está activo, `clip_ray_to_field_stop` recorta el segmento `[0, seg_len]` al círculo `(cx, cy, radius)` antes de renderizar y guardar `ground_truth.json` (si el rayo queda completamente fuera del círculo, `laser_beam` se guarda como `null`).

   ### 5.3 Variación entre semillas y fotogramas
   - Si no se fijan `--beam-tip` ni `--beam-angle`, ambos se sortean con `rng` al inicio de la serie.
   - En cada fotograma, si `--laser-beam` está activo y `rng.random() <= --beam-prob`, se añade una pequeña perturbación gaussiana de posición (`--beam-jitter`) y ángulo (`σ = 0.35°`).

   ---

   ## 6. Diafragma de campo y mosaico Bayer RGGB (`585MC`)

   ### 6.1 Diafragma de campo (`make_field_stop_mask`)
   En la cámara receptora `ASI585MC Pro`, la óptica ilumina un círculo desplazado respecto al centro geométrico del sensor dejando las esquinas oscuras:
   - Centro: `cx = 0.5125 * width`, `cy = 0.5278 * height` (en `3840×2160` equivale a un desplazamiento de `(+48, +60)` px).
   - Radio: `radius = 0.344 * width` (`~1321 px` en `3840×2160`, y mantiene esquinas oscuras incluso en recortes cuadrados como `512×512` para que `dpot::detection::fieldMask` funcione).
   - Borde suave mediante sigmoide con anchura `max(2.0, 0.012 * radius)`.

   ### 6.2 Mosaico Bayer (`apply_bayer_rggb`)
   ASICap guarda la `585MC` como PNG de un solo canal en bruto (`Raw Format = ON`, `Debayer Type = RGGB`):
   - Fila par: `R` en columna par (`[0::2, 0::2]`), `G` en columna impar (`[0::2, 1::2]`).
   - Fila impar: `G` en columna par (`[1::2, 0::2]`), `B` en columna impar (`[1::2, 1::2]`).

   Composición física por canal:
   1. **Nivel oscuro fuera del diafragma**: `dark_level = profile["brightness"]` (`3` ADU).
   2. **Fondo de cielo con balance de color**: dentro del diafragma el cielo se escala por `(1.06, 1.00, 1.48)` para `(R, G, B)`. Esto produce un factor $k = \text{mediana}(G) / \text{mediana}((R+B)/2) \approx 0.79$, coherente con las capturas reales de `Rx` y necesario para ejercitar el cálculo de `k` en `dpot::detection::greenExcess`.
   3. **Estrellas y satélite (luz blanca)**: se suman por igual a `R`, `G` y `B` dentro del diafragma.
   4. **Láser verde (532 nm)**: entra al `100 %` en los píxeles `G` y con solo un `5 %` de fuga en los píxeles `R` y `B` (`0.05 * laser_masked`).

   ---

   ## 7. Modelo de ruido y cuantización

   En cada píxel final sin cuantizar `combined`:
   1. **Ruido fotónico (*shot noise*)**: `rng.poisson(np.clip(combined, 0.0, None))`. Su varianza crece con la intensidad de la señal (cielo, haz y estrellas brillantes).
   2. **Ruido de lectura electrónico**: `+ rng.normal(0.0, read_noise)` con `read_noise = 2.5 ADU`.
   3. **Cuantización RAW8**: `np.clip(np.rint(noisy), 0, 255).astype(np.uint8)`. Todos los píxeles que alcanzan `255` se contabilizan en `saturated_pixels` dentro de `ground_truth.json`.
