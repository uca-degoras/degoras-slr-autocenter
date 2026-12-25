# Contrato de calibración por cámara (`calibration`)

**Estado:** aprobado (PR #12 del oficial; ampliado en la PR #35 del oficial; 2026-12-01; respuestas del ROA integradas el 2026-11-30) · **Autor del diseño:** Juan (equipo de imagen y apuntado) · **Revisores:** Manulo y Adriana
**Issue:** «Contrato de calibración por cámara» (issue 3 de `docs/plan-issues.md`), milestone *Fase 1 – Contratos*.
**Requisitos que cubre:** `docs/contexto_proyecto.md` §2 (tabla de telescopios y cámaras y sus consecuencias) y §8.3.
**Depende de:** el contrato de la fuente de fotogramas (`docs/diseno/fuente_fotogramas.md`: `camera_id`, recorte `StartX/StartY`, volteo de adquisición) y de la adopción de `dpot` (issue 8; `libs/dpot/`, PR #6).
**Respuestas del ROA (2026-11-30, Ángel; `docs/contexto_proyecto.md` §2 y §12):** las cinco preguntas de la versión anterior quedan **respondidas** y pasan a **[Decidido]**: signo del desvío (D2), incertidumbres y escala de la RASA (D13), elevación (D14), diafragma y eje del receptor (D15) y validez de la calibración (D16). Cambios principales: escala de la RASA 1,9325″/px; cada σ lleva su tipo (`sigma_kind`); `receiver_axis` pasa a `assumed` (centro del sensor); la posición del diafragma es un dato de sesión; cada valor lleva fecha de medida y fuente, y §10.3 explica cómo rellena el ROA el JSON. Las preguntas respondidas se han quitado de §16.
**Comprobación numérica:** los ejemplos de §2.3 y la tabla de §9 se han calculado **compilando y ejecutando** `pointing::frameToMount` de `libs/dpot` (ucrt64, sin modificar `dpot`), y dos de ellos se han repetido a mano. La cota de la aproximación plana de §8.4 se ha comprobado contra la fórmula esférica exacta. Estas comprobaciones las recogen los tests 1 (ejemplos de §2.3), 11 (tabla de §9) y 13 (aproximación plana) de §14, que se implementarán con el código.
**Revisión del 2026-11-24 (tras la primera revisión de Juan):** pasan a **[Decidido]** el umbral de 85° (como SUPUESTO; el 30/11 el ROA lo deja configurable, §8.3), `Bin ≠ 1` y color/monocromo incoherente como `Mismatch`, `frame_center` como referencia en modo `Missing` con la referencia usada siempre indicada en la salida, y el diafragma como valor medido con fuente. Se añade el test 13 y se comprueba la aproximación plana de §8.4.
**Revisión del 2026-12-16 (requisitos del ROA, 16/12/2026).** El ROA pide que el campo del C-SPAD sea de 73″ × 73″ y que su recuadro vaya centrado por defecto, pero con un offset configurable en Az/El, porque el C-SPAD nunca está del todo centrado en el diafragma (`docs/contexto_proyecto.md` §2). Se añade el bloque `cspad` del SFEL en el JSON (§10.1), el cálculo del centro del C-SPAD y su offset de sesión (§4.4), y `receiver_axis` pasa a seguir el centro del C-SPAD (§4.4, D15 y D17). Con offset 0, 0 no cambia nada respecto a lo aprobado. Lo que dice el ROA es **Requisito (ROA, 16/12/2026)**; la forma (nombres, conversión y reglas de sesión) es **[Propuesta]**, pendiente de revisión. La forma pasa a [Decidido] el 24/12/2026 (§4.4, D17).

## Cómo leer este documento

Cada decisión lleva una etiqueta, con el mismo criterio que `fuente_fotogramas.md`:

- **[Decidido]**: lo ha decidido Juan de forma explícita.
- **[Propuesta]**: no lo ha decidido Juan. Es una propuesta con su justificación, pendiente de revisión.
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

Coordenadas del fotograma: base 0, x a la derecha, y hacia abajo, centro del píxel superior izquierdo en (0,0) (convención de `dpot`). El desvío es **objeto − referencia** **[Decidido]**: signo confirmado por el ROA el 30/11/2026 (es el de `dpot`; D2).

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

**La escala de la RASA es ahora 1,9325″/px (§3, D13), no los 1,932 de `rasaCamera()`.** La tabla conserva los valores del oráculo (1,932), que son los que calcula `dpot`. `frameToMount` es lineal en la escala: con 1,9325 todos los desvíos de la RASA se multiplican por 1,000259 (+0,0259 %). Por ejemplo, el centroide en negrita da **+725,280″ y +178,729″** (0,19″ más), y «100 px a la derecha» da +193,233″ y +2,564″. Los de SFEL no cambian. El test 1 de §14 recoge esta diferencia con una tolerancia explicada.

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
| Escala `arcsec_per_px` | **1,9325″/px, σ = 0,0003** (`dispersion_1sigma`) | **0,0758″/px, σ = 0,0003** (`budget`) | Escala | RASA `confirmed` (plate solving; σ = 1σ entre campos, ±0,02 %; Ángel, 30/11/2026); SFEL `confirmed` (parejas Gaia DR3), σ de presupuesto |
| Giro `roll_deg` | **−0,76°, σ = 0,09°** (`dispersion_1sigma`) | **+1,0°, σ = 0,2°** (`budget`) | Giro respecto a la montura | `confirmed`, valor fijo por cámara (respuesta de Ángel, 18/11; el de la RASA depende algo de la elevación, −0,6° a −0,8°, y no se modela). σ de la RASA: dispersión de sus cuatro medidas; σ del SFEL: presupuesto |
| `mirrored` | `false` | `false` | Paridad: normal, sin espejo | `confirmed` |
| `acquisition_flip` esperado | `horizontal` (`Flip = Horizon`) | `none` (`Flip = None`) | §3 (Flip) | `confirmed` en el `.txt` |
| Ejes de imagen | x = +Az, arriba = +El | x = +Az, arriba = +El | Ejes de imagen | `confirmed`, **con el volteo esperado** |
| Eje del telescopio | Centro del sensor | **Centro del sensor, supuesto** (el píxel del C-SPAD se desconoce) | Eje del telescopio | RASA `confirmed`; SFEL **`assumed`** [Decidido: el ROA, 30/11/2026, pide «suponerlo centrado»] |
| Patrón Bayer | Ninguno (monocroma, `Debayer Type = NONE`) | `RGGB` | Cámara | RASA `confirmed`; SFEL **`pending`** (el `.txt` dice RGGB; falta la prueba de subplanos, §10 del contexto) |

Notas:
- **Tipo de cada σ [Decidido]** (respuesta del ROA, 30/11/2026): no todas son 1σ estrictas. `budget`: presupuesto de error, dominado por un sesgo supuesto en el centroide de estrellas saturadas (receptor: escala ±0,0003″/px y giro ±0,2°). `dispersion_1sigma`: dispersión 1σ de las medidas (RASA: giro ±0,09° = dispersión de sus **cuatro** medidas, no el error de la media; escala ±0,0003″/px = 1σ entre campos, ±0,02 %). La σ de ±0,0003 del SFEL del §2 del contexto es una incertidumbre, no la escala.
- **Validez [Decidido]:** todos los valores son **provisionales** hasta que el ROA calibre con el sistema óptico nuevo (§10.3, D16).
- Con RAW8 y todo el material en Bin 1, la calibración se entiende **para Bin 1**. Ángel cree que la calibración también se hizo sin agrupar y lo revisará (§2 del contexto); queda aplazado (§16, internas).

---

## 4. Puntos de referencia

### 4.1 Decisión **[Decidido]**

El punto de referencia es **configurable** (§2 del contexto: el centro de imagen ≠ el eje del receptor ≠ el centro del diafragma). La calibración tiene un diccionario `reference_points` y un `default_reference`.

| Nombre | Dónde está | Coordenadas | Estado |
|---|---|---|---|
| `sensor_center` (por defecto) | Derivado, **no se guarda en el JSON** | `((W − 1)/2, (H − 1)/2)` en píxeles de sensor, con W y H del tamaño del sensor | `confirmed` en la RASA; en SFEL es solo el valor por defecto, no el eje del telescopio |
| `field_stop` | JSON (valor de partida) y sesión | Valor de partida, con su fecha y fuente (ejemplo: (1964,5; 1159,7) en la sesión de Matar, 28/10/2026); el valor **de la sesión** lo mide `fitFieldStop` (§7) | `measured` |
| `receiver_axis` | JSON, SFEL | Igual al centro del sensor (`equals: "sensor_center"`, derivado, §10.1) | **`assumed`**, usable, marcado como supuesto en la salida. **[Decidido, 24/12/2026]** con un offset del C-SPAD distinto de 0, 0 pasa a ser el centro del C-SPAD (§4.4) |
| Punto manual de la GUI | No se guarda | Va en la configuración de la ejecución | — |

- **Convención del píxel [Decidido].** `((W − 1)/2, (H − 1)/2)` con (0,0) en el centro del píxel superior izquierdo. Es la de `dpot` (`sfelReceiverCamera()` usa `(3840 − 1)/2` y `(2160 − 1)/2`) y la de `fuente_fotogramas.md`. El centro se calcula del tamaño del sensor y no se guarda, para que nunca contradiga a `sensor.width_px/height_px`.
- **«Centro de imagen» es el del sensor, llevado al fotograma [Decidido].** Con un recorte, el centro del fotograma deja de coincidir con el eje de la RASA (§2 del contexto). Sin recorte son el mismo punto.
- **`receiver_axis` con `status: "assumed"` [Decidido]** (respuesta del ROA, 30/11/2026: el píxel del C-SPAD se desconoce y debe **suponerse centrado**, que es como debería estar). Vale el centro del sensor, es **usable** como referencia y la salida lo marca siempre como supuesto (§4.3). No es una medida: cuando el ROA mida el píxel del C-SPAD se sustituye por coordenadas con `status: "measured"`. Un punto con `status: "unknown"` sigue sin ser usable: elegirlo es un error de configuración y el enlace falla con un mensaje claro (§12).
- **`field_stop` es un dato de sesión [Decidido].** El §2 da un desplazamiento de (+45…+53, +41…+80) px respecto al centro, es decir, hasta ~40 px en y (~3″ en SFEL, a 0,0758″/px) entre sesiones. El ROA lo explica (30/11/2026): el diafragma **no está del todo sujeto y se mueve un poco**; su posición es un dato medido, no fijo. Por eso la posición válida es la **de la sesión** (la mide `fitFieldStop`, §7) y el JSON guarda solo el **valor de partida**, con su fecha y su fuente, para cuando no hay medida de sesión.

### 4.2 Nombres reservados y `frame_center` **[Decidido]**

`sensor_center` y `frame_center` son nombres **reservados** y derivados: el JSON no puede definirlos (error de validación, §10). `frame_center` es el centro del fotograma `((w − 1)/2, (h − 1)/2)` con w y h del fotograma entregado, y está disponible para quien quiera el centro de un recorte (por ejemplo, un recorte centrado sobre el objetivo). No es el por defecto.

### 4.3 La salida dice qué referencia se usó **[Decidido]**

El resultado incluye siempre el **nombre** de la referencia y sus **coordenadas en píxeles del fotograma** (después de recorte y reducción), de modo que el ROA nunca tenga que adivinar respecto a qué se mide. Incluye además su **estado** (`confirmed`, `measured`, `assumed`…) y su **origen** (`json`, `session`, `manual`, `derived`): una referencia `assumed` (`receiver_axis`) o un `field_stop` que viene del valor de partida del JSON, y no de una medida de la sesión, se ven como tales en la salida **[Decidido]**. El formato exacto es de la issue «Contrato de salida».

### 4.4 Centro del C-SPAD y offset configurable **[Decidido, 24/12/2026]**

**Requisito (ROA, 16/12/2026):** el campo del C-SPAD es de 73″ × 73″ (≈ 963 px en la ASI585MC) y su recuadro va centrado por defecto, con un offset configurable en Az/El, porque el C-SPAD nunca está del todo centrado en el diafragma. Solo afecta al SFEL. La forma de lo siguiente es **[Decidido, 24/12/2026]**.

1. **Bloque `cspad` en el JSON** (§10.1): `field_arcsec` = [73, 73], con fuente y fecha (ROA, 16/12/2026), y `offset_arcsec` = { `daz_cos_el`, `del` } respecto al eje del receptor (`receiver_axis`), por defecto (0, 0). El offset va en unidades del cielo, como el desvío de la salida, y con su mismo signo: es la posición del centro del C-SPAD **menos** la del eje (objeto − referencia, D2).
2. **Centro del C-SPAD en píxeles** = `receiver_axis` + el offset convertido a píxeles con la **inversa** de la conversión px → arcsec de §2.2 (`sky_to_px`, §11; escala y giro de la cámara, `mirrored` incluido), en píxeles de sensor completo. Después se le aplican el recorte (§5.1) y la reducción (§6) como a cualquier otro punto.

```
ux = dAzCosEl*cos(r) - dEl*sin(r)            # inversa de §2.2, en arcsec
uy = dAzCosEl*sin(r) + dEl*cos(r)
dx = (c.mirrored ? -ux : ux) / c.escala      # px
dy = -uy / c.escala                          # dy > 0 = hacia abajo = hacia -El
centro_cspad = receiver_axis + (dx, dy)
```

   **Ejemplo (SFEL, 0,0758″/px, giro +1,0°, offset (+5″, −3″)).** cos 1° = 0,999848 y sin 1° = 0,017452. ux = 5·0,999848 − (−3)·0,017452 = 5,0516″ y uy = 5·0,017452 + (−3)·0,999848 = −2,9123″. Entonces dx = 5,0516 / 0,0758 = +66,64 px y dy = 2,9123 / 0,0758 = +38,42 px. Con `receiver_axis` en (1919,5; 1079,5), el centro del C-SPAD queda en **(1986,14; 1117,92)**. Ida y vuelta: con esos (dx, dy), la fórmula de §2.2 devuelve (+5,000″; −3,000″).
3. **El offset del JSON es el valor de partida.** La sesión puede cambiarlo (por ejemplo, desde la GUI) sin guardarlo en el JSON, igual que el punto manual (D3). Para ello `BindOptions` lleva un `cspad_offset_arcsec` opcional (§11); si está, manda sobre el del JSON.
4. **`receiver_axis` como punto de referencia pasa a ser el centro del C-SPAD** (el eje supuesto más el offset). Con offset 0, 0 no cambia nada respecto a lo aprobado (centro del sensor, `assumed`). `sky_to_px` y `deviation_between` (§11) las usa también la salida del haz (`contrato_salida.md`, punto de apuntado y corrección). Motivo: los ecos se reciben en el C-SPAD, así que el desvío que interesa al ROA es el medido respecto a su centro. La salida sigue indicando el nombre y las coordenadas de la referencia usada (§4.3); con offset distinto de 0, 0 el estado sigue siendo `assumed` (el offset es un valor configurado, no una medida). Alternativa considerada en D15.

---

## 5. Recorte `StartX/StartY` y volteo de adquisición

### 5.1 Recorte **[Decidido]**

Todos los puntos del JSON se guardan en **píxeles de sensor completo**. Al enlazar con una serie, el recorte se aplica al punto:

```
p_fotograma = p_sensor - (StartX, StartY)            # enteros, exacto
```

- Si el punto cae **fuera** del fotograma (x < −0,5, x > w − 0,5, y < −0,5 o y > h − 0,5), el enlace avisa (`warnings`) con el nombre del punto y su posición. Un punto fuera es utilizable matemáticamente, pero el operador debe saberlo. [Decidido]: no es un error, porque una referencia fuera de un recorte pequeño es legítima (centro del sensor con el recorte en una esquina).
  - El borde está en −0,5 y w − 0,5 (y h − 0,5): el píxel 0 va de −0,5 a 0,5 y el último, de w − 1,5 a w − 0,5, que es la convención de centro de píxel de §4 y la de la carga (§10.2). El punto (0, 0) o (w − 1, h − 1) está dentro. Se comprueba sobre el fotograma completo, antes de reducir (§6). **[Decidido, 24/12/2026]**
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

**Si un fotograma llega con otro volteo [Decidido, por la decisión 11]:** la calibración deja de valer (el signo de x y del giro cambian). `calibration` **retiene los arcsec** y publica solo píxeles con el estado `calibration_mismatch`. No se compensa automáticamente. Razón: el §3 del contexto dice que DegorasASI es configurable y puede cambiar el volteo; un error de signo silencioso es peor que no publicar el valor. La compensación automática queda para más adelante (§16, internas).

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

**Posición de sesión y valor de partida [Decidido]** (ROA, 30/11/2026: el diafragma se mueve un poco). El círculo del JSON es el **valor de partida**, con fecha y fuente. Si la sesión aporta su propia medida (`fitFieldStop`, pasada en píxeles de sensor completo como opción de enlace; nombre propuesto en §11: `BindOptions::session_field_stop`), **manda la de la sesión** y no se escribe en el JSON; la salida indica el origen (§4.3). Sin medida de sesión se usa el valor de partida, marcado como tal.

---

## 8. Elevación, dAz y cénit

### 8.1 De dónde sale la elevación **[Decidido]**

| Modo | Fuente de El | Marca | Nota |
|---|---|---|---|
| Estrellas | **Calculada** con `pointing::toHorizon`, a partir de la hora UTC, la posición de catálogo y `sfelSite()` (§3 del contexto) | `computed` | Se sustituirá por SuperNOVAS en la issue 17 (§9 del contexto) |
| Satélite y haz (operación) | Del **encoder** de la montura, **con cada fotograma** (el ROA lo prevé así, 30/11/2026) | `encoder` | Hoy no hay Az/El de la montura por fotograma (§3 del contexto); queda el hueco preparado |
| Experimentos | **Manual**, configurada | `manual` | Siempre marcada, para que no se confunda con una medida |

**[Decidido]** (respuesta del ROA, 30/11/2026): en operación la elevación debería llegar con cada fotograma. **Sin ella solo se da la corrección en cielo** (`dAzCosEl`, `dEl`); **con ella, también la de encoder** (`dAz`). Con estrellas se calcula a partir de la hora del fotograma; el ROA lo considera un cálculo trivial.

`toHorizon` es suficiente para cos(El): su error (refracción ~1′, nutación ~17″, §9 del contexto) cambia dAz en un `tan(El) · δEl` relativo, que a 45° con 1′ de error es el 0,03 %. Solo importa cerca del cénit. **No es válido para un modelo de apuntado absoluto**, y por eso no se usa para eso.

### 8.2 Qué se publica sin elevación **[Decidido]**

`dAzCosEl` y `dEl` se publican siempre que haya calibración. **`dAz` queda ausente, con un motivo** (los nombres son los de `DazReason` en §11):

| Motivo (`DazReason`) | Cuándo |
|---|---|
| `None` | `dAz` calculado |
| `ElevationUnavailable` | No hay elevación (fuente sin datos de montura, hora desconocida en estrellas…) |
| `NearZenith` | La elevación supera el umbral (§8.3) |
| `CalibrationWithheld` | No se publican arcsec (§12) |

Ningún valor se inventa ni se rellena con un cero: ausente es ausente.

### 8.3 Cerca del cénit **[Decidido]**

`dAz = dAzCosEl / cos(El)` amplifica el desvío por 1/cos(El): ×1,41 a 45°, ×11,5 a 85°, ×115 a 89,5° (tabla de §2.3). El umbral es **configurable**, con **85° por defecto**: con la elevación por encima del umbral (`max_elevation_for_daz_deg` en §11), `dAz` queda ausente con el motivo `NearZenith`. `dAzCosEl` se sigue publicando (es un ángulo real sobre el cielo, no se amplifica).

**[Decidido]** (30/11/2026): el umbral cerca del cénit **sigue siendo configurable, sin más**; el ROA no fija un límite ni se le pregunta más. El 85° es solo el valor por defecto (un valor propuesto que Juan acepta; no es un dato del ROA) y cada instalación lo ajusta en las opciones de enlace (`BindOptions`, nombre propuesto en §11). La razón de fondo (la montura alt-az no puede seguir cerca del cénit porque el acimut se hace singular) es conocimiento general de este tipo de montura, no un dato del ROA.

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

Consecuencias: despreciable cerca del centro, donde trabaja el bucle (menos de 0,25″ a 2′ del centro con El = 80°); en la RASA, a 1° del centro con El = 60°, unos 54″ (hasta 63″). Si el desvío medido supera unos pocos arcmin, el resultado se marca como «lejos del centro»: el umbral lo decide la issue de salida. El test 13 de §14 recoge esta comprobación y se implementará con el código.

---

## 9. Incertidumbres

**Decisión [Decidido]:** las incertidumbres van **en el JSON** (campo `sigma` de cada parámetro, con su `sigma_kind`) y en una **función que calcula la cota**; **no se publican por fotograma**. **La cota es solo informativa [Decidido]** (ROA, 30/11/2026): el objetivo es trabajar **al nivel del arcosegundo** y no hace falta afinar más; no es un intervalo de confianza.

**Tipos de σ [Decidido]:** `budget` (presupuesto de error, dominado por un sesgo supuesto en el centroide de estrellas saturadas; receptor: escala y giro) y `dispersion_1sigma` (dispersión 1σ de las medidas; RASA: giro, de cuatro medidas, y escala, entre campos). La fórmula de abajo mezcla los dos tipos como si fueran independientes y del mismo orden, así que la cota resultante **no es una 1σ estricta** cuando interviene algún `budget` (SFEL).

### 9.1 Fórmula **[Decidido]**

Con el desvío en el cielo `d` (en arcsec), la escala `s` y el giro `r`, y suponiendo errores independientes:

```
sigma_giro   = |d| * sigma_r             # sigma_r en radianes: el giro rota el vector, el error es perpendicular
sigma_escala = |d| * sigma_s / s
sigma_cal    = sqrt(sigma_giro^2 + sigma_escala^2)     # arcsec; relativo: sqrt((sigma_s/s)^2 + sigma_r^2)
```

Si falta alguna σ (`null`), `sigma_cal` es una **cota inferior** y el resultado lo marca (`complete = false`). La RASA ya tiene σ de escala (0,0003″/px, 1σ entre campos), así que su cota es completa. Además, la cota (`calibration_bound`, §11) devuelve `statistical = true` solo si **todas** las σ usadas son `dispersion_1sigma` (RASA); con el SFEL es `false` (presupuesto).

### 9.2 Cota por cámara (diferencias finitas sobre `frameToMount` con las σ del §2)

| Caso | \|d\| (″) | Por giro (″) | Por escala (″) | Total (″) |
|---|---|---|---|---|
| SFEL, centroide (2000,0; 1000,0) | 8,576 | 0,030 | 0,034 | **0,045** (0,53 %) |
| SFEL, esquina del campo | 166,929 | 0,583 | 0,661 | 0,881 (0,53 %) |
| RASA, centroide (3500,0; 2000,0) | 746,977 | 1,173 | 0,116 | **1,179** (0,158 %) |
| RASA, 100 px del centro | 193,250 | 0,304 | 0,030 | 0,305 (0,158 %) |
| RASA, esquina del campo | 7260,109 | 11,404 | 1,127 | 11,460 (0,158 %) |

Las filas de la RASA (escala 1,9325″/px, σ = 0,0003, giro σ = 0,09°) se han recalculado con la fórmula de §9.1, que es lineal en `|d|`; el término de giro de la versión anterior se comprobó por diferencias finitas sobre `frameToMount`. Relativo: √((0,0003/1,9325)² + (0,09°·π/180)²) = 0,158 %, dominado por el giro. Con el SFEL son budgets, no 1σ.

### 9.3 Por qué no se publica por fotograma

El error de la calibración (≈ 0,05″ típico en SFEL) es **mucho menor** que la incertidumbre del **punto de referencia**: el diafragma se mueve unos 3″ entre sesiones y el eje del C-SPAD es un supuesto (§4). Publicar una σ de calibración daría una falsa sensación de precisión, y el objetivo del ROA es el arcosegundo. Además, el 0,53 % de SFEL equivale a un píxel (0,0758″) solo a partir de ~14″ (~190 px) de desvío. Las σ sirven para los tests y la memoria de I+D (error sistemático acotado), y se añadirían a la salida solo si el ROA lo pide, como campo opcional que no cambia este contrato.

---

## 10. Formato JSON y validación

### 10.1 Estructura **[Decidido]**

Un solo fichero con un diccionario por `camera_id`. Cada parámetro con incertidumbre o estado lleva `{value, sigma, sigma_kind, status, measured_on, source}`; los exactos (tamaño del sensor, volteo, `mirrored`) van planos. El patrón Bayer lleva `{value, status, source}` (sin σ). `sigma: null` significa **desconocida** y entonces no hay `sigma_kind`. `sigma_kind` es `budget` o `dispersion_1sigma` (§9). `measured_on` es la fecha de la medida (`AAAA-MM-DD`) o `null` si se desconoce; `source` dice de dónde sale el valor. Cada cámara lleva su `validity` (**[Decidido]**: valores provisionales hasta la calibración del ROA con el sistema óptico nuevo). El fichero no contiene rutas ni datos personales.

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
      "arcsec_per_px": { "value": 1.9325, "sigma": 0.0003, "sigma_kind": "dispersion_1sigma", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "calibración de Ángel Vera (ROA), series del 28/10/2026" },
      "roll_deg":      { "value": -0.76, "sigma": 0.09, "sigma_kind": "dispersion_1sigma", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "calibración de Ángel Vera (ROA), series del 28/10/2026" },
      "validity": { "status": "provisional", "note": "Provisional hasta la calibración del ROA con el sistema óptico nuevo (respuesta de Ángel, 30/11/2026)" },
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
      "arcsec_per_px": { "value": 0.0758, "sigma": 0.0003, "sigma_kind": "budget", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "calibración de Ángel Vera (ROA), series del 28/10/2026" },
      "roll_deg":      { "value": 1.0, "sigma": 0.2, "sigma_kind": "budget", "status": "confirmed",
                         "measured_on": "2026-10-28", "source": "calibración de Ángel Vera (ROA), series del 28/10/2026" },
      "validity": { "status": "provisional", "note": "Provisional hasta la calibración del ROA con el sistema óptico nuevo (respuesta de Ángel, 30/11/2026)" },
      "default_reference": "sensor_center",
      "reference_points": {
        "field_stop":    { "x_px": 1964.5, "y_px": 1159.7, "status": "measured", "measured_on": "2026-10-28",
                           "source": "valor de partida: dpot_spot, sesión de Matar; la posición de cada sesión la mide fitFieldStop" },
        "receiver_axis": { "equals": "sensor_center", "status": "assumed",
                           "source": "supuesto del ROA (Ángel Vera, 30/11/2026): SPAD centrado" }
      },
      "cspad": {
        "field_arcsec":  { "value": [73, 73], "sigma": null, "status": "confirmed", "measured_on": "2026-12-16",
                           "source": "ROA (Jesús Relinque), 16/12/2026: valor comunicado, no medido por nosotros" },
        "offset_arcsec": { "daz_cos_el": 0.0, "del": 0.0, "status": "assumed",
                           "source": "centrado por defecto (ROA, 16/12/2026); respecto a receiver_axis, en unidades del cielo" }
      }
    }
  }
}
```

Reglas del formato:
- **`schema_version`** es un entero. Se acepta la misma versión mayor; una versión mayor distinta se rechaza.
- **Nombres de los parámetros con la unidad** (`arcsec_per_px`, `roll_deg`, `x_px`), como en `dpot`.
- **Puntos de referencia** en píxeles de sensor completo, con (0,0) en el centro del píxel superior izquierdo (§4). `radius_px` es opcional en `field_stop`. Un punto lleva coordenadas (`x_px`, `y_px`) **o** `equals: "sensor_center"` (alias derivado, para que nunca contradiga al tamaño del sensor, como en D3); nunca las dos. [Decidido] el mecanismo `equals` y los nombres de campo del JSON (`sigma_kind`, `measured_on`, `validity`); `statistical` y `session_field_stop` son nombres propuestos en §11; [Decidido] que `receiver_axis` valga el centro del sensor con `assumed`.
- **`measured_on` y `source` en cada valor [Decidido]** (D16): fecha de la medida y de dónde sale. **`measured_on` solo es obligatorio cuando `status` es `measured` o `confirmed` [Decidido]**: si falta o es `null`, la carga avisa. Con `assumed` o `unknown` no se exige ni se avisa (un supuesto no tiene fecha de medida; por eso `receiver_axis` no la lleva). Con `status` `pending` tampoco se exige `measured_on`. [Decidido]
- **Fecha de la escala y del giro (SUPUESTO):** `2026-10-28` en las dos cámaras, con `source` «calibración de Ángel Vera (ROA), series del 28/10/2026». **Pendiente de confirmar con el ROA** (es la de las series de la calibración que nos consta; no la ha confirmado Ángel). Mientras tanto la fecha no se marca como dudosa en el JSON: la nota vive aquí y en §16.
- **Bloque `cspad` (solo SFEL) [Decidido, 24/12/2026]; lo que dice el ROA es Requisito (ROA, 16/12/2026):** `field_arcsec` (73″ × 73″) y `offset_arcsec` (`daz_cos_el`, `del`, en arcsec del cielo, respecto a `receiver_axis`; por defecto 0, 0), cada uno con `status` y `source`. Cómo se pasa a píxeles, en §4.4. La RASA no lleva `cspad`.
- **`default_reference`** es `sensor_center` o el nombre de un punto de `reference_points`.
- **Patrón Bayer** con `status: "pending"` para la ASI585MC **[Decidido]**: el valor `RGGB` está declarado pero por confirmar (§10 del contexto).
- **Ubicación del fichero:** la da la configuración (ruta relativa a la raíz del repo o pasada por el usuario). Sin rutas absolutas ni letras de unidad. Va en el repo porque no contiene datos personales.

### 10.2 Validación al cargar **[Decidido]**: se valida al cargar; las comprobaciones concretas siguen como **[Propuesta]** (ver §15)

La carga **no lanza excepciones** y devuelve **todos** los problemas, no solo el primero (§11). Errores (la calibración de esa cámara no se carga) y avisos (se carga).

| Comprobación | Resultado |
|---|---|
| JSON mal formado o `schema_version` ausente o con otra versión mayor | Error de todo el fichero |
| Falta un parámetro físico obligatorio (`sensor`, `acquisition_flip`, `mirrored`, `arcsec_per_px`, `roll_deg`) | Error de esa cámara; **no hay valores por defecto** |
| Falta `sensor.pattern` (el patrón de color es obligatorio, también en las cámaras monocromas: `none`) | Error de esa cámara; no hay valor por defecto **[Decidido, 24/12/2026]** |
| `arcsec_per_px.value ≤ 0`, número no finito, `sigma < 0` (o `null`: permitido), tamaño ≤ 0 | Error |
| `sigma` no nula sin `sigma_kind`, `sigma_kind` fuera de `budget/dispersion_1sigma`, o `sigma_kind` con `sigma: null` | Error |
| Valor sin `source` o con `source` vacío; `measured_on` mal formada (no `AAAA-MM-DD`) | Error |
| `measured_on` ausente o `null` con `status` `measured` o `confirmed` | Aviso («sin fecha de medida»). Con `assumed`, `unknown` o `pending`, ni se exige ni se avisa |
| `validity` ausente | Aviso; la calibración se trata como **provisional** (solo `validity.status = final` la hace definitiva) **[Decidido, 24/12/2026]**. Con `validity.status` fuera de `provisional/final`, error |
| `acquisition_flip` fuera de `none/horizontal/vertical/both`, `status` fuera de su lista, `pattern.value` fuera de `none/RGGB/GRBG/GBRG/BGGR` | Error |
| `camera_id` repetido | Error; no se carga **ninguna** de las entradas repetidas (con dos no se sabe cuál vale) **[Decidido, 24/12/2026]** |
| Clave repetida dentro de un objeto | Aviso; vale la **última** **[Decidido, 24/12/2026]** |
| Parámetro físico con `status: "unknown"` | Error (sin valor no hay calibración) |
| `default_reference` que no existe | Error |
| `default_reference` ausente | Aviso; se usa `sensor_center` (§4.1) **[Decidido, 24/12/2026]** |
| `default_reference` que apunta a un punto `unknown` | Aviso («la referencia por defecto no tiene posición»); al enlazar, el estado será `ReferenceUnusable` (§12) **[Decidido, 24/12/2026]** |
| Punto de referencia con nombre reservado (`sensor_center`, `frame_center`) | Error |
| Punto de referencia con `status: "unknown"` y coordenadas o `equals`; o con otro estado y sin coordenadas ni `equals` | Error |
| Punto con coordenadas **y** `equals`, o con un `equals` distinto de `sensor_center` | Error |
| Punto de referencia fuera del sensor | Aviso |
| Clave desconocida (por ejemplo, `roll_dg`) | Aviso: caza erratas, y no se ignora en silencio |
| `\|roll_deg\| > 10°` | Aviso (los dos giros reales son de ~1°) |
| `cspad` en una cámara sin `receiver_axis` (por ejemplo, la RASA) | Aviso; se ignora **[Decidido, 24/12/2026]** |
| `cspad` sin `field_arcsec` (es obligatorio dentro de `cspad`) | Error **[Decidido, 24/12/2026]** |
| `cspad.field_arcsec` con algún valor ≤ 0 o no finito | Error **[Decidido, 24/12/2026]** |
| `cspad.offset_arcsec` ausente | Se toma `(0, 0)` **[Decidido, 24/12/2026]** |
| `cspad.offset_arcsec` no finito | Error **[Decidido, 24/12/2026]** |

### 10.3 Cómo rellena el ROA el JSON **[Decidido]**

Los valores actuales son **provisionales** hasta que el ROA calibre con el sistema óptico nuevo (D16). Cuando lo haga, solo tiene que editar el fichero, sin tocar código. Para cada parámetro:

| Campo | Qué poner |
|---|---|
| `value` | El valor medido, en la unidad del nombre (`arcsec_per_px` en arcsec por píxel, `roll_deg` en grados, `x_px`/`y_px` en píxeles de sensor completo, con (0,0) en el centro del píxel superior izquierdo) |
| `sigma` | La incertidumbre en la misma unidad, o `null` si no se conoce |
| `sigma_kind` | `dispersion_1sigma` si es la dispersión 1σ de las medidas (entre campos o entre medidas); `budget` si es un presupuesto de error. Obligatorio si `sigma` no es `null` |
| `status` | `confirmed` (lo da el ROA), `measured` (medido en una sesión), `assumed`, `pending` o `unknown` |
| `measured_on` | Fecha de la medida, `AAAA-MM-DD`, o `null`. Se espera con `measured` y `confirmed`; con `assumed` o `unknown` se omite |
| `source` | De dónde sale: método, sesión, quién y cuándo lo comunicó |

Pasos al recalibrar:
1. Cambiar `value`, `sigma`, `sigma_kind`, `measured_on` y `source` de `arcsec_per_px` y `roll_deg` de **esa cámara**, con la fecha de la nueva medida.
2. Si se mide el píxel del C-SPAD, sustituir `receiver_axis` por `{ "x_px": …, "y_px": …, "status": "measured", "measured_on": "…", "source": "…" }` (quitando `equals`).
3. Cuando la calibración sea la definitiva, poner `validity.status` en `final`.
4. No cambiar el tamaño del sensor, `acquisition_flip`, `mirrored` ni el `camera_id` sin hablarlo: afectan a la comprobación de §12.
5. Cargar el fichero con la validación de §10.2: informa de todos los errores y avisos (por ejemplo, un `sigma` sin `sigma_kind` o una fecha mal escrita) sin lanzar excepciones.

La posición del diafragma **no** se rellena a mano en cada sesión: la mide `fitFieldStop` (§7). Solo el valor de partida de `field_stop` vive en el JSON.

**Prueba de coherencia no incluida.** La escala también sale de `206,265 · píxel_µm / focal_mm`, pero no se usa como restricción: la focal real del SFEL (~7,89 m, no los 7,2 m nominales, §2 del contexto) la dificulta, y la escala medida manda. El campo `pixel_um` es solo informativo.

---

## 11. Interfaz **[Propuesta]** (pendiente de la revisión de los programadores)

C++20, sin implementación, nombres provisionales. Reutiliza `dpot::pointing::CameraModel` y `frameToMount`; no modifica `dpot` (D12).

```cpp
namespace calibration {

enum class ParamStatus { Confirmed, Measured, Assumed, Pending, Unknown };
enum class ElevationSource { Computed, Encoder, Manual };
enum class SigmaKind { Budget, Dispersion1Sigma };       // §9
enum class ReferenceOrigin { Json, Session, Manual, Derived };   // §4.3
enum class DazReason { None, ElevationUnavailable, NearZenith, CalibrationWithheld,
                       InvalidInput };            // centroide o resultado no finitos
enum class CalibrationState {
    Ready,                // arcsec publicables
    Missing,              // el camera_id no figura en el JSON: solo píxeles (§12)
    Mismatch,             // la serie no casa con la calibración: arcsec retenidos (§12)
    MismatchAccepted,     // accept_mismatch explícito: arcsec publicados y marcados
    ReferenceUnusable,    // el punto elegido es unknown o no existe: error de configuración
    InvalidOptions        // reduction_k < 1: el «error de configuración» de §13; arcsec retenidos
};

struct Param {
    double value;
    std::optional<double> sigma;
    std::optional<SigmaKind> sigma_kind;      // presente si y solo si sigma lo está
    ParamStatus status;
    std::optional<std::string> measured_on;   // AAAA-MM-DD; ausente = fecha desconocida
    std::string source;
};
struct Validity { std::string status; std::string note; };   // "provisional" | "final"

struct ReferencePoint {                       // en píxeles de SENSOR completo
    std::optional<double> x_px, y_px;         // ausentes si status == Unknown
    std::optional<double> radius_px;          // solo field_stop
    bool equals_sensor_center = false;        // alias derivado (receiver_axis, assumed)
    ParamStatus status;
    std::optional<std::string> measured_on;
    std::string source;
};

struct CSpad {                                // solo SFEL [Decidido, 24/12/2026, §4.4]; campo y offset: Requisito (ROA, 16/12/2026)
    std::array<double, 2> field_arcsec;       // 73 × 73
    double offset_daz_cos_el_arcsec = 0.0;    // respecto a receiver_axis, en unidades del cielo; valor de partida
    double offset_del_arcsec = 0.0;
    ParamStatus status;
    std::optional<std::string> measured_on;
    std::string source;
};

struct CameraCalibration {                    // una entrada de "cameras"
    std::string camera_id;
    int sensor_width_px, sensor_height_px;
    FlipMode acquisition_flip;                // el de fuente_fotogramas.md
    bool mirrored;
    Param arcsec_per_px, roll_deg;
    Validity validity;                        // provisional hasta la calibración del ROA con el sistema óptico nuevo
    std::string default_reference;
    std::map<std::string, ReferencePoint> reference_points;
    std::optional<CSpad> cspad;               // solo SFEL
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
    // posición del diafragma medida en la sesión (fitFieldStop), en px de SENSOR completo; manda sobre el valor de partida del JSON (§7)
    struct FieldStop { double x_px, y_px; std::optional<double> radius_px; };
    std::optional<FieldStop> session_field_stop;
    // offset del C-SPAD de la sesión (daz_cos_el, del), en arcsec del cielo; manda sobre el del JSON y no se guarda (§4.4)
    std::optional<std::pair<double,double>> cspad_offset_arcsec;
    bool accept_mismatch = false;                // §12
    double max_elevation_for_daz_deg = 85;       // §8.3
};

struct BoundCalibration {
    CalibrationState state;
    std::string camera_id;
    std::vector<std::string> reasons;            // por qué Missing / Mismatch / ReferenceUnusable / InvalidOptions
    std::vector<std::string> warnings;           // p. ej. punto de referencia fuera del fotograma
    std::string reference_name;                  // la salida lo repite (§4.3)
    std::optional<std::string> reference_requested;   // la pedida, si no se pudo usar: ReferenceUnusable o recorte que no cabe
    ParamStatus reference_status;                // p. ej. Assumed para receiver_axis (§4.3)
    ReferenceOrigin reference_origin;            // Json (valor de partida), Session, Manual o Derived
    bool provisional;                            // validity.status != "final" (sin validity, provisional, §10.2); la salida lo marca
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
    std::optional<ElevationSource> elevation_source;     // origen de la elevación usada, si dAz se calculó
};
struct Elevation { double rad; ElevationSource source; };

// (x, y): centroide en píxeles del fotograma (reducido si reduction_k > 1). No lanza; NaN o infinito -> todo ausente.
SkyOffset to_sky(const BoundCalibration&, double x, double y,
                 const std::optional<Elevation>&, const BindOptions&) noexcept;

// [Propuesta] Desvío de un centroide respecto a la referencia: en píxeles del fotograma y, si la calibración lo permite, en arcsec.
// Lo produce `to_deviation`, la función de conversión de `calibration`; es lo que recibe la máquina de estados (estados.md §11).
struct Deviation {
    double dx_px, dy_px;                              // centroide − referencia, en píxeles del fotograma (D1)
    std::string reference_used;                       // nombre de la referencia usada (§4.3)
    std::optional<std::string> reference_requested;   // si la referencia pedida no se pudo usar (ReferenceUnusable, o recorte que no cabe en el sensor)
    std::optional<SkyOffset> sky;                     // ausente sin escala utilizable; dAz ausente con DazReason (§8.2)
};
// Llama a `to_sky` y añade los píxeles y la referencia. Misma regla de robustez: NaN o infinito -> sin `sky` y sin lanzar.
Deviation to_deviation(const BoundCalibration&, double x, double y,
                       const std::optional<Elevation>&, const BindOptions&) noexcept;

// [Decidido, 24/12/2026] Inversa de §2.2: de (dAz·cos El, dEl) en arcsec a (dx, dy) en píxeles del fotograma (tras recorte y reducción); vacía si no hay modelo (Missing/Mismatch).
std::optional<std::pair<double,double>> sky_to_px(const BoundCalibration&, double dAzCosEl_arcsec, double dEl_arcsec) noexcept;

// [Decidido, 24/12/2026] Desvío del punto «from» respecto al punto «to» (objeto − referencia, D2), con la misma regla de robustez que to_deviation.
// [Decidido, 24/12/2026] Último parámetro `reference_used` (std::string, por defecto vacío): lo pone quien llama; la salida del haz usa "aim_point".
Deviation deviation_between(const BoundCalibration&, double x_from, double y_from, double x_to, double y_to,
                            const std::optional<Elevation>&, const BindOptions&,
                            std::string reference_used = {}) noexcept;

struct CalibrationBound {
    double sigma_arcsec;      // solo informativa (§9)
    bool complete;            // false si falta alguna sigma
    bool statistical;         // true solo si todas las sigma usadas son Dispersion1Sigma
};
CalibrationBound calibration_bound(const CameraCalibration&, double offset_arcsec) noexcept;   // §9

} // namespace calibration
```

- **`ElevationSource` y `SkyOffset::elevation_source` **[Decidido, 24/12/2026]**.** `to_sky` copia en `SkyOffset::elevation_source` el origen (`Computed`, `Encoder` o `Manual`, §8.1) de la elevación con la que ha calculado dAz; queda vacío si no se calculó. Así el resultado puede marcar de dónde sale la elevación.
- **`DazReason::InvalidInput` **[Decidido, 24/12/2026]**.** Cubre el centroide no finito o un resultado no finito (NaN o infinito): sin dAz, y sin cambiar el estado de la calibración.
- **`CalibrationState::InvalidOptions` **[Decidido, 24/12/2026]**.** Es el «error de configuración» de §13 para `reduction_k < 1`: no hay arcsec (se retienen, como en `Mismatch`) y `accept_mismatch` no lo salva (§12).
- **Nunca se construye un `CameraModel` por defecto [Decidido].** `dpot::pointing::CameraModel{}` vale 1″/px con el eje en (0,0), y daría números verosímiles pero falsos. Si no hay calibración cargada, `model` es `std::nullopt` y `to_sky` no devuelve arcsec.
- Los campos de `CameraModel` se rellenan **por nombre** (no por posición), para no depender del orden de `dpot`.
- `rasaCamera()` y `sfelReceiverCamera()` se usan **solo** en los tests (§14).

---

## 12. Qué pasa si el `camera_id` no tiene calibración o no casa con la serie

Es **la regla de seguridad** de este contrato: un desvío en arcsec equivocado es peor que no darlo, y el ROA lo integra en su bucle (§1 del contexto). El riesgo mayor es el factor ~25 entre las dos escalas (1,9325″/px y 0,0758″/px, §2). La fuente ya **abre y avisa** (`fuente_fotogramas.md` §3); aquí se decide qué hace el **núcleo** con la calibración.

Los nombres de la columna «Estado» son los de `CalibrationState` en §11 (nombres propuestos).

| Situación | Qué hace | Estado |
|---|---|---|
| `camera_id` sin entrada en el JSON | **Modo solo píxeles.** Nunca la calibración de otra cámara ni un `CameraModel` por defecto | `Missing` |
| Tamaño del fotograma distinto del sensor, y no es un recorte válido (§5.1) | Retiene arcsec, publica píxeles | `Mismatch` |
| Recorte que no cabe en el sensor de la cámara elegida | Retiene arcsec, publica píxeles | `Mismatch` |
| Recorte con volteo distinto de `none` (§5.2) | Retiene arcsec, publica píxeles | `Mismatch` |
| `acquisition_flip` de la serie distinto del esperado (§5.3) | Retiene arcsec, publica píxeles | `Mismatch` |
| `bin` distinto de 1 [Decidido] | Retiene arcsec, publica píxeles | `Mismatch` |
| Imagen en color (Bayer) con un `camera_id` monocromo, o al revés [Decidido] | Retiene arcsec, publica píxeles | `Mismatch` |
| Punto de referencia elegido `unknown`, inexistente o con posición no finita (§4) | Error de configuración; no se publican arcsec; el desvío en píxeles se mide respecto a `frame_center` **[Decidido, 24/12/2026]** | `ReferenceUnusable` |
| `reduction_k < 1` (§6, §13) | Error de configuración; retiene arcsec, publica píxeles **[Decidido, 24/12/2026]** | `InvalidOptions` |
| El operador lo acepta explícitamente (`accept_mismatch = true`) | **Publica arcsec**, marcados como no fiables | `MismatchAccepted` |

- **Estado visible [Decidido].** El estado se muestra al operador, incluido el motivo (`reasons`), en cada resultado mientras dure. No se pierde entre ejecuciones.
- **Qué no salva `accept_mismatch` **[Decidido, 24/12/2026]**.** Solo convierte `Mismatch` en `MismatchAccepted`. No salva `Missing`, `ReferenceUnusable` ni `InvalidOptions`: son errores de configuración o falta de calibración, no un desajuste que el operador pueda aceptar. Si hay a la vez referencia no usable y desajuste, el estado es `ReferenceUnusable` y los dos motivos van en `reasons`.
- **Con referencia no usable, `frame_center` **[Decidido, 24/12/2026]**.** Se mide respecto a `frame_center` (el centro del fotograma entregado, origen `Derived`), como ya dicen `contrato_salida.md` §4 y `estados.md`. El estado sigue siendo `ReferenceUnusable`, la referencia pedida se conserva en `reference_requested` y el motivo en `reasons`. Lo mismo si el recorte no cabe en el sensor y el punto no se puede llevar al fotograma.
- **Medida de sesión del diafragma **[Decidido, 24/12/2026]**.** `session_field_stop` solo sustituye a un `field_stop` **declarado en el JSON y usable**; no crea un `field_stop` que no exista ni sustituye a uno `unknown`. Lleva origen `Session` y estado `Measured`.
- **Punto manual **[Decidido, 24/12/2026]**.** `manual_reference` va en **píxeles del fotograma sin reducir de nuevo**: es el punto tal como lo ven los centroides (ya reducidos si `reduction_k > 1`), y no se reduce otra vez. Nombre `manual`, origen `Manual`, estado `Assumed`.
- **Aceptar el desajuste es explícito [Decidido].** Es un ajuste de la configuración de la ejecución (`accept_mismatch`, nombre propuesto en §11), **nunca** por defecto, y la salida lo marca con `MismatchAccepted`.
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
| `reduction_k ≤ 0` | Error de configuración al enlazar (estado `InvalidOptions`, §12) |
| `sigma` desconocida (`null`) | `calibration_bound` devuelve `complete = false` |
| JSON con `sensor` presente pero con una cámara inválida | Esa cámara no se carga; las demás sí. El resultado lleva los errores |
| Dos cámaras con el mismo `camera_id` | Error de validación |
| Fichero inexistente o ilegible | `LoadResult` con error; sin calibración (`Missing`) |
| Hay medida de sesión del diafragma | Manda sobre el valor de partida del JSON; la salida indica `session` (§7) |
| Referencia `receiver_axis` (`assumed`) | Se usa; la salida la marca como supuesta (§4.3) |

---

## 14. Cómo se probará

Los tests siguen la regla del proyecto: datos sintéticos de solución conocida y, si los hay, recortes reales en `tests/data/`. Se compila con ucrt64 y, si es posible, con clang64.

1. **Oráculo de `dpot`:** el JSON de las dos cámaras reproduce `rasaCamera()` y `sfelReceiverCamera()` (escala, giro, `mirrored`, eje por defecto) y los cuatro vectores cardinales de §2.3 con tolerancia 1e-9. **Excepción explicada:** la escala de la RASA del JSON es 1,9325″/px y la de `rasaCamera()` es 1,932 (diferencia de 0,0005″/px, +0,0259 %, D13). El test (a) compara la SFEL con 1e-9 y la RASA contra un oráculo con la escala corregida (`auto m = rasaCamera(); m.arcsecPerPixel = 1.9325;`) también con 1e-9, y (b) comprueba contra `rasaCamera()` sin corregir que la diferencia relativa de los vectores es 2,59e-4 con tolerancia 1e-6, de modo que cualquier otra discrepancia (giro, signo, eje) sigue detectándose.
2. **Ejemplos de §2.3:** cada fila de la tabla coincide con `frameToMount` y con el cálculo a mano de las filas en negrita (tolerancia 1e-3″).
3. **Verificación con Matar:** `to_sky` con el centroide (1689,6; 1607,6) y la referencia `sensor_center` da (−18,12″; −39,72″), frente a los (−18″; −40″) del ROA (tolerancia 0,5″). No usa imágenes: los datos son los de la documentación de `dpot`.
4. **Ida y vuelta sintética:** se elige un desvío conocido (dAz·cos El, dEl), el test calcula el píxel con la inversa de la matriz de giro, y `to_sky` devuelve el desvío elegido con error < 1e-9″, con giro positivo, negativo y cero, y con `mirrored` verdadero y falso.
5. **Recorte:** el mismo objeto con un recorte (`StartX`, `StartY`) y las coordenadas desplazadas da el mismo desvío que sin recorte (error < 1e-9″). Un punto que cae fuera del recorte genera aviso.
6. **Reducción k = 1, 2, 3 y 4 (§6):** el desvío en arcsec es invariante (error < 1e-9″). Se comprueba además que el centro del sensor se conserva y que `p_k` coincide con `rawToGrey` de `dpot` para k = 2.
7. **Volteo:** con `acquisition_flip` distinto del esperado, `Mismatch` y arcsec ausentes; con `accept_mismatch`, `MismatchAccepted` y arcsec presentes. Con recorte y volteo `horizontal` (RASA), arcsec retenidos.
8. **Cénit y elevación:** con El = 45°, el `dAz` coincide con la tabla de §2.3; con El en el umbral (85°), presente; con El = 85,0001°, `NearZenith`; **sin elevación, solo `dAzCosEl` y `dEl` y `dAz` con `ElevationUnavailable`**; con `Manual`, se marca `manual`; con elevación del encoder, `dAz` presente y marcado `encoder`; con el umbral cambiado en `BindOptions`, se respeta.
9. **Calibración ausente o incoherente:** `camera_id` inexistente → `Missing` y solo píxeles; `ASI585MC` con una imagen de 6248 × 4176 → `Mismatch` (el factor ~25); un recorte que no cabe → `Mismatch`.
10. **Validación al cargar:** una tabla de JSON con **un error cada uno** (falta `roll_deg`, escala ≤ 0, `schema_version` ajena, `camera_id` repetido, punto con nombre reservado, `receiver_axis` con coordenadas y `equals` a la vez, `sigma` sin `sigma_kind`, fecha mal escrita…) comprueba que se informa del error esperado y que la carga **no lanza**. Un JSON con varios errores informa de todos. Un JSON con un valor `measured` o `confirmed` sin `measured_on`, o sin `validity`, carga con aviso; un `assumed` o `unknown` sin `measured_on` carga sin aviso. `receiver_axis` con `assumed` e `equals` carga y es usable; con `unknown` no lo es. Casos de `cspad` (§4.4): `cspad` en la RASA carga con aviso y se ignora; `field_arcsec` con un valor ≤ 0 o `NaN`, o un `offset_arcsec` no finito, dan error de esa cámara.
11. **Cota de incertidumbre:** `calibration_bound` reproduce la tabla de §9.2 (RASA con σ = 0,0003 y SFEL; tolerancia 1 %): `complete = true`, `statistical = true` para la RASA y `false` para el SFEL (`budget`). En un JSON de prueba con `sigma: null`, `complete = false`.
12. **Robustez:** centroide `NaN` o infinito → todo ausente, sin lanzar; elevación fuera de rango → `ElevationUnavailable`.

13. **Aproximación plana (§8.4):** el test calcula, con la fórmula esférica exacta, el acimut y la elevación de un punto a un desvío (ξ, η) del plano tangente al centro del campo (ejes este y norte locales; `El = atan2(v_arriba, √(v_este² + v_norte²))`, equivalente a `asin(v_arriba/|v|)` y mejor condicionada cerca de 90°, `Az = atan2(v_este, v_norte)`), y compara `(Az·cos El_ref, El − El_ref)` con `(ξ, η)`. Comprueba: (a) con un desvío solo en acimut y ρ ≤ 10′, el error en dEl coincide con `ρ²·tan(El)/2` con un 1 % de tolerancia; (b) el máximo sobre 72 direcciones no supera `ρ²·tan(El)/√3` más un 2 % (con ρ = 10′ y El = 85° el tercer orden aporta un 1 %); (c) se hace para El = 30°, 60°, 80° y 85° y ρ = 30″, 2′ y 10′. Referencia de valores: la tabla de §8.4.
14. **Referencia y sesión:** `bind` con `receiver_axis` devuelve `reference_status = Assumed`; con `session_field_stop`, `reference_origin = Session` y las coordenadas de la sesión; sin él, `Json` (valor de partida). Un JSON con `validity: provisional` da `provisional = true`.

15. **Centro del C-SPAD (§4.4):** con el ejemplo de §4.4 (SFEL, 0,0758″/px, giro +1,0°, offset (+5″; −3″)), `bind` con `receiver_axis` da (1986,14; 1117,92) con tolerancia 0,01 px; con offset (0, 0) da el centro del sensor; con `cspad_offset_arcsec` en `BindOptions`, manda sobre el del JSON y no lo modifica; ida y vuelta con `to_sky` (error < 1e-9″), con giro positivo, negativo y cero y con `mirrored` verdadero y falso.

Los tests 1–4, 8–10, 13, 14 y 15 no necesitan ni imágenes ni SuperNOVAS.

---

## 15. Decisiones tomadas y alternativas descartadas

Pensado para la memoria de I+D. Juan tomó las 12 primeras decisiones el 2026-11-24; D13–D16 y el cierre de D2 recogen las respuestas del ROA del 30/11/2026.

| # | Decisión | Alternativas descartadas y motivo | Etiqueta |
|---|---|---|---|
| D1 | Reutilizar `frameToMount` con `(dx, dy)` = centroide − referencia elegida. `rasaCamera()` y `sfelReceiverCamera()` solo como oráculo de tests. Nunca construir un `CameraModel` por defecto: sin calibración cargada, «sin calibración». | *Reimplementar la rotación*: duplica código del ROA y obliga a probar otra vez el signo. *`starOffset` por cada punto*: solo conoce un eje, obligaría a reconstruir el `CameraModel` por punto. *`CameraModel{}` por defecto*: vale 1″/px con el eje en (0,0); daría números falsos pero verosímiles. | [Decidido] |
| D2 | Convención de giro y ejes como en §2.2, verificada con Matar (−18,12″ y −39,72″ frente a −18″ y −40″). Desvío = **objeto − referencia**, **confirmado por el ROA el 30/11/2026** (como en `dpot`). | *Referencia − objeto (la corrección a aplicar)*: no es lo que espera el ROA; descartada con su respuesta. | [Decidido] (convención, verificación y signo) |
| D3 | Referencia por defecto: centro del **sensor** llevado al fotograma, `((W−1)/2, (H−1)/2)` con la convención de `dpot`, **calculado** del tamaño del sensor y **no guardado**. Diccionario `reference_points` + `default_reference`. `receiver_axis` con `assumed` (centro del sensor, D15). `field_stop` medido, con valor de partida y fuente. El punto manual de la GUI no se persiste. | *Centro del fotograma por defecto*: con un recorte deja de ser el eje de la RASA. *Guardar el centro en el JSON*: podría contradecir al tamaño del sensor. *Un único `axisX/axisY` (el de `CameraModel`)*: no admite varios puntos con nombre. *Inventar una medida para el eje del receptor*: el píxel del C-SPAD se desconoce (§2 del contexto); se **supone** el centro y se marca `assumed`. *Persistir el punto manual*: son datos de la sesión, no de la cámara. | [Decidido] |
| D4 | Puntos en píxeles de sensor completo. `p_fotograma = p_sensor − (StartX, StartY)`, con aviso si cae fuera. Con recorte y volteo distinto de `none`, **no se publican arcsec**. | *Guardar los puntos en píxeles del fotograma*: dependería del recorte de cada serie. *Publicar con recorte y volteo*: no se sabe si `StartX/StartY` están antes o después del volteo; sin material de prueba. *Error si el punto cae fuera*: una referencia fuera de un recorte pequeño es legítima. | [Decidido] |
| D5 | Reducción de resolución por factor k: `p_k = (p + 0,5)/k − 0,5` y escala × k. La calibración no cambia con la resolución. | *Calibración por cada factor*: multiplica el JSON sin motivo. *Aproximar `p/k`*: desplaza medio píxel de k, de 0,25 px con k = 2. | [Decidido] |
| D6 | `acquisition_flip` y `mirrored` como campos distintos (§5.3). Si el volteo de un fotograma no es el esperado, arcsec retenidos. | *Un solo campo*: confunde el volteo de la cámara con la geometría óptica. *Compensar el volteo automáticamente*: un error de signo silencioso es peor que no publicar; queda para más adelante. | [Decidido] |
| D7 | Máscara del diafragma: opción B, **solo el círculo** en `field_stop`; `fitFieldStop` como herramienta offline. | *Máscara como imagen en el JSON*: no es un parámetro. *Calcularla en cada sesión*: `fieldMask` pide la media de muchos fotogramas, no sirve en el bucle de ~100 ms. | [Decidido] |
| D8 | Elevación: estrellas, calculada con `toHorizon` (se sustituirá por SuperNOVAS en la issue 17); satélite y haz, del encoder cuando exista; manual en experimentos, marcada. Sin El, `dAz` ausente con motivo. Cerca del cénit, umbral configurable (85° por defecto). En operación, la elevación llega con cada fotograma; sin ella solo corrección en cielo (D14). | *SuperNOVAS ya*: no hace falta para cos(El), el error de `toHorizon` solo pesa cerca del cénit. *Rellenar `dAz` con un cero o con un valor supuesto*: se inventaría el dato. *Umbral fijo*: el ROA no fija un límite; se deja configurable. | [Decidido] |
| D9 | Incertidumbres en el JSON y una función que calcula la cota; **no se publican por fotograma**. La cota es solo informativa (D13). | *Publicar `sigma_calibracion` por fotograma*: barato, pero no es campo mínimo del §5, y dar una σ de ~0,05″ ignoraría la incertidumbre de ~3″ del punto de referencia. *Monte Carlo*: sobra para un modelo lineal. | [Decidido] |
| D10 | Un solo JSON con diccionario por `camera_id`; `{value, sigma, status, source}` en los parámetros con incertidumbre o estado, incluido el patrón Bayer (`pending`). Validación sin excepciones, con todos los errores. | *Un fichero por cámara*: más ficheros para algo que se carga junto (§8.3 habla de «un fichero JSON»). *Valores por defecto en los parámetros físicos*: una errata como `roll_dg` pasaría en silencio con giro 0. *Fallar al primer error*: obliga a corregir de uno en uno. | [Decidido] |
| D11 | `camera_id` sin calibración o que no casa: **modo solo píxeles con estado visible**; nunca otra calibración. Aceptar el desajuste solo de forma explícita (`accept_mismatch`, §11). | *Fallar al abrir*: bloquearía experimentos con una cámara nueva. *Usar la calibración de otra cámara*: error ×25 en arcsec. *Publicar con aviso*: el aviso se pierde y el ROA integra el valor en su bucle. | [Decidido] |
| D12 | **No modificar `dpot`.** `calibration` lo envuelve. | *Añadir campos a `CameraModel` (`sigma`, `camera_id`, `flip`)*: rompe la copia idéntica al original y la PR #8 ya decidió no modificarlo. | [Decidido] |
| D13 | **Incertidumbres [Decidido, ROA 30/11/2026].** Escala de la RASA **1,9325 ± 0,0003″/px** (1σ entre campos, ±0,02 %). Cada σ lleva su tipo en `sigma_kind`: `budget` (receptor: escala y giro, presupuestos dominados por un sesgo supuesto en el centroide de estrellas saturadas) y `dispersion_1sigma` (RASA: giro, dispersión de cuatro medidas; escala, 1σ entre campos). La cota es solo informativa: el objetivo del ROA es el nivel del arcosegundo. El test-oráculo con `rasaCamera()` (1,932) admite la diferencia con tolerancia explicada (§14, test 1). | *Tratar todas las σ como 1σ*: es falso para el receptor. *Publicar la σ por fotograma*: ver D9. *Seguir con 1,932 (la de `dpot`)*: el ROA da 1,9325. | [Decidido] |
| D14 | **Elevación [Decidido, ROA 30/11/2026].** En operación llega con cada fotograma; sin ella solo corrección en cielo (`dAzCosEl`, `dEl`); con ella, también `dAz` (encoder). El umbral cerca del cénit sigue configurable, sin más. | *Calcular siempre la elevación nosotros*: en operación llega con el fotograma. | [Decidido] |
| D15 | **Diafragma y eje del receptor [Decidido, ROA 30/11/2026].** El diafragma se mueve un poco: su posición es dato de sesión (`fitFieldStop`) y el JSON guarda solo el valor de partida con fecha y fuente. `receiver_axis` pasa a `assumed` = centro del sensor, usable como referencia y marcado como supuesto en la salida (alias `equals: "sensor_center"` en el JSON, [Decidido]). | *`receiver_axis` `unknown` y no usable* (versión anterior): el ROA pide suponerlo centrado. *Guardar la posición de cada sesión en el JSON*: es un dato de sesión, no de la cámara. *Referencia = centro del sensor aunque haya offset del C-SPAD* **[Decidido, 24/12/2026]**: los ecos se reciben en el C-SPAD, así que la referencia debe seguir su centro (D17, §4.4). | [Decidido] (30/11/2026); la alternativa del offset, **[Decidido, 24/12/2026]** |
| D16 | **Validez [Decidido, ROA 30/11/2026].** Los valores son **provisionales** hasta que el ROA calibre con el sistema óptico nuevo (no se sabe cuánto variará a lo largo del año). Cada valor lleva fecha de medida (`measured_on`) y fuente (`source`), cada cámara su `validity`, y §10.3 explica el formato para que el ROA rellene el JSON. | *Dar los valores por definitivos*: contradice al ROA. *Sin fecha*: no se sabría qué valor es de cuándo. | [Decidido] |
| D17 | **C-SPAD con offset [Requisito (ROA, 16/12/2026); la forma es Decidido, 24/12/2026].** Campo de 73″ × 73″ y recuadro centrado por defecto con un offset configurable en Az/El (el C-SPAD nunca está del todo centrado en el diafragma). **[Decidido, 24/12/2026]** (1) Bloque `cspad` del SFEL en el JSON: `field_arcsec` = [73, 73] y `offset_arcsec` = { `daz_cos_el`, `del` }, en unidades del cielo, respecto a `receiver_axis`. (2) Centro del C-SPAD en píxeles = `receiver_axis` + el offset convertido con la inversa de px → arcsec (§4.4; ejemplo numérico incluido). (2 bis) Funciones de §11: `sky_to_px` (la inversa) y `deviation_between` (desvío entre dos puntos), que usa también la salida del haz. (3) El offset del JSON es el valor de partida; la sesión puede cambiarlo sin guardarlo (como el punto manual, D3). (4) `receiver_axis` como referencia pasa a ser el centro del C-SPAD; con offset 0, 0 no cambia nada. | *Offset en píxeles*: dependería de la escala y del giro, y no se leería en unidades del cielo, como el desvío. *Guardar el offset de cada sesión en el JSON*: es un dato de sesión. *Referencia = centro del sensor aunque haya offset*: ver D15. *Un nuevo punto de referencia `cspad_center` además de `receiver_axis`*: dos nombres para casi lo mismo, y los ecos se reciben en el C-SPAD. | [Decidido, 24/12/2026] (la forma); Requisito (ROA, 16/12/2026) (campo y offset) |
| — | `frame_center` como nombre reservado, derivado y seleccionable (§4.2). Es la referencia por defecto en modo `Missing`, y la salida indica siempre la referencia usada (§4.3). | *Solo `sensor_center`*: sin calibración no se conoce el sensor. | [Decidido] (2026-11-24) |
| — | Bin ≠ 1 y color/monocromo incoherente cuentan como `Mismatch`. | *Dejarlos pasar con aviso*: el mismo riesgo de calibración equivocada. | [Decidido] (2026-11-24) |
| — | `field_stop` como valor medido, con su fuente y su dispersión (~3″ entre sesiones), no como constante. | *Constante en el código*: la dispersión del §2 la contradice. | [Decidido] (2026-11-24) |
| — | Vocabulario de `status` (`confirmed`, `measured`, `assumed`, `pending`, `unknown`) y `sigma: null` como «desconocida». | *Un booleano `confirmado`*: no distingue lo medido con dispersión de lo supuesto. | [Decidido] |
| — | Comprobaciones de validación concretas de §10.2 (lista de errores y avisos), incluidos los nombres reservados, el aviso con `\|roll\| > 10°` y las de `sigma_kind`, `measured_on`, `source`, `validity` y `equals`. | — | [Decidido] la validación sin excepciones y con todos los errores; [Propuesta] las comprobaciones concretas |
| — | Aproximación plana de §8.4 (error `ρ²·tan(El)/2`, hasta `ρ²·tan(El)/√3` según la dirección; comprobada contra la fórmula esférica exacta, test 13) y marcar «lejos del centro». | *No acotarla*: en la RASA, a 1° del centro con El = 60° serían ~54″ (hasta 63″). *Fórmula esférica exacta en cada fotograma*: innecesaria cerca del centro, donde trabaja el bucle. | [Decidido] marcar «lejos del centro»; el umbral lo decide la issue de salida. La cota está comprobada (test 13) |
| — | Interfaz de §11 (tipos, `bind`, `to_sky`, `calibration_bound`). | — | [Propuesta] |
| — | `Deviation` y `to_deviation` (§11): agrupan el desvío en píxeles, la referencia usada (y la pedida si es `ReferenceUnusable`) y el `SkyOffset`, para que la máquina de estados nunca convierta (`estados.md` §9.2). | *Pasar a la máquina solo el `SkyOffset`*: no lleva el desvío en píxeles ni la referencia. *Que la máquina convierta*: mezcla estado y calibración | [Propuesta] |

---

## 16. Preguntas abiertas

### Para el ROA (Discord)

**Ninguna abierta.** Las cinco preguntas de la versión anterior las respondió Ángel el 30/11/2026 (`docs/contexto_proyecto.md` §2 y §12) y sus respuestas son decisiones de este documento: signo del desvío (D2), incertidumbres y escala de la RASA (D13), elevación y cénit (D14), diafragma y eje del receptor (D15), validez de la calibración (D16). Siguen aplazadas las dos preguntas de las internas (recorte con volteo; Bin 1 y patrón Bayer), que se llevarán al ROA cuando haga falta.

### Internas (las resolvemos nosotros)

- **Aplazadas, de las preguntas al ROA:**
  - Si `StartX/StartY` están en coordenadas del sensor antes o después del volteo, y qué volteo usará DegorasASI en operación con cada cámara (§5.2). Hasta entonces, con recorte y volteo no se publican arcsec.
  - Si la calibración se hizo con Bin 1 (Ángel lo iba a revisar; las imágenes muestran picos de 1020 = 4 × 255) y la confirmación del patrón RGGB (§3).
- **Pendiente:**
  - Prueba de los subplanos 2×2 sobre un PNG real de la ASI585MC para pasar el patrón de `pending` a `confirmed`.
  - **Confirmar con el ROA la fecha 2026-10-28** de la calibración de escala y giro (§10.1).
  - Medir el radio del diafragma con `dpot_spot` y fijar `radius_px` (§7). La posición ya no se acota entre sesiones: es dato de sesión (D15).
  - Cuando el ROA calibre con el sistema óptico nuevo: rellenar el JSON con su fecha y fuente (§10.3) y pasar `validity` a `final` (D16). Cuando mida el píxel del C-SPAD: sustituir `receiver_axis` (`assumed`) por coordenadas `measured`.
  - Implementar el test 13 de §14 (aproximación plana contra la fórmula esférica exacta). Contrastarla además con SuperNOVAS en la issue 17 es opcional.
  - Compensación automática del volteo (§5.3): solo si hace falta.
  - Qué formato exacto lleva en la salida el nombre y las coordenadas de la referencia usada (§4.3): es de la issue «Contrato de salida».
- **Fuera de este documento:** el formato del campo de estado de calibración en el JSON de salida, la máquina de estados (un recorte o un volteo nuevos a mitad de serie) y la señal de la montura; son de las issues 2, 4 y 5.
