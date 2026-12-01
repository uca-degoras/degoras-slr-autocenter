# Contrato de calibración por cámara (`calibration`)

**Estado:** borrador (2026-12-1) · **Autor del diseño:** Juan (equipo de imagen y apuntado) · **Revisores:** Manulo y Adriana
**Issue:** «Contrato de calibración por cámara» (`docs/plan-issues.md` §3), milestone *Fase 1 – Contratos*.
**Requisitos que cubre:** `docs/contexto_proyecto.md` §2 (tabla de telescopios y cámaras y sus consecuencias) y §8.3.
**Depende de:** el contrato de la fuente de fotogramas (`docs/diseno/fuente_fotogramas.md`: `camera_id`, recorte `StartX/StartY`, volteo de adquisición) y de la adopción de `dpot` (issue 8; `libs/dpot/`, PR #6).
**Comprobación numérica:** los ejemplos de §2.3 y la tabla de §9 se han calculado **compilando y ejecutando** `pointing::frameToMount` de `libs/dpot` (ucrt64, sin modificar `dpot`), y dos de ellos se han repetido a mano. La cota de la aproximación plana de §8.4 se ha comprobado contra la fórmula esférica exacta. Los programas de comprobación no están en el repo.
**Revisión del 2026-11-24:** pasan a **[Decidido]** el umbral de 85° (como SUPUESTO hasta que responda el ROA), `Bin ≠ 1` y color/monocromo incoherente como `Mismatch`, `frame_center` como referencia en modo `Missing` con la referencia usada siempre indicada en la salida, y el diafragma como valor medido con fuente. Se añade el test 13 y se comprueba la aproximación plana de §8.4.

## Cómo leer este documento

Cada decisión lleva una etiqueta, con el mismo criterio que `fuente_fotogramas.md`:

- **[Decidido]**: lo ha decidido Juan de forma explícita.
- **SUPUESTO**: depende de algo no confirmado por el ROA o no comprobado en el entorno. Se resuelve con la pregunta o la prueba indicada.

Todo el pseudocódigo es C++20 sin implementación y no se ha compilado. Los nombres son provisionales. Las magnitudes angulares se dan en arcsec, salvo el giro (grados) y los ángulos de elevación (grados en el JSON, radianes en `dpot`).

---

## 1. Propósito y responsabilidades

`calibration` convierte un desvío en píxeles de la imagen en un desvío en el cielo, en los ejes de la montura, con la geometría de **cada cámara**. Es una capa sin Qt (§8.3 del contexto) que **envuelve** el `pointing::CameraModel` de `dpot` y le añade lo que le falta.

**Responsabilidades de `calibration`**

1. Cargar y validar un fichero JSON con la calibración de cada cámara, sin excepciones (§10).
2. Enlazar la calibración con una serie concreta (`camera_id`, tamaño, recorte, volteo, factor de reducción) y decidir si **se pueden publicar arcsec** (§12).
3. Resolver los puntos de referencia y convertirlos a los píxeles del fotograma (§4, §5, §6).
4. Convertir (centroide − referencia) a (dAz·cos El, dEl) y, si se conoce la elevación, a dAz (§2, §8).
5. Calcular la cota de incertidumbre de la calibración (§9). No se publica por fotograma.

**Fuera de `calibration`**

- Medir el centroide (es del núcleo), leer los `.txt` de ASICap o decidir el `camera_id` (es de `frame_source`; `calibration` solo lo recibe).
- Calcular la elevación (es de la astrometría, §8) y ajustar el modelo de apuntado TPOINT (`tpointPair` queda sin usar).
- Ajustar el diafragma (`fitFieldStop` es una herramienta aparte, §7).
- Aplicar volteo, recorte o reducción de resolución a la imagen (lo hace el preprocesado; `calibration` solo ajusta los **números** a lo que se hizo).

---

## 2. Convención de ejes y de giro

### 2.1 Qué dice el ROA (§2 del contexto) y qué hace `dpot`

El ROA define el giro como **el ángulo de la cruz Az/El de la montura vista en la imagen, positivo en sentido antihorario, con un valor fijo por cámara**. Los ejes de la imagen son x = +Az y arriba = +El en las dos cámaras, y la fila de píxel crece hacia −El (signo invertido en y). `CameraModel` de `dpot` lo documenta igual (`rollDeg`: *«the image's +Az axis turned this much counter-clockwise»*) y `frameToMount` lo implementa.

**Verificación [Decidido].** El código coincide con lo que dice el §2:
- Con giro +1,0° (receptor), +El se inclina 1° hacia la izquierda; con −0,76° (RASA), 0,76° hacia la derecha.
- Control independiente: el desvío de la estrella de Matar en SFEL que da la documentación del ROA (Az·cos El −18″, El −40″, respecto al centro de la imagen) sale con `frameToMount` como **−18,12″ y −39,72″** (§2.3).

### 2.2 Fórmula px → (dAz·cos El, dEl) → dAz **[Decidido]**

Coordenadas del fotograma: base 0, x a la derecha, y hacia abajo, centro del píxel superior izquierdo en (0,0) (convención de `dpot`). El desvío es **objeto − referencia** (pendiente de confirmar con el ROA qué espera su bucle de control, pregunta 1 de §16).

```
entrada: (x, y)      centroide, en píxeles del fotograma
         (xr, yr)    punto de referencia elegido, en píxeles del fotograma (§4)
         c           calibración ya enlazada con la serie (§12): escala, giro r, mirrored
         El          elevación (opcional, §8)

dx = x - xr ;  dy = y - yr                       # dy > 0 = hacia abajo = hacia -El
ux = (c.mirrored ? -dx : dx) * c.escala          # a lo largo de +Az de la imagen
uy = -dy * c.escala                              # arriba de la imagen = +El
dAzCosEl =  ux*cos(r) + uy*sin(r)                # arcsec; ángulo real sobre el cielo
dEl      = -ux*sin(r) + uy*cos(r)                # arcsec
dAz      = dAzCosEl / cos(El)                    # solo si El es conocida y está por debajo del umbral (§8)
```

`calibration` llama a `pointing::frameToMount(modelo, dx, dy)` con `(dx, dy)` = centroide − referencia **[Decidido]**. No usa `starOffset`, que solo conoce un punto (`axisX/axisY`), ni construye un `CameraModel` por punto de referencia.

### 2.3 Ejemplos numéricos comprobados contra `frameToMount`

Valores de `rasaCamera()` y `sfelReceiverCamera()` (que en los tests sirven de oráculo, §14): SFEL, 0,0758″/px, giro +1,0°, eje (1919,5; 1079,5); RASA, 1,932″/px, giro −0,76°, eje (3123,5; 2087,5).

| Caso | dAz·cos El (″) | dEl (″) |
|---|---|---|
| SFEL, 100 px a la derecha del centro | +7,579 | −0,132 |
| SFEL, 100 px hacia arriba (dy = −100) | +0,132 | +7,579 |
| **SFEL**, centroide (2000,0; 1000,0) respecto al centro de imagen | **+6,206** | **+5,919** |
| SFEL, el mismo centroide respecto al diafragma (1964,5; 1159,7) | +2,902 | +12,057 |
| SFEL, estrella de Matar, media de la sesión (1689,6; 1607,6), respecto al centro | −18,122 | −39,720 |
| RASA, 100 px a la derecha del centro | +193,183 | +2,563 |
| RASA, 100 px hacia arriba (dy = −100) | −2,563 | +193,183 |
| **RASA**, centroide (3500,0; 2000,0) respecto al centro de imagen | **+725,092** | **+178,683** |

La segunda fila de cada cámara muestra el efecto del giro: una subida de 100 px hacia arriba en la imagen aporta un poco de Az (+0,132″ en SFEL con +1°, −2,563″ en RASA con −0,76°), porque la cruz Az/El está girada respecto a la imagen.

**Comprobación a mano de los dos casos en negrita.**
- SFEL: dx = 80,5 px, dy = −79,5 px → ux = 6,1019″, uy = 6,0261″. Con cos 1° = 0,999848 y sin 1° = 0,017452: dAz·cos El = 6,1019·0,999848 + 6,0261·0,017452 = 6,206″ y dEl = −6,1019·0,017452 + 6,0261·0,999848 = 5,919″.
- RASA: dx = 376,5 px, dy = −87,5 px → ux = 727,38″, uy = 169,05″. Con cos(−0,76°) = 0,999912 y sin(−0,76°) = −0,013264: dAz·cos El = 727,38·0,999912 − 169,05·0,013264 = 725,09″ y dEl = 727,38·0,013264 + 169,05·0,999912 = 178,68″.

**Conversión a dAz** (mismos desvíos de las filas en negrita; `dAz = dAz·cos El / cos El`):

| Elevación | cos El | SFEL dAz (″) | RASA dAz (″) |
|---|---|---|---|
| 45° | 0,70711 | +8,777 | +1025,43 |
| 85° | 0,08716 | +71,208 | +8319,49 |
| 89,5° | 0,00873 | +711,180 | +83090,44 |

---

## 3. Parámetros de cada cámara

Cada parámetro está ligado a la fila de la tabla de §2 del contexto de la que procede, con su incertidumbre y su estado. **Estado** (`status`): `confirmed` (lo da el ROA), `measured` (medido, con su fuente y su dispersión), `assumed` (SUPUESTO nuestro), `pending` (declarado pero por confirmar) y `unknown` (sin valor, no usable) **[Decidido]**.

| Parámetro | RASA-8 + ASI2600MM Pro (`ASI2600MM`) | SFEL-RX600 + ASI585MC Pro (`ASI585MC`) | Fila de §2 | Estado |
|---|---|---|---|---|
| Tamaño del sensor | 6248 × 4176 px | 3840 × 2160 px | Cámara | `confirmed` |
| Píxel (informativo) | 3,76 µm | 2,9 µm | Cámara | `confirmed` |
| Escala `arcsec_per_px` | 1,932″/px | **0,0758″/px, σ = 0,0003** | Escala | RASA `confirmed` (plate solving), **σ desconocida (SUPUESTO)**; SFEL `confirmed` (parejas Gaia DR3) |
| Giro `roll_deg` | **−0,76°, σ = 0,09°** | **+1,0°, σ = 0,2°** | Giro respecto a la montura | `confirmed`, valor fijo por cámara (respuesta de Ángel, 18/11; el de la RASA depende algo de la elevación, −0,6° a −0,8°, y no se modela) |
| `mirrored` | `false` | `false` | Paridad: normal, sin espejo | `confirmed` |
| `acquisition_flip` esperado | `horizontal` (`Flip = Horizon`) | `none` (`Flip = None`) | §3 (Flip) | `confirmed` en el `.txt` |
| Ejes de imagen | x = +Az, arriba = +El | x = +Az, arriba = +El | Ejes de imagen | `confirmed`, **con el volteo esperado** |
| Eje del telescopio | Centro del sensor | **Desconocido** (píxel del C-SPAD) | Eje del telescopio | RASA `confirmed`; SFEL `unknown` |
| Patrón Bayer | Ninguno (monocroma, `Debayer Type = NONE`) | `RGGB` | Cámara | RASA `confirmed`; SFEL **`pending`** (el `.txt` dice RGGB; falta la prueba de subplanos, §9 del contexto) |

Notas:
- La σ de ±0,0003 del contexto es una **incertidumbre**, no la escala (el §2 del contexto lo aclara). Que sea 1σ queda pendiente de confirmar (pregunta 2 de §16).
- Los ±0,09° y ±0,2° se leen como incertidumbres del giro de cada cámara; que sean 1σ también es SUPUESTO (pregunta 2 de §16).
- Con RAW8 y todo el material en Bin 1, la calibración se entiende **para Bin 1**. Ángel cree que la calibración también se hizo sin agrupar y lo revisará (§2 del contexto); queda aplazado (§16, internas).

---

## 4. Puntos de referencia

### 4.1 Decisión **[Decidido]**

El punto de referencia es **configurable** (§2 del contexto: el centro de imagen ≠ el eje del receptor ≠ el centro del diafragma). La calibración tiene un diccionario `reference_points` y un `default_reference`.

| Nombre | Dónde está | Coordenadas | Estado |
|---|---|---|---|
| `sensor_center` (por defecto) | Derivado, **no se guarda en el JSON** | `((W − 1)/2, (H − 1)/2)` en píxeles de sensor, con W y H del tamaño del sensor | `confirmed` en la RASA; en SFEL es solo el valor por defecto, no el eje del telescopio |
| `field_stop` | JSON, SFEL | Medido, con su fuente (ejemplo: (1964,5; 1159,7) en la sesión de Matar, 28/10/2026) | `measured` |
| `receiver_axis` | JSON, SFEL | Sin coordenadas | **`unknown`, no usable** |
| Punto manual de la GUI | No se guarda | Va en la configuración de la ejecución | — |

- **Convención del píxel [Decidido].** `((W − 1)/2, (H − 1)/2)` con (0,0) en el centro del píxel superior izquierdo. Es la de `dpot` (`sfelReceiverCamera()` usa `(3840 − 1)/2` y `(2160 − 1)/2`) y la de `fuente_fotogramas.md`. El centro se calcula del tamaño del sensor y no se guarda, para que nunca contradiga a `sensor.width_px/height_px`.
- **«Centro de imagen» es el del sensor, llevado al fotograma [Decidido].** Con un recorte, el centro del fotograma deja de coincidir con el eje de la RASA (§2 del contexto). Sin recorte son el mismo punto.
- **`receiver_axis` con `status: "unknown"`** (§2 del contexto: el píxel del C-SPAD se desconoce). Elegirlo como referencia es un error de configuración: el enlace falla con un mensaje claro (§12).
- **`field_stop` es un punto medido y variable [Decidido].** El §2 da un desplazamiento de (+45…+53, +41…+80) px respecto al centro, es decir, hasta ~40 px en y (~3″ en SFEL, a 0,0758″/px) de dispersión entre sesiones. El JSON lo guarda como **un valor con su fuente y fecha**, no como constante; la causa de la dispersión es una pregunta al ROA (pregunta 4 de §16).

### 4.2 Nombres reservados y `frame_center` **[Decidido]**

`sensor_center` y `frame_center` son nombres **reservados** y derivados: el JSON no puede definirlos (error de validación, §10). `frame_center` es el centro del fotograma `((w − 1)/2, (h − 1)/2)` con w y h del fotograma entregado, y está disponible para quien quiera el centro de un recorte (por ejemplo, un recorte centrado sobre el objetivo). No es el por defecto.

### 4.3 La salida dice qué referencia se usó **[Decidido]**

El resultado incluye siempre el **nombre** de la referencia y sus **coordenadas en píxeles del fotograma** (después de recorte y reducción), de modo que el ROA nunca tenga que adivinar respecto a qué se mide. El formato exacto es de la issue «Contrato de salida».

---

## 5. Recorte `StartX/StartY` y volteo de adquisición

### 5.1 Recorte **[Decidido]**

Todos los puntos del JSON se guardan en **píxeles de sensor completo**. Al enlazar con una serie, el recorte se aplica al punto:

```
p_fotograma = p_sensor - (StartX, StartY)            # enteros, exacto
```

- Si el punto cae **fuera** del fotograma (x < 0, x > w − 1, y < 0 o y > h − 1), el enlace avisa (`warnings`) con el nombre del punto y su posición. Un punto fuera es utilizable matemáticamente, pero el operador debe saberlo. [Decidido]: no es un error, porque una referencia fuera de un recorte pequeño es legítima (centro del sensor con el recorte en una esquina).
- Con el recorte, `sensor_center` pasa a `((W − 1)/2 − StartX, (H − 1)/2 − StartY)`, y puede quedar fuera.
- Los recortes se comprueban además con las reglas de `fuente_fotogramas.md` §3 («Con recorte»): `roi_start_x + width ≤ ancho del sensor` y lo mismo en y.

### 5.2 Recorte con volteo **[Decidido]**

Con un recorte **y** un volteo de adquisición distinto de `none`, **no se publican arcsec**. Razón: no se sabe si `StartX/StartY` están en coordenadas del sensor antes o después del volteo, y el material actual es todo de sensor completo, así que no se ha podido comprobar. Esto afecta a un recorte de la RASA (volteo `horizontal`); la SFEL no se ve afectada (volteo `none`). Se publica el desvío en píxeles y el estado dice por qué (`calibration_mismatch`, §12). Queda aplazado (§16, internas).

### 5.3 `acquisition_flip` y `mirrored` son campos distintos **[Decidido]**

| Campo | Qué describe | RASA | SFEL |
|---|---|---|---|
| `acquisition_flip` | Cómo guardó la imagen la cámara (el «Flip» del `.txt`, ya recogido en `SeriesInfo::acquisition_flip`) | `horizontal` | `none` |
| `mirrored` | Si, **en la imagen guardada**, x crece contra el acimut | `false` | `false` |

No se derivan uno del otro: el segundo es la geometría óptica después del primero. Con el volteo esperado, las dos cámaras tienen x = +Az (§2 del contexto). La calibración **declara el volteo que espera** (D10 de `fuente_fotogramas.md`).

**Si un fotograma llega con otro volteo [Decidido, por la decisión 11]:** la calibración deja de valer (el signo de x y del giro cambian). `calibration` **retiene los arcsec** y publica solo píxeles con el estado `calibration_mismatch`. No se compensa automáticamente. Razón: el §5 del contexto dice que DegorasASI es configurable y puede cambiar el volteo; un error de signo silencioso es peor que no publicar el valor. La compensación automática queda para más adelante (§16, internas).

---

## 6. Reducción de resolución por un factor k

El núcleo puede reducir la resolución (superpíxel o binning) por un factor entero k, sobre todo en SFEL (§2 del contexto: estrella de ~36 px de FWHM, muy sobremuestreada). **La calibración no cambia con la resolución [Decidido]**: los parámetros del JSON y los puntos de referencia valen siempre para el fotograma de resolución completa tal como lo entrega la fuente. Lo que cambia es el enlace.

### 6.1 Reglas **[Decidido]**

Para una reducción por k (k ≥ 1, entero):

```
p_k = (p + 0,5) / k - 0,5          # p: píxel del fotograma de resolución completa (tras el recorte)
escala_k = escala * k              # arcsec por píxel reducido
```

El giro, `mirrored` y el volteo no cambian. El orden es: **sensor → fotograma (recorte, §5.1) → fotograma reducido (esta sección)**.

**Por qué la fórmula es esa.** Un píxel reducido `g` cubre los píxeles completos `k·g … k·g + k − 1`, y su centro cae en `k·g + (k − 1)/2`. Despejando: `g = (p − (k − 1)/2) / k`, que es lo mismo que `(p + 0,5)/k − 0,5`. Con k = 2 coincide con `rawToGrey(v) = (v − 0,5)/2` de `dpot` (`detection/bayer.h`), y la inversa con `greyToRaw(v) = 2v + 0,5`. El centro del sensor se conserva: `((W − 1)/2 + 0,5)/k − 0,5 = (W/k − 1)/2`.

### 6.2 Ejemplo comprobado

SFEL, k = 2, escala_2 = 0,1516″/px, giro +1,0°. Referencia `field_stop` = (1964,5; 1159,7), centroide (2000,0; 1000,0) en resolución completa:

| | Completa | Reducida (k = 2) |
|---|---|---|
| Referencia | (1964,5; 1159,7) | (982,0; 579,6) |
| Centroide | (2000,0; 1000,0) | (999,75; 499,75) |
| (dx, dy) | (35,5; −159,7) | (17,75; −79,85) |
| Escala | 0,0758 | 0,1516 |
| dAz·cos El, dEl | +2,902″; +12,057″ | +2,902″; +12,057″ |

El resultado es **idéntico** (hasta el redondeo): la reducción no cambia el desvío en arcsec, solo el tamaño del píxel. Este es el invariante que comprueba el test de §14 para k = 1, 2, 3 y 4.

### 6.3 Detalles

- Si el ancho o el alto no son múltiplos de k, las columnas o filas sobrantes se descartan por la derecha y por abajo, y **el origen no cambia**: la fórmula sigue valiendo.
- Con el patrón Bayer, un superpíxel de 2×2 exige que `StartX/StartY` sean pares para respetar la fase; eso lo resuelve la fuente (`pixel_format`, `fuente_fotogramas.md` §2.2), no `calibration`.
- `calibration` recibe el factor como **opción de enlace** (`reduction_k`, §11). El centroide que se le entrega debe estar en píxeles reducidos con ese mismo k.
- La reducción no afecta a la comprobación de tamaño de §12: se compara el tamaño del fotograma **antes** de reducir, o `k × tamaño reducido` si el núcleo solo conserva el reducido.

---

## 7. Máscara del diafragma

**Decisión [Decidido]: opción B.** La calibración guarda **solo el círculo** (centro y radio) del diafragma, en píxeles de sensor completo, dentro de `reference_points.field_stop`. El preprocesado (§6 del contexto, paso 2) rasteriza la máscara a partir del círculo. `dpot::detection::fitFieldStop` queda como **herramienta offline** que mide el círculo.

| Opción | Descripción | Motivo |
|---|---|---|
| A | La máscara como imagen en el JSON | Descartada: es una imagen, no un parámetro. |
| **B** | **Solo el círculo; `fitFieldStop` como herramienta offline** | **Elegida.** |
| C | Calcular la máscara en cada sesión | Descartada: `fieldMask` pide la media de **muchos fotogramas** del plano verde, no sirve en el bucle de ~100 ms. |

Qué hay que saber de la herramienta de `dpot`:
- `fieldMask` compara las esquinas (40×40 px) con el centro (200×200 px) de la **media de la sesión del plano verde**, y exige una imagen mayor de 200×200.
- `fitFieldStop` trabaja en los píxeles de la rejilla reducida a la mitad (`bayerSum`/`splitRggb`). Al guardar el resultado hay que pasarlo a píxeles de sensor completo con `greyToRaw` (centro: `2v + 0,5`; radio: `2·r`), como hace `dpot_spot`.
- Solo tiene sentido en SFEL. La RASA no tiene diafragma (§2 del contexto: su eje es el centro de la imagen).

Cuánto cuesta rasterizar el círculo y cómo se enmascara el fondo es del preprocesado, no de este contrato. El **radio** no figura en el contexto (`dpot_spot` lo imprime): se mide con la herramienta y queda como campo opcional `radius_px` de `field_stop`.

---

## 8. Elevación, dAz y cénit

### 8.1 De dónde sale la elevación **[Decidido]**

| Modo | Fuente de El | Marca | Nota |
|---|---|---|---|
| Estrellas | **Calculada** con `pointing::toHorizon`, a partir de la hora UTC, la posición de catálogo y `sfelSite()` (§3 del contexto) | `computed` | Se sustituirá por SuperNOVAS en la issue 17 (§11 del contexto) |
| Satélite y haz | Del **encoder** de la montura, **cuando exista** | `encoder` | Hoy no hay Az/El de la montura por fotograma (§3 del contexto); queda el hueco preparado |
| Experimentos | **Manual**, configurada | `manual` | Siempre marcada, para que no se confunda con una medida |

`toHorizon` es suficiente para cos(El): su error (refracción ~1′, nutación ~17″, §11 del contexto) cambia dAz en un `tan(El) · δEl` relativo, que a 45° con 1′ de error es el 0,03 %. Solo importa cerca del cénit. **No es válido para un modelo de apuntado absoluto**, y por eso no se usa para eso.

### 8.2 Qué se publica sin elevación **[Decidido]**

`dAzCosEl` y `dEl` se publican siempre que haya calibración. **`dAz` queda ausente, con un motivo**:

| Motivo (`DazReason`) | Cuándo |
|---|---|
| `None` | `dAz` calculado |
| `ElevationUnavailable` | No hay elevación (fuente sin datos de montura, hora desconocida en estrellas…) |
| `NearZenith` | La elevación supera el umbral (§8.3) |
| `CalibrationWithheld` | No se publican arcsec (§12) |

Ningún valor se inventa ni se rellena con un cero: ausente es ausente.

### 8.3 Cerca del cénit **[Decidido]**

`dAz = dAzCosEl / cos(El)` amplifica el desvío por 1/cos(El): ×1,41 a 45°, ×11,5 a 85°, ×115 a 89,5° (tabla de §2.3). El umbral es **configurable**, con **85° por defecto**: con `El > max_elevation_for_daz_deg`, `dAz` queda ausente con `NearZenith`. `dAzCosEl` se sigue publicando (es un ángulo real sobre el cielo, no se amplifica).

**[Decidido] como SUPUESTO hasta la respuesta del ROA:** el 85° es un valor que aceptamos de momento. Hace falta el límite de elevación real de la montura y a partir de qué elevación quiere el ROA que se suprima dAz (pregunta 3 de §16). La razón de fondo (la montura alt-az no puede seguir cerca del cénit porque el acimut se hace singular) es conocimiento general de este tipo de montura, no un dato del ROA.

### 8.4 Aproximación plana **[Decidido]**

El mapeo px → (dAz·cos El, dEl) usa el plano tangente al centro del campo. Su error es el término de segundo orden habitual de la geometría esférica: `ρ²·tan(El)/2`, con ρ el desvío en radianes (la curvatura geodésica de un círculo de elevación constante es `tan(El)`).

**Comprobado contra la fórmula esférica exacta (2026-11-24).** Se tomó un punto a un desvío (ξ, η) del plano tangente al centro del campo (proyección gnomónica, lo que ve una cámara sin distorsión), se calcularon su acimut y su elevación exactos, y se compararon con la aproximación plana, con `cos El` de la referencia, que es la que usa `dAz = dAz·cos El / cos El` (§2.2). Resultados, en doble precisión, para 16 combinaciones de El (30°, 60°, 80°, 85°) y ρ (30″, 2′, 10′, 1°), con 72 direcciones cada una:

- Para un desvío **solo en acimut**, el error (en dEl) es **igual a `ρ²·tan(El)/2`** (cociente entre 0,9997 y 1,0000 con ρ ≤ 10′; entre 0,990 y 0,9997 con ρ = 1°, donde pesa el tercer orden).
- Según la dirección del desvío, el **máximo** es **`ρ²·tan(El)/√3`**, es decir, 1,155 veces la cota anterior (el cruce dAz·cos El ≈ ξη·tan El se suma al término en dEl). Con ρ = 10′ y El = 85° queda un 1 % por encima por el tercer orden (1,167 veces).

| El | ρ | Error exacto, peor dirección (″) | `ρ²·tan(El)/2` (″) |
|---|---|---|---|
| 60° | 2′ | 0,070 | 0,060 |
| 80° | 2′ | 0,229 | 0,198 |
| 80° | 10′ | 5,744 | 4,949 |
| 60° | 1° | 63,4 | 54,4 |

Consecuencias: despreciable cerca del centro, donde trabaja el bucle (menos de 0,25″ a 2′ del centro con El = 80°); en la RASA, a 1° del centro con El = 60°, unos 54″ (hasta 63″). Si el desvío medido supera unos pocos arcmin, el resultado se marca como «lejos del centro»: el umbral lo decide la issue de salida. El test 13 de §14 fija esta comprobación. El programa con el que se calcularon estas cifras no está en el repo.

---

## 9. Incertidumbres

**Decisión [Decidido]:** las incertidumbres van **en el JSON** (campo `sigma` de cada parámetro) y en una **función que calcula la cota**; **no se publican por fotograma**.

### 9.1 Fórmula **[Decidido]**

Con el desvío en el cielo `d` (en arcsec), la escala `s` y el giro `r`, y suponiendo errores independientes:

```
sigma_giro   = |d| * sigma_r             # sigma_r en radianes: el giro rota el vector, el error es perpendicular
sigma_escala = |d| * sigma_s / s
sigma_cal    = sqrt(sigma_giro^2 + sigma_escala^2)     # arcsec; relativo: sqrt((sigma_s/s)^2 + sigma_r^2)
```

Si la σ de la escala es desconocida (RASA), `sigma_cal` es una **cota inferior** y el resultado lo marca (`complete = false`).

### 9.2 Cota por cámara (diferencias finitas sobre `frameToMount` con las σ del §2)

| Caso | \|d\| (″) | Por giro (″) | Por escala (″) | Total (″) |
|---|---|---|---|---|
| SFEL, centroide (2000,0; 1000,0) | 8,576 | 0,030 | 0,034 | **0,045** (0,53 %) |
| SFEL, esquina del campo | 166,929 | 0,583 | 0,661 | 0,881 (0,53 %) |
| RASA, centroide (3500,0; 2000,0) | 746,784 | 1,173 | desconocida | **≥ 1,173** (≥ 0,16 %) |
| RASA, 100 px del centro | 193,200 | 0,304 | desconocida | ≥ 0,304 |
| RASA, esquina del campo | 7258,231 | 11,401 | desconocida | ≥ 11,401 |

### 9.3 Por qué no se publica por fotograma

El error de la calibración (≈ 0,05″ típico en SFEL) es **mucho menor** que la incertidumbre del **punto de referencia**: el diafragma varía unos 3″ entre sesiones y el eje del C-SPAD se desconoce (§4). Publicar una σ de calibración daría una falsa sensación de precisión. Además, el 0,53 % de SFEL equivale a un píxel (0,0758″) solo a partir de ~14″ (~190 px) de desvío. Las σ sirven para los tests y la memoria de I+D (error sistemático acotado), y se añadirían a la salida solo si el ROA lo pide, como campo opcional que no cambia este contrato.

---

## 10. Formato JSON y validación

### 10.1 Estructura **[Decidido]**

Un solo fichero con un diccionario por `camera_id`. Cada parámetro con incertidumbre o estado lleva `{value, sigma, status, source}`; los exactos (tamaño del sensor, volteo, `mirrored`) van planos. El patrón Bayer lleva `{value, status, source}` (sin σ). `sigma: null` significa **desconocida**. El fichero no contiene rutas ni datos personales.

```json
{
  "schema_version": 1,
  "cameras": {
    "ASI2600MM": {
      "description": "RASA-8 + ASI2600MM Pro (apuntador)",
      "sensor": {
        "width_px": 6248, "height_px": 4176, "pixel_um": 3.76,
        "pattern": { "value": "none", "status": "confirmed", "source": "contexto §2; .txt (Debayer Type = NONE)" }
      },
      "acquisition_flip": "horizontal",
      "mirrored": false,
      "arcsec_per_px": { "value": 1.932, "sigma": null, "status": "confirmed", "source": "contexto §2 (plate solving); sigma desconocida" },
      "roll_deg":      { "value": -0.76, "sigma": 0.09, "status": "confirmed", "source": "contexto §2; respuesta de Ángel 18/11/2026" },
      "default_reference": "sensor_center",
      "reference_points": {}
    },
    "ASI585MC": {
      "description": "SFEL-RX600 + ASI585MC Pro (receptor)",
      "sensor": {
        "width_px": 3840, "height_px": 2160, "pixel_um": 2.9,
        "pattern": { "value": "RGGB", "status": "pending", "source": ".txt (Debayer Type = RGGB); falta la prueba de subplanos" }
      },
      "acquisition_flip": "none",
      "mirrored": false,
      "arcsec_per_px": { "value": 0.0758, "sigma": 0.0003, "status": "confirmed", "source": "contexto §2 (parejas Gaia DR3)" },
      "roll_deg":      { "value": 1.0, "sigma": 0.2, "status": "confirmed", "source": "contexto §2" },
      "default_reference": "sensor_center",
      "reference_points": {
        "field_stop":    { "x_px": 1964.5, "y_px": 1159.7, "status": "measured", "source": "dpot_spot, sesión de Matar, 28/10/2026" },
        "receiver_axis": { "status": "unknown", "source": "contexto §2: falta el píxel del detector C-SPAD" }
      }
    }
  }
}
```

Reglas del formato:
- **`schema_version`** es un entero. Se acepta la misma versión mayor; una versión mayor distinta se rechaza.
- **Nombres de los parámetros con la unidad** (`arcsec_per_px`, `roll_deg`, `x_px`), como en `dpot`.
- **Puntos de referencia** en píxeles de sensor completo, con (0,0) en el centro del píxel superior izquierdo (§4). `radius_px` es opcional en `field_stop`.
- **`default_reference`** es `sensor_center` o el nombre de un punto de `reference_points`.
- **Patrón Bayer** con `status: "pending"` para la ASI585MC **[Decidido]**: el valor `RGGB` está declarado pero por confirmar (§9 del contexto).
- **Ubicación del fichero:** la da la configuración (ruta relativa a la raíz del repo o pasada por el usuario). Sin rutas absolutas ni letras de unidad. Va en el repo porque no contiene datos personales.

### 10.2 Validación al cargar **[Decidido]**

La carga **no lanza excepciones** y devuelve **todos** los problemas, no solo el primero (§11). Errores (la calibración de esa cámara no se carga) y avisos (se carga).

| Comprobación | Resultado |
|---|---|
| JSON mal formado o `schema_version` ausente o con otra versión mayor | Error de todo el fichero |
| Falta un parámetro físico obligatorio (`sensor`, `acquisition_flip`, `mirrored`, `arcsec_per_px`, `roll_deg`) | Error de esa cámara; **no hay valores por defecto** |
| `arcsec_per_px.value ≤ 0`, número no finito, `sigma < 0` (o `null`: permitido), tamaño ≤ 0 | Error |
| `acquisition_flip` fuera de `none/horizontal/vertical/both`, `status` fuera de su lista, `pattern.value` fuera de `none/RGGB/GRBG/GBRG/BGGR` | Error |
| `camera_id` repetido | Error |
| Parámetro físico con `status: "unknown"` | Error (sin valor no hay calibración) |
| `default_reference` que no existe | Error |
| Punto de referencia con nombre reservado (`sensor_center`, `frame_center`) | Error |
| Punto de referencia con coordenadas **y** `status: "unknown"`, o sin coordenadas con otro estado | Error |
| Punto de referencia fuera del sensor | Aviso |
| Clave desconocida (por ejemplo, `roll_dg`) | Aviso: caza erratas, y no se ignora en silencio |
| `\|roll_deg\| > 10°` | Aviso (los dos giros reales son de ~1°) |

**Prueba de coherencia no incluida.** La escala también sale de `206,265 · píxel_µm / focal_mm`, pero no se usa como restricción: la focal real del SFEL (~7,89 m, no los 7,2 m nominales, §2 del contexto) la dificulta, y la escala medida manda. El campo `pixel_um` es solo informativo.

---

## 11. Interfaz **[Decidido]**

C++20, sin implementación, nombres provisionales. Reutiliza `dpot::pointing::CameraModel` y `frameToMount`; no modifica `dpot` (D12).

```cpp
namespace calibration {

enum class ParamStatus { Confirmed, Measured, Assumed, Pending, Unknown };
enum class ElevationSource { Computed, Encoder, Manual };
enum class DazReason { None, ElevationUnavailable, NearZenith, CalibrationWithheld };
enum class CalibrationState {
    Ready,                // arcsec publicables
    Missing,              // el camera_id no figura en el JSON: solo píxeles (§12)
    Mismatch,             // la serie no casa con la calibración: arcsec retenidos (§12)
    MismatchAccepted,     // accept_mismatch explícito: arcsec publicados y marcados
    ReferenceUnusable     // el punto elegido es unknown o no existe: error de configuración
};

struct Param { double value; std::optional<double> sigma; ParamStatus status; std::string source; };

struct ReferencePoint {                       // en píxeles de SENSOR completo
    std::optional<double> x_px, y_px;         // ausentes si status == Unknown
    std::optional<double> radius_px;          // solo field_stop
    ParamStatus status; std::string source;
};

struct CameraCalibration {                    // una entrada de "cameras"
    std::string camera_id;
    int sensor_width_px, sensor_height_px;
    FlipMode acquisition_flip;                // el de fuente_fotogramas.md
    bool mirrored;
    Param arcsec_per_px, roll_deg;
    std::string default_reference;
    std::map<std::string, ReferencePoint> reference_points;
};

struct Issue { std::string where, message; };
struct LoadResult { std::optional<CalibrationSet> set; std::vector<Issue> errors, warnings; };

class CalibrationSet {
public:
    static LoadResult load_text(std::string_view json) noexcept;        // sin excepciones
    static LoadResult load_file(const std::filesystem::path&) noexcept;
    const CameraCalibration* find(std::string_view camera_id) const noexcept;   // nullptr = sin calibración
};

struct BindOptions {
    int reduction_k = 1;                         // §6
    std::string reference;                       // vacío = default_reference
    std::optional<std::pair<double,double>> manual_reference;   // punto manual de la GUI, en px del fotograma, sin persistir
    bool accept_mismatch = false;                // §12
    double max_elevation_for_daz_deg = 85;       // §8.3
};

struct BoundCalibration {
    CalibrationState state;
    std::vector<std::string> reasons;            // por qué Missing / Mismatch / ReferenceUnusable
    std::vector<std::string> warnings;           // p. ej. punto de referencia fuera del fotograma
    std::string reference_name;                  // la salida lo repite (§4.3)
    double ref_x_px, ref_y_px;                   // en píxeles del fotograma (tras recorte y reducción)
    // modelo de dpot con la escala ya multiplicada por k; solo se construye con estado Ready/MismatchAccepted
    std::optional<dpot::pointing::CameraModel> model;
};

// camera_id, tamaño, recorte, volteo y bin salen de SeriesInfo (fuente_fotogramas.md §3).
BoundCalibration bind(const CalibrationSet&, const SeriesInfo&, const BindOptions&) noexcept;

struct SkyOffset {
    std::optional<double> dAzCosEl_arcsec, dEl_arcsec;   // ausentes si se retienen los arcsec
    std::optional<double> dAz_arcsec;                    // ausente con DazReason != None
    DazReason daz_reason;
};
struct Elevation { double rad; ElevationSource source; };

// (x, y): centroide en píxeles del fotograma (reducido si reduction_k > 1). No lanza; NaN o infinito -> todo ausente.
SkyOffset to_sky(const BoundCalibration&, double x, double y,
                 const std::optional<Elevation>&, const BindOptions&) noexcept;

struct CalibrationBound { double sigma_arcsec; bool complete; };   // complete = false si falta alguna sigma
CalibrationBound calibration_bound(const CameraCalibration&, double offset_arcsec) noexcept;   // §9

} // namespace calibration
```

- **Nunca se construye un `CameraModel` por defecto [Decidido].** `dpot::pointing::CameraModel{}` vale 1″/px con el eje en (0,0), y daría números verosímiles pero falsos. Si no hay calibración cargada, `model` es `std::nullopt` y `to_sky` no devuelve arcsec.
- Los campos de `CameraModel` se rellenan **por nombre** (no por posición), para no depender del orden de `dpot`.
- `rasaCamera()` y `sfelReceiverCamera()` se usan **solo** en los tests (§14).

---

## 12. Qué pasa si el `camera_id` no tiene calibración o no casa con la serie

Es **la regla de seguridad** de este contrato: un desvío en arcsec equivocado es peor que no darlo, y el ROA lo integra en su bucle (§1 del contexto). El riesgo mayor es el factor ~25 entre las dos escalas (1,932″/px y 0,0758″/px, §2). La fuente ya **abre y avisa** (`fuente_fotogramas.md` §3); aquí se decide qué hace el **núcleo** con la calibración.

| Situación | Qué hace | Estado |
|---|---|---|
| `camera_id` sin entrada en el JSON | **Modo solo píxeles.** Nunca la calibración de otra cámara ni un `CameraModel` por defecto | `Missing` |
| Tamaño del fotograma distinto del sensor, y no es un recorte válido (§5.1) | Retiene arcsec, publica píxeles | `Mismatch` |
| Recorte que no cabe en el sensor de la cámara elegida | Retiene arcsec, publica píxeles | `Mismatch` |
| Recorte con volteo distinto de `none` (§5.2) | Retiene arcsec, publica píxeles | `Mismatch` |
| `acquisition_flip` de la serie distinto del esperado (§5.3) | Retiene arcsec, publica píxeles | `Mismatch` |
| `bin` distinto de 1 [Decidido] | Retiene arcsec, publica píxeles | `Mismatch` |
| Imagen en color (Bayer) con un `camera_id` monocromo, o al revés [Decidido] | Retiene arcsec, publica píxeles | `Mismatch` |
| Punto de referencia elegido `unknown` o inexistente (§4) | Error de configuración; no se publican arcsec | `ReferenceUnusable` |
| El operador lo acepta explícitamente (`accept_mismatch = true`) | **Publica arcsec**, marcados como no fiables | `MismatchAccepted` |

- **Estado visible [Decidido].** El estado se muestra al operador, incluido el motivo (`reasons`), en cada resultado mientras dure. No se pierde entre ejecuciones.
- **`accept_mismatch` es explícito [Decidido].** Es un ajuste de la configuración de la ejecución, **nunca** por defecto, y la salida lo marca con `MismatchAccepted`.
- **Solo píxeles, ¿respecto a qué?** Sin calibración no se conoce el tamaño del sensor, así que `sensor_center` no se puede calcular. **[Decidido]:** en modo `Missing` la referencia por defecto es `frame_center` (§4.2), y la salida indica siempre la referencia usada (§4.3). Con `Mismatch`, el desvío en píxeles se mide respecto al punto elegido ya convertido, si se puede.
- **Cámara desconocida y comprobación cruzada.** Si el `camera_id` no figura en la tabla modelo → `camera_id` de la fuente, la fuente no puede comprobarlo y no avisa (`fuente_fotogramas.md` §3). `calibration` sigue siendo seguro: sin entrada, `Missing`.
- **Sin excepciones.** Ninguno de estos casos lanza ni cierra la aplicación (§5 del contexto, pérdida de blanco sin cierres).

---

## 13. Casos límite

| Caso | Comportamiento |
|---|---|
| Centroide `NaN` o infinito | `to_sky` devuelve todo ausente; no lanza |
| Centroide fuera del fotograma | Se calcula igual (matemática del plano); lo evalúa el núcleo |
| El punto de referencia cae fuera del fotograma tras un recorte | Aviso en `warnings` (§5.1); se usa |
| Elevación exactamente en el umbral | `dAz` presente (el umbral es inclusivo: `El ≤ max_elevation_for_daz_deg`) |
| Elevación `NaN` o fuera de [0°, 90°] | Tratada como no disponible (`ElevationUnavailable`) |
| Elevación `Manual` | Se usa y se marca `manual` |
| `reduction_k ≤ 0` | Error de configuración al enlazar |
| `sigma` desconocida (`null`) | `calibration_bound` devuelve `complete = false` |
| JSON con `sensor` presente pero con una cámara inválida | Esa cámara no se carga; las demás sí. El resultado lleva los errores |
| Dos cámaras con el mismo `camera_id` | Error de validación |
| Fichero inexistente o ilegible | `LoadResult` con error; sin calibración (`Missing`) |

---

## 14. Cómo se probará

Los tests siguen la regla de: datos sintéticos de solución conocida y, si los hay, recortes reales en `tests/data/`. Se compila con ucrt64 y, si es posible, con clang64.

1. **Oráculo de `dpot`:** el JSON de las dos cámaras reproduce `rasaCamera()` y `sfelReceiverCamera()` (escala, giro, `mirrored`, eje por defecto) y los cuatro vectores cardinales de §2.3 con tolerancia 1e-9.
2. **Ejemplos de §2.3:** cada fila de la tabla coincide con `frameToMount` y con el cálculo a mano de las filas en negrita (tolerancia 1e-3″).
3. **Verificación con Matar:** `to_sky` con el centroide (1689,6; 1607,6) y la referencia `sensor_center` da (−18,12″; −39,72″), frente a los (−18″; −40″) del ROA (tolerancia 0,5″). No usa imágenes: los datos son los de la documentación de `dpot`.
4. **Ida y vuelta sintética:** se elige un desvío conocido (dAz·cos El, dEl), el test calcula el píxel con la inversa de la matriz de giro, y `to_sky` devuelve el desvío elegido con error < 1e-9″, con giro positivo, negativo y cero, y con `mirrored` verdadero y falso.
5. **Recorte:** el mismo objeto con un recorte (`StartX`, `StartY`) y las coordenadas desplazadas da el mismo desvío que sin recorte (error < 1e-9″). Un punto que cae fuera del recorte genera aviso.
6. **Reducción k = 1, 2, 3 y 4 (§6):** el desvío en arcsec es invariante (error < 1e-9″). Se comprueba además que el centro del sensor se conserva y que `p_k` coincide con `rawToGrey` de `dpot` para k = 2.
7. **Volteo:** con `acquisition_flip` distinto del esperado, `Mismatch` y arcsec ausentes; con `accept_mismatch`, `MismatchAccepted` y arcsec presentes. Con recorte y volteo `horizontal` (RASA), arcsec retenidos.
8. **Cénit y elevación:** con El = 45°, el `dAz` coincide con la tabla de §2.3; con El en el umbral (85°), presente; con El = 85,0001°, `NearZenith`; sin elevación, `ElevationUnavailable`; con `Manual`, se marca `manual`.
9. **Calibración ausente o incoherente:** `camera_id` inexistente → `Missing` y solo píxeles; `ASI585MC` con una imagen de 6248 × 4176 → `Mismatch` (el factor ~25); un recorte que no cabe → `Mismatch`.
10. **Validación al cargar:** una tabla de JSON con **un error cada uno** (falta `roll_deg`, escala ≤ 0, `schema_version` ajena, `camera_id` repetido, punto con nombre reservado, `receiver_axis` con coordenadas…) comprueba que se informa del error esperado y que la carga **no lanza**. Un JSON con varios errores informa de todos.
11. **Cota de incertidumbre:** `calibration_bound` reproduce la tabla de §9.2 (diferencias finitas sobre `frameToMount`, tolerancia 1 %); con la σ de la escala de la RASA desconocida, `complete = false`.
12. **Robustez:** centroide `NaN` o infinito → todo ausente, sin lanzar; elevación fuera de rango → `ElevationUnavailable`.

13. **Aproximación plana (§8.4):** el test calcula, con la fórmula esférica exacta, el acimut y la elevación de un punto a un desvío (ξ, η) del plano tangente al centro del campo (ejes este y norte locales; `El = asin(v_arriba/|v|)`, `Az = atan2(v_este, v_norte)`), y compara `(Az·cos El_ref, El − El_ref)` con `(ξ, η)`. Comprueba: (a) con un desvío solo en acimut y ρ ≤ 10′, el error en dEl coincide con `ρ²·tan(El)/2` con un 1 % de tolerancia; (b) el máximo sobre 72 direcciones no supera `ρ²·tan(El)/√3` más un 2 % (con ρ = 10′ y El = 85° el tercer orden aporta un 1 %); (c) se hace para El = 30°, 60°, 80° y 85° y ρ = 30″, 2′ y 10′. Referencia de valores: la tabla de §8.4.

Los tests 1–4, 8–10 y 13 no necesitan ni imágenes ni SuperNOVAS.

---

## 15. Decisiones tomadas y alternativas descartadas

Pensado para la memoria de I+D. (2026-11-25).

| # | Decisión | Alternativas descartadas y motivo | Etiqueta |
|---|---|---|---|
| D1 | Reutilizar `frameToMount` con `(dx, dy)` = centroide − referencia elegida. `rasaCamera()` y `sfelReceiverCamera()` solo como oráculo de tests. Nunca construir un `CameraModel` por defecto: sin calibración cargada, «sin calibración». | *Reimplementar la rotación*: duplica código del ROA y obliga a probar otra vez el signo. *`starOffset` por cada punto*: solo conoce un eje, obligaría a reconstruir el `CameraModel` por punto. *`CameraModel{}` por defecto*: vale 1″/px con el eje en (0,0); daría números falsos pero verosímiles. | [Decidido] |
| D2 | Convención de giro y ejes como en §2.2, verificada con Matar (−18,12″ y −39,72″ frente a −18″ y −40″). Desvío = **objeto − referencia** (pendiente de confirmar con el ROA qué espera su bucle). | *Referencia − objeto (la corrección a aplicar)*: depende de cómo use el ROA el desvío en su bucle; se decide cuando respondan (pregunta 1). | [Decidido] (convención y verificación); el signo, pendiente |
| D3 | Referencia por defecto: centro del **sensor** llevado al fotograma, `((W−1)/2, (H−1)/2)` con la convención de `dpot`, **calculado** del tamaño del sensor y **no guardado**. Diccionario `reference_points` + `default_reference`. `receiver_axis` con `unknown` y no usable. `field_stop` medido con su fuente. El punto manual de la GUI no se persiste. | *Centro del fotograma por defecto*: con un recorte deja de ser el eje de la RASA. *Guardar el centro en el JSON*: podría contradecir al tamaño del sensor. *Un único `axisX/axisY` (el de `CameraModel`)*: no admite varios puntos con nombre. *Inventar un valor para el eje del receptor*: el píxel del C-SPAD se desconoce (§2 del contexto). *Persistir el punto manual*: son datos de la sesión, no de la cámara. | [Decidido] |
| D4 | Puntos en píxeles de sensor completo. `p_fotograma = p_sensor − (StartX, StartY)`, con aviso si cae fuera. Con recorte y volteo distinto de `none`, **no se publican arcsec**. | *Guardar los puntos en píxeles del fotograma*: dependería del recorte de cada serie. *Publicar con recorte y volteo*: no se sabe si `StartX/StartY` están antes o después del volteo; sin material de prueba. *Error si el punto cae fuera*: una referencia fuera de un recorte pequeño es legítima. | [Decidido] |
| D5 | Reducción de resolución por factor k: `p_k = (p + 0,5)/k − 0,5` y escala × k. La calibración no cambia con la resolución. | *Calibración por cada factor*: multiplica el JSON sin motivo. *Aproximar `p/k`*: desplaza medio píxel de k, de 0,25 px con k = 2. | [Decidido] |
| D6 | `acquisition_flip` y `mirrored` como campos distintos (§5.3). Si el volteo de un fotograma no es el esperado, arcsec retenidos. | *Un solo campo*: confunde el volteo de la cámara con la geometría óptica. *Compensar el volteo automáticamente*: un error de signo silencioso es peor que no publicar; queda para más adelante. | [Decidido] |
| D7 | Máscara del diafragma: opción B, **solo el círculo** en `field_stop`; `fitFieldStop` como herramienta offline. | *Máscara como imagen en el JSON*: no es un parámetro. *Calcularla en cada sesión*: `fieldMask` pide la media de muchos fotogramas, no sirve en el bucle de ~100 ms. | [Decidido] |
| D8 | Elevación: estrellas, calculada con `toHorizon` (se sustituirá por SuperNOVAS en la issue 17); satélite y haz, del encoder cuando exista; manual en experimentos, marcada. Sin El, `dAz` ausente con motivo. Cerca del cénit, umbral configurable (85° por defecto, SUPUESTO). | *SuperNOVAS ya*: no hace falta para cos(El), el error de `toHorizon` solo pesa cerca del cénit. *Rellenar `dAz` con un cero o con un valor supuesto*: se inventaría el dato. *Umbral fijo*: el límite real de la montura se desconoce (pregunta 3). | [Decidido] (el 85° es SUPUESTO) |
| D9 | Incertidumbres en el JSON y una función que calcula la cota; **no se publican por fotograma**. | *Publicar `sigma_calibracion` por fotograma*: barato, pero no es campo mínimo del §5, y dar una σ de ~0,05″ ignoraría la incertidumbre de ~3″ del punto de referencia. *Monte Carlo*: sobra para un modelo lineal. | [Decidido] |
| D10 | Un solo JSON con diccionario por `camera_id`; `{value, sigma, status, source}` en los parámetros con incertidumbre o estado, incluido el patrón Bayer (`pending`). Validación sin excepciones, con todos los errores. | *Un fichero por cámara*: más ficheros para algo que se carga junto (§8.3 habla de «un fichero JSON»). *Valores por defecto en los parámetros físicos*: una errata como `roll_dg` pasaría en silencio con giro 0. *Fallar al primer error*: obliga a corregir de uno en uno. | [Decidido] |
| D11 | `camera_id` sin calibración o que no casa: **modo solo píxeles con estado visible**; nunca otra calibración. `accept_mismatch` explícito. | *Fallar al abrir*: bloquearía experimentos con una cámara nueva. *Usar la calibración de otra cámara*: error ×25 en arcsec. *Publicar con aviso*: el aviso se pierde y el ROA integra el valor en su bucle. | [Decidido] |
| D12 | **No modificar `dpot`.** `calibration` lo envuelve. | *Añadir campos a `CameraModel` (`sigma`, `camera_id`, `flip`)*: rompe la copia idéntica al original y la PR #8 ya decidió no modificarlo. | [Decidido] |
| — | `frame_center` como nombre reservado, derivado y seleccionable (§4.2). Es la referencia por defecto en modo `Missing`, y la salida indica siempre la referencia usada (§4.3). | *Solo `sensor_center`*: sin calibración no se conoce el sensor. | [Decidido] (2026-11-24) |
| — | Bin ≠ 1 y color/monocromo incoherente cuentan como `Mismatch`. | *Dejarlos pasar con aviso*: el mismo riesgo de calibración equivocada. | [Decidido] (2026-11-24) |
| — | `field_stop` como valor medido, con su fuente y su dispersión (~3″ entre sesiones), no como constante. | *Constante en el código*: la dispersión del §2 la contradice. | [Decidido] (2026-11-24) |
| — | Vocabulario de `status` (`confirmed`, `measured`, `assumed`, `pending`, `unknown`) y `sigma: null` como «desconocida». | *Un booleano `confirmado`*: no distingue lo medido con dispersión de lo supuesto. | [Decidido] |
| — | Comprobaciones de validación concretas de §10.2 (lista de errores y avisos), incluidos los nombres reservados y el aviso con `\|roll\| > 10°`. | — | [Decidido] (la validación sin excepciones y con todos los errores es [Decidido]) |
| — | Aproximación plana de §8.4 (error `ρ²·tan(El)/2`, hasta `ρ²·tan(El)/√3` según la dirección; comprobada contra la fórmula esférica exacta, test 13) y marcar «lejos del centro». | *No acotarla*: en la RASA, a 1° del centro con El = 60° serían ~54″ (hasta 63″). *Fórmula esférica exacta en cada fotograma*: innecesaria cerca del centro, donde trabaja el bucle. | [Decidido] (marcar «lejos del centro» y su umbral); la cota está comprobada |
| — | Interfaz de §11 (tipos, `bind`, `to_sky`, `calibration_bound`). | — | [Decidido] |

---

## 16. Preguntas abiertas

### Para el ROA (Discord)

1. **Signo del desvío en su bucle.** `dpot` define «estrella − eje». ¿Quieren objeto − referencia, o la corrección que debe aplicar la montura?
2. **Incertidumbres.** ¿Los ±0,0003″/px (SFEL), ±0,2° (SFEL) y ±0,09° (RASA) son 1σ? ¿Cuál es la incertidumbre de la escala de la RASA (1,932″/px)?
3. **Elevación y cénit.** ¿De dónde sale la elevación en operación (encoder con cada fotograma, o calculada por nosotros)? ¿Cuál es el límite de elevación de la montura y a partir de qué elevación quieren que se suprima dAz (nuestro umbral por defecto, 85°, es un SUPUESTO)?
4. **Diafragma y C-SPAD.** ¿El diafragma está fijo respecto a la cámara? Su desplazamiento varía unos 3″ entre sesiones: ¿es el método de medida o es que se mueve? ¿Cuándo se medirá el píxel del C-SPAD?
5. **Validez de la calibración.** ¿Con qué frecuencia cambia (¿se desmontan las cámaras entre campañas?) y quién actualizaría el JSON?

(Son las preguntas 3, 4, 2, 5 y 8 del análisis, en ese orden. La pregunta sobre el signo del giro con los números de Polaris y Matar queda **respondida** por la verificación de §2.1. Las preguntas sobre el recorte con volteo y sobre Bin 1 y el patrón Bayer se aplazan, ver abajo.)

### Internas (las resolvemos nosotros)

- **Aplazadas, de las preguntas al ROA:**
  - Si `StartX/StartY` están en coordenadas del sensor antes o después del volteo, y qué volteo usará DegorasASI en operación con cada cámara (§5.2). Hasta entonces, con recorte y volteo no se publican arcsec.
  - Si la calibración se hizo con Bin 1 (Ángel lo iba a revisar; las imágenes muestran picos de 1020 = 4 × 255) y la confirmación del patrón RGGB (§3).
- **Pendiente:**
  - Prueba de los subplanos 2×2 sobre un PNG real de la ASI585MC para pasar el patrón de `pending` a `confirmed`.
  - Medir el radio del diafragma con `dpot_spot` y fijar `radius_px` (§7), y repetir la medida en otras sesiones para acotar la dispersión de ~3″.
  - Implementar el test 13 de §14 (aproximación plana contra la fórmula esférica exacta). Contrastarla además con SuperNOVAS en la issue 17 es opcional.
  - Compensación automática del volteo (§5.3): solo si hace falta.
  - Qué formato exacto lleva en la salida el nombre y las coordenadas de la referencia usada (§4.3): es de la issue «Contrato de salida».
- **Fuera de este documento:** el formato del campo de estado de calibración en el JSON de salida, la máquina de estados (un recorte o un volteo nuevos a mitad de serie) y la señal de la montura; son de las issues 2, 4 y 5.
