# MEGADOCUMENTACIÓN: `frame_source`

Este documento explica, paso a paso, el módulo `frame_source` del proyecto Degoras Optical Tracking. Está pensado para que cualquiera pueda entenderlo, tenga o no conocimientos del proyecto.

## Índice

1. [Tipos básicos](#paso-1-tipos-básicos)
2. [Estructuras de datos](#paso-2-estructuras-de-datos)
3. [Conversión de escalas](#paso-3-conversión-de-escalas)
4. [Fase Bayer](#paso-4-fase-bayer)
5. [Lectura de los ficheros `.txt` de ASICap](#paso-5-lectura-de-los-ficheros-txt-de-asicap)
6. [Validación de geometría](#paso-6-validación-de-geometría)
7. [Horas de cada fotograma](#paso-7-horas-de-cada-fotograma)
8. [Interfaz común de fuentes](#paso-8-interfaz-común-de-fuentes)
9. [Fuente en memoria](#paso-9-fuente-en-memoria)
10. [Ritmo de reproducción](#paso-10-ritmo-de-reproducción)
11. [Secuencia de imágenes PNG](#paso-11-secuencia-de-imágenes-png)
12. [Tests bloqueantes](#paso-12-tests-bloqueantes)
- [Anexo: prueba de arranque](#anexo-prueba-de-arranque)
- [Resumen del estado](#resumen-del-estado)

---

## Glosario rápido

- **Fotograma (*frame*):** una imagen del cielo tomada por una cámara en un instante concreto.
- **Serie:** conjunto de fotogramas tomados en una misma sesión de captura.
- **ASICap:** el programa que controla la cámara y guarda las imágenes.
- **`.txt` de ASICap:** fichero de texto que acompaña a cada imagen con los ajustes de la cámara (exposición, ganancia, recorte...).
- **Recorte (ROI):** parte del sensor que se guarda. Su origen se indica con `StartX` y `StartY`.
- **Bayer:** mosaico de colores del sensor. Cada píxel solo ve rojo, verde o azul.
- **Hora de exposición:** el instante en que el sensor empezó a captar luz para ese fotograma.
- **Fuente de fotogramas:** cualquier origen de imágenes (carpeta de PNG, memoria, cámara). El resto del programa no necesita saber de dónde vienen.
- **`Corrupt` / `Fatal` / `EndOfSource`:** estados de lectura. `Corrupt` = este fotograma no sirve, pero se puede seguir. `Fatal` = la fuente no sirve y hay que reabrirla. `EndOfSource` = no quedan más fotogramas.
- **Excepción (en C++):** un error que "salta" y puede romper el programa. En este proyecto **nunca se lanza**: los errores se devuelven como datos.

**Convención de visibilidad.** "Pública" significa que otros módulos pueden usarla. "Privada" significa que solo se usa dentro de su fichero o de su clase. En el `.cpp`, lo que está en un `namespace { }` anónimo es privado a ese fichero.

---

## Paso 1: Tipos básicos

### Explicación

El proyecto necesita un vocabulario común. Este paso define las listas de opciones cerradas que usa todo lo demás: en qué orden viene el color del sensor, qué volteo tiene la imagen, cuál es la calidad de una hora, de dónde sale esa hora y cuál es el resultado de una lectura. Es como fijar las palabras de un idioma antes de escribir frases.

Estas listas evitan que cada módulo use cadenas de texto sueltas (`"RGGB"`, `"ok"`, etc) donde un error de tecleo pasaría desapercibido.

### Contenido

Son tipos, no funciones:

- `using TimePoint = std::chrono::system_clock::time_point;`: instante en UTC.
- `using Nanos = std::chrono::nanoseconds;`: duración en nanosegundos.
- `enum class PixelFormat { Mono, BayerRGGB, BayerGRBG, BayerGBRG, BayerBGGR };`
- `enum class FlipMode { None, Horizontal, Vertical, Both };`
- `enum class TimeQuality { Measured, Estimated, Unknown };`: `Measured` solo la dará DegorasASI en el futuro.
- `enum class TimeBasis { SeriesStartEnd, FramesCsv, SessionFolder, FileName, None };`
- `enum class ReadStatus { Ok, EndOfSource, Corrupt, Timeout, Fatal };`
- `enum class PaceMode { Fast, Realtime };` (se usa en el paso 10)

---

## Paso 2: Estructuras de datos

### Explicación

Este paso define las "fichas" que describen los datos. Hay cuatro:

- **`AcquisitionSettings`**: los ajustes de la cámara en un fotograma concreto (exposición, ganancia, temperatura).
- **`FrameTime`**: la hora de un fotograma, con su margen de error y de dónde sale.
- **`SeriesInfo`**: los datos que no cambian en toda la serie (cámara, tamaño, recorte, volteo).
- **`Frame`**: un fotograma completo, con su imagen y todo lo anterior.

La separación entre `SeriesInfo` y `Frame` evita repetir los datos de la serie en cada imagen: todos los fotogramas comparten una única copia.

### Por qué existe

Todo el proyecto necesita hablar de los mismos datos. Estas fichas son el formato común de intercambio.

### Contenido

`AcquisitionSettings`, `FrameTime`, `SeriesInfo` y `Frame` son estructuras sin lógica, salvo `Frame::view()`.

#### `cv::Mat Frame::view() const noexcept`

- **Visibilidad:** pública (método de `Frame`).
- **Recibe:** nada, solo el propio fotograma.
- **Devuelve:** una `cv::Mat` de tipo `CV_16UC1` que apunta a los mismos píxeles de `image.px`.
- **Qué hace:** da a los algoritmos de OpenCV acceso a la imagen sin copiarla. Una copia de una imagen de 26 MP ocuparía 52 MB y tardaría en hacerse; la vista no cuesta nada.
- **Advertencia:** la matriz es de solo lectura por convención. Como `Frame` se comparte entre módulos, escribir a través de la vista cambiaría la imagen para todos. Además, la vista deja de ser válida si el `Frame` se destruye.

**Casos excepcionales:**

| Caso | Respuesta |
|---|---|
| `image.px` vacío | Devuelve una `cv::Mat` vacía, sin error |
| Escribir a través de la vista | No lo controla el código; es una regla de uso |

---

## Paso 3: Conversión de escalas

### Explicación

Las cámaras de 8 bits dan valores de 0 a 255. Para que todas las imágenes del proyecto usen la misma escala, los valores de 8 bits se multiplican por 257 (así 255 pasa a 65535). Este paso tiene las funciones para ir de una escala a otra sin equivocarse con el número 257.

### Por qué existe

Los algoritmos de la librería `dpot` esperan la escala de 16 bits. Si cada módulo escribiera el 257 a mano, tarde o temprano alguno lo haría mal. Además, los umbrales de saturación de la cámara se dan en unidades originales, así que hay que poder pasar de un sistema a otro.

### Funciones

#### `std::uint32_t scale_factor(const Frame& frame) noexcept`

- **Visibilidad:** pública.
- **Recibe:** un fotograma.
- **Devuelve:** `257` si la imagen es de 8 bits, `1` si es de 16.
- **Qué hace:** elige el factor que corresponde a la profundidad del fotograma.

| Caso | Respuesta |
|---|---|
| `bitDepth` distinto de 8 | Devuelve 1, tratándolo como 16 bits |

#### `std::uint32_t to_raw(const Frame& frame, std::uint32_t scaled) noexcept`

- **Visibilidad:** pública.
- **Recibe:** un fotograma y un valor en escala de `dpot`.
- **Devuelve:** el valor en unidades originales de la cámara.
- **Qué hace:** divide entre el factor. Por ejemplo, 65535 pasa a 255.

| Caso | Respuesta |
|---|---|
| Valor no múltiplo de 257 en 8 bits | La división es entera y trunca. Es el comportamiento esperado |

#### `std::uint32_t to_scaled(const Frame& frame, std::uint32_t raw) noexcept`

- **Visibilidad:** pública.
- **Recibe:** un fotograma y un valor en unidades originales.
- **Devuelve:** el valor en escala de `dpot`.
- **Qué hace:** multiplica por el factor. Por ejemplo, 255 pasa a 65535.

| Caso | Respuesta |
|---|---|
| Desbordamiento de `uint32_t` | Improbable con valores de cámara; no se controla |

---

## Paso 4: Fase Bayer

### Explicación

Un sensor en color tiene un mosaico: cada píxel solo ve rojo, verde o azul, y el patrón se repite en bloques de 2×2. Si recortas la imagen empezando en un píxel impar, el patrón cambia de posición, y eso hay que tenerlo en cuenta para saber de qué color es cada píxel. Este paso calcula el patrón correcto a partir de la posición del recorte.

### Por qué existe

Si el patrón está mal, los colores quedan desplazados y los algoritmos de detección de estrellas o del láser trabajan con datos erróneos.

### Funciones

#### `PixelFormat bayer_format_at(PixelFormat sensor_pattern, int roi_start_x, int roi_start_y) noexcept`

- **Visibilidad:** pública.
- **Recibe:** el patrón del sensor completo y las coordenadas de inicio del recorte (`StartX`, `StartY`).
- **Devuelve:** el patrón que tiene el píxel de la esquina del recorte.
- **Qué hace:** mira la paridad (par o impar) de `StartX` y `StartY`, consulta los colores de la esquina y de sus vecinos, y deduce el nuevo patrón.

| Caso | Respuesta |
|---|---|
| `Mono` | Devuelve `Mono` sin cambios |
| Patrón no reconocido | Devuelve el patrón recibido sin cambios |
| `StartX` o `StartY` negativos | La operación `& 1` sigue funcionando; el resultado es coherente con la paridad |

#### `char color_at(PixelFormat pattern, int x, int y)` (privada)

- **Visibilidad:** privada, solo en este fichero.
- **Recibe:** un patrón y las coordenadas (0 o 1) dentro del bloque 2×2.
- **Devuelve:** `'R'`, `'G'`, `'B'`, o `'?'` si el patrón no tiene color.
- **Qué hace:** consulta una tabla de cuatro posiciones por patrón.

| Caso | Respuesta |
|---|---|
| Patrón `Mono` o desconocido | Devuelve `'?'` |
| `x` o `y` fuera de 0-1 | No ocurre: solo la llama `bayer_format_at`, con 0 o 1 |

---

## Paso 5: Lectura de los ficheros `.txt` de ASICap

### Explicación

Cada imagen viene con un fichero de texto que dice cómo se tomó: qué cámara la tomó, cuánto tiempo estuvo expuesta, con qué ganancia, qué recorte se usó y así sucesivamente. Este paso lee ese texto y lo convierte en datos que el programa puede usar. Si falta algo importante, lo dice por su nombre. Si algo es raro pero no grave, lo anota en una lista de avisos y sigue.

### Por qué existe

Sin estos datos no se sabe qué calibración usar ni cómo interpretar la imagen. El fichero de ASICap es la fuente de verdad de la captura.

### Funciones

#### `AsicapParseResult parse_asicap_txt(const std::string& path)` (pública)

- **Recibe:** la ruta del `.txt`.
- **Devuelve:** `AsicapParseResult`, con `ok`, `error`, `series`, `acquisition`, `time_zone` y `warnings`.
- **Qué hace:** lee el fichero, separa las claves, comprueba las obligatorias, rellena los campos de serie y de fotograma, interpreta las horas del vídeo y deja los avisos.

**Casos excepcionales:**

| Caso | Respuesta |
|---|---|
| El fichero no existe o no se puede abrir | `ok = false`, `error = "No se puede abrir el fichero: ..."` |
| Falta una clave obligatoria | `ok = false`, `error` con **todas** las claves que faltan |
| Valor ilegible en una obligatoria (`StartX`, `Bin`, `Gain`...) | `ok = false`, `error` con el nombre de la clave |
| `Capture Area Size` mal formado | `ok = false`, `error` con el valor leído |
| `Exposure` sin unidad válida (`us`, `ms`, `s`) | `ok = false`, `error` con el valor |
| `Temperature` sin `C` o con número mal formado | Aviso; el campo queda vacío |
| `Brightness` ilegible | Aviso; el campo queda vacío |
| `FrameCount` ilegible | Aviso; el campo queda vacío |
| `TimeZone` ilegible | Aviso; `time_zone` queda vacío |
| `StartCapture` o `EndCapture` ilegibles | Aviso; el campo queda vacío |
| `Debayer Type` desconocido | Aviso; se trata como `Mono` |
| `Debayer Type` distinto de NONE con `Raw Format = OFF` | Aviso: el fichero podría venir ya con debayer |
| `Flip` distinto de `None` y `Horizon` | Aviso; se usa `None` |
| Cabecera de cámara desconocida | Aviso; el `camera_id` sale del tamaño si es sensor completo |
| Ninguna cabecera ni tamaño conocido | Aviso "No se pudo identificar la cámara"; `camera_id` vacío |
| Clave repetida | Aviso; gana la última |
| Línea sin `=` | Se ignora en silencio |
| `Timestamp Frames = ON` | Aviso: ASICap podría haber dibujado la hora sobre la imagen |
| `TimeZone ≠ 0` | Aviso con el criterio aplicado |

#### `std::map<std::string, std::string> split_keys(const std::string& text, std::string& camera_id, std::vector<std::string>& warnings)` (privada)

- **Recibe:** el texto completo, y dos parámetros de salida: `camera_id` y `warnings`.
- **Devuelve:** el mapa de pares clave-valor. Rellena `camera_id` y añade avisos a `warnings`.
- **Qué hace:** recorre las líneas, distingue cabecera y pares, y resuelve el identificador de cámara (primero por cabecera, luego por resolución).

| Caso | Respuesta |
|---|---|
| Texto vacío | Mapa vacío; aviso de cámara no identificada |
| Clave vacía (`= 5`) | Se guarda con clave vacía; no afecta a las obligatorias |
| Varias cabeceras | Solo se usa la primera |
| `Capture Area Size` no numérico | No da identificador; aviso |

#### `std::optional<std::string> read_text_file(const std::string& path)` (privada)

- **Recibe:** una ruta.
- **Devuelve:** el contenido completo, o `nullopt`.
- **Qué hace:** abre en modo binario y copia todo el contenido. El modo binario conserva los `\r\n`, y `trim` los limpia después.

| Caso | Respuesta |
|---|---|
| Fichero inexistente o sin permisos | `nullopt` |
| Fichero vacío | Cadena vacía (válida; luego fallará por obligatorias) |

#### `std::string trim(const std::string& s)` (privada)

- **Recibe:** un texto.
- **Devuelve:** el texto sin espacios, tabuladores ni `\r` al principio y al final.
- **Qué hace:** busca el primer y el último carácter que no sea espacio.

| Caso | Respuesta |
|---|---|
| Solo espacios | Cadena vacía |
| Cadena vacía | Cadena vacía |

#### `std::vector<std::string> split_string(const std::string& text, const std::string& separator)` (privada)

- **Recibe:** un texto y un separador completo.
- **Devuelve:** la lista de trozos. Siempre tiene al menos un elemento.
- **Qué hace:** parte el texto cada vez que aparece el separador.

| Caso | Respuesta |
|---|---|
| Separador vacío | Devuelve el texto entero |
| Texto vacío | Devuelve `[""]` |
| Separador al principio o al final | Aparecen trozos vacíos |
| Separador no encontrado | Devuelve el texto entero |

#### `template <typename T> bool parse_number(const std::string& s, T& out)` (privada)

- **Recibe:** un texto y una variable donde guardar el número.
- **Devuelve:** `true` solo si **todo** el texto es un número válido.
- **Qué hace:** usa `std::from_chars`, que no lanza excepciones.

| Caso | Respuesta |
|---|---|
| Texto vacío | `false` |
| Número con basura al final (`12abc`) | `false` |
| Número fuera de rango | `false` |
| Número con `+` delante (`+5`) | `false`: `from_chars` no lo acepta. No aparece en los `.txt` reales |

#### Lambda `required_number` (dentro de `parse_asicap_txt`)

- **Recibe:** el nombre de la clave y la variable de salida.
- **Devuelve:** `true` o `false`.
- **Qué hace:** llama a `parse_number`; si falla, deja en `res.error` el nombre de la clave.

#### `std::optional<TimePoint> capture_time(const std::string& text, int time_zone)` (privada)

- **Recibe:** el texto de una hora (`StartCapture` o `EndCapture`) y el valor de `TimeZone`.
- **Devuelve:** la hora en UTC, o `nullopt`.
- **Qué hace:** si la hora termina en `Z` se usa tal cual. Si no, se trata como local y se restan `time_zone` horas.

| Caso | Respuesta |
|---|---|
| Hora con `Z` | Se usa sin cambios, aunque `TimeZone ≠ 0` |
| Hora sin `Z` y `TimeZone = 0` | Se trata como UTC |
| Hora sin `Z` y `TimeZone ≠ 0` | Se resta el desfase. **El signo es un SUPUESTO pendiente de confirmar con Juan** |
| Hora mal formada | `nullopt`; `parse_asicap_txt` avisa |

---

## Paso 6: Validación de geometría

### Explicación

Una imagen de 6248 × 4176 píxeles solo puede venir de una cámara concreta. Si el `.txt` dice que es otra cámara, la calibración que se aplique será errónea, con un error de unas 25 veces en la escala. Este paso comprueba que la cámara declarada cuadra con el tamaño, y que el recorte no se sale del sensor.

### Por qué existe

Es una red de seguridad: detecta errores de configuración antes de que produzcan resultados falsos en los cálculos posteriores.

### Funciones

#### `std::vector<std::string> check_geometry(const std::string& camera_id, int width, int height, int roi_start_x, int roi_start_y)` (pública)

- **Recibe:** el identificador de cámara, el tamaño de la imagen y el origen del recorte.
- **Devuelve:** la lista de avisos. Vacía si todo cuadra.
- **Qué hace, en este orden:** valida valores imposibles; comprueba si el tamaño es el de un sensor completo y, si lo es, que la cámara coincida; si la cámara es conocida, comprueba que el recorte cabe en su sensor.

| Caso | Respuesta |
|---|---|
| `width` o `height` ≤ 0 | Un aviso y termina |
| `roi_start_x` o `roi_start_y` < 0 | Un aviso y termina |
| Tamaño de sensor completo con otra cámara | Aviso de calibración errónea |
| `camera_id` desconocido | No se comprueba el recorte; sin aviso (así lo pide el contrato) |
| Recorte que sale por la derecha | Aviso con los valores |
| Recorte que sale por abajo | Aviso con los valores |
| Recorte que toca el borde exacto | Sin aviso (la comparación es `>`) |
| Sensor completo con `StartX` ≠ 0 | Aviso, porque el recorte sobrepasa el sensor |

---

## Paso 7: Horas de cada fotograma

### Explicación

Cada fotograma tiene que tener una hora. La hora no siempre viene escrita de forma exacta. Este paso tiene varias formas de estimarla, cada una con su propio margen de error, y guarda cuál se usó. Por ejemplo, la hora de escritura del fichero CSV es más precisa que la de la carpeta, y la de la carpeta más que la del nombre.

### Por qué existe

Sin hora no hay cruce con el registro de la montura. Y sin saber el margen de error, nadie sabe si dos medidas son comparables.

### Funciones

#### `std::optional<TimePoint> parse_iso_utc(const std::string& text)` (pública)

- **Recibe:** un texto del tipo `2026-10-28T19:16:31.237Z`.
- **Devuelve:** el instante en UTC, o `nullopt`.
- **Qué hace:** comprueba la forma del texto (separadores en posiciones fijas, dígitos, rangos, fecha real) y convierte.

| Caso | Respuesta |
|---|---|
| Texto demasiado corto | `nullopt` |
| No termina en `Z` | `nullopt` |
| Separadores en otro sitio | `nullopt` |
| Caracteres no numéricos | `nullopt` |
| Mes, hora, minuto o segundo fuera de rango | `nullopt` |
| Fecha inexistente (30 de febrero) | `nullopt` |
| Fracción sin punto o con más de 9 cifras | `nullopt` |
| Fracción de 1 a 9 cifras | Se completa hasta nanosegundos |

#### `FrameTime time_from_frames_csv(TimePoint write_time)` (pública)

- **Recibe:** la hora en que se escribió el PNG.
- **Devuelve:** una `FrameTime` con la hora de exposición (`write_time` − 0,65 s), incertidumbre 0,45 s, calidad `Estimated` y origen `FramesCsv`.
- **Qué hace:** aplica la corrección de que la exposición fue anterior a la escritura.

| Caso | Respuesta |
|---|---|
| Cualquier valor | No hay casos de error; la validez la decide quien llama |

#### `FrameTime time_from_session(TimePoint session_start, Nanos period, std::uint64_t index)` (pública)

- **Recibe:** el inicio de la carpeta de sesión, el periodo entre fotogramas y el índice.
- **Devuelve:** `session_start + 0,5 s + index × period`, incertidumbre 0,5 s, calidad `Estimated`, origen `SessionFolder`.

| Caso | Respuesta |
|---|---|
| `period` ≤ 0 | No se comprueba aquí. Quien llama (`time_for`) ya exige un periodo positivo |

#### `FrameTime time_from_filename(TimePoint t0, Nanos period, std::uint64_t index)` (pública)

- **Recibe:** el inicio de la ventana de 6 s del nombre, el periodo y el índice.
- **Devuelve:** `t0 + 3 s + index × period`, incertidumbre 3 s, calidad `Estimated`, origen `FileName`.

| Caso | Respuesta |
|---|---|
| `period` ≤ 0 | No se comprueba aquí; `time_for` lo controla |

#### `FrameTime time_from_avi(TimePoint start, TimePoint end, std::uint64_t frame_count, std::uint64_t index)` (pública)

- **Recibe:** inicio y fin de la captura, número de fotogramas y el índice.
- **Devuelve:** una `FrameTime` interpolada.
- **Qué hace:** calcula el periodo como (fin − inicio) / (fotogramas − 1), y da la hora del índice.

| Caso | Respuesta |
|---|---|
| `frame_count == 0` | `Unknown`, `utc` vacío, origen `None` |
| `frame_count == 1` | Hora = inicio; incertidumbre = duración de la captura. **SUPUESTO pendiente de confirmar con Juan** |
| Fin anterior o igual al inicio | `Unknown`, `utc` vacío, origen `None` (el periodo no tendría sentido) |

#### `Nanos shift(TimePoint, Nanos)` y `bool all_digits(const std::string&)` (privadas)

- **`shift`:** suma una duración a un instante. Sin casos de error.
- **`all_digits`:** `true` si el texto no está vacío y solo tiene dígitos. Texto vacío → `false`.

---

## Paso 8: Interfaz común de fuentes

### Explicación

Hay distintos orígenes de imágenes: una carpeta de PNG, la memoria, mañana una cámara real. Este paso define el **contrato** que todos deben cumplir: las mismas operaciones (abrir, leer, cerrar, parar) y los mismos tipos de respuesta. Así, el resto del programa puede usar cualquier fuente sin conocer los detalles.

### Por qué existe

Permite probar el núcleo con datos sintéticos (memoria) y usar datos reales (PNG) sin cambiar nada más.

### Estructuras

#### `OpenResult`

- **Campos:** `ok` (por defecto `false`), `message`, `warnings`.
- **Uso:** lo devuelve `open()`. Empezar en `false` evita que una fuente sin abrir parezca lista.

#### `ReadResult`

- **Campos:** `status` (por defecto `Fatal`), `frame`, `index`, `message`, `warnings`.
- **Uso:** lo devuelve `read()`. Empezar en `Fatal` evita que una lectura sin rellenar parezca un fotograma válido.

#### `SourceStats`

- **Campos:** `delivered`, `corrupt`, `dropped`, `dropped_decoded`. Todos empiezan en cero.

#### `SkippableFrameSource` (interfaz opcional)

- **Método:** `bool skip_to(std::uint64_t index) noexcept` (virtual puro).
- **Qué hace:** permite saltar hacia delante sin decodificar. Solo la implementan las fuentes que pueden hacerlo.

#### `FrameSource` (interfaz base)

Métodos virtuales (todos `noexcept`):

- `OpenResult open()`: prepara la fuente.
- `void close()`: libera recursos. Seguro llamarla aunque no esté abierta.
- `std::shared_ptr<const SeriesInfo> series_info() const`: metadatos, solo tras un `open()` correcto.
- `ReadResult read(std::chrono::milliseconds timeout)`: siguiente fotograma. Un solo consumidor.
- `void request_stop()`: pide parar. Seguro desde otro hilo.
- `bool is_live() const`: indica si es una cámara en directo.
- `SourceStats stats() const`: contadores.
- `SkippableFrameSource* skipper()`: por defecto `nullptr`.

**Garantías del contrato** (válidas para todas las fuentes):

| Situación | Garantía |
|---|---|
| Cualquier error | Se devuelve como dato, nunca se lanza |
| `read()` sin `open()` previo | `Fatal` |
| Fin de la serie | `EndOfSource`, y las siguientes lecturas igual |
| `request_stop()` | Las lecturas siguientes devuelven `EndOfSource` hasta el próximo `open()` |
| `close()` y luego `open()` | Vuelve al primer fotograma y olvida la parada |
| Fuentes de fichero | No devuelven `Timeout`. Solo `PacedSource` en `Realtime`, si la espera supera el plazo |

Esta interfaz no tiene implementación propia, así que sus casos excepcionales son los de cada fuente concreta (pasos 9, 10 y 11).

---

## Paso 9: Fuente en memoria

### Explicación

Es una fuente que guarda una lista de fotogramas que ya existen en memoria. No lee discos ni ficheros. Sirve para probar el resto del programa con datos conocidos: si le das 3 fotogramas, devuelve esos 3 y luego dice que se acabó.

### Por qué existe

Los tests del núcleo no deberían depender de ficheros reales, que son lentos y pueden cambiar. Esta fuente permite probar la lógica con datos controlados.

### Funciones

#### `MemoryFrameSource(std::vector<std::shared_ptr<const Frame>> frames)` (pública, constructor)

- **Recibe:** la lista de fotogramas.
- **Qué hace:** guarda la lista. No abre nada.

#### `OpenResult open() noexcept` (pública)

- **Qué hace:** reinicia cursor, contadores y parada, y marca la fuente como abierta si hay fotogramas.

| Caso | Respuesta |
|---|---|
| Lista vacía | `ok = false` con mensaje |

#### `void close() noexcept` (pública)

- **Qué hace:** marca como cerrada y vuelve el cursor a cero. Conserva los fotogramas.

#### `std::shared_ptr<const SeriesInfo> series_info() const noexcept` (pública)

- **Devuelve:** los metadatos del primer fotograma.

| Caso | Respuesta |
|---|---|
| Fuente no abierta | `nullptr` |
| Primer fotograma nulo | `nullptr` |

#### `ReadResult read(std::chrono::milliseconds) noexcept` (pública)

- **Devuelve:** el siguiente fotograma, o el estado correspondiente.

| Caso | Respuesta |
|---|---|
| Sin `open()` previo | `Fatal` |
| Parada pedida | `EndOfSource` |
| Ya no quedan fotogramas | `EndOfSource` (y siempre igual después) |
| Puntero nulo en la lista | `Corrupt` con la posición como índice; el cursor avanza para no quedarse atascado |
| Fotograma válido | `Ok` con su propio índice |

#### `void request_stop() noexcept` y `bool is_live() const noexcept` (públicas)

- `request_stop`: marca la parada. Seguro entre hilos.
- `is_live`: siempre `false`.

#### `SourceStats stats() const noexcept` (pública)

- Devuelve los contadores acumulados desde el último `open()`.

---

## Paso 10: Ritmo de reproducción

### Explicación

Una cámara real entrega imágenes a un ritmo fijo, por ejemplo 3,5 por segundo. Si el programa es lento y no las recoge a tiempo, se pierden. Este paso simula ese comportamiento a partir de cualquier fuente.

Hay dos modos:

- **Fast:** entrega todo lo más rápido posible. Sirve para pruebas y experimentos reproducibles.
- **Realtime:** entrega cada fotograma a su hora. Si el programa va atrasado, salta los que ya han pasado y los cuenta. Si va adelantado, espera.

El **reloj** es inyectable: en la vida real usa el reloj del sistema, y en los tests un reloj que avanza solo cuando se le indica. Así los tests no tardan.

### Por qué existe

Permite probar el comportamiento en vivo sin esperar de verdad, y comprobar que el programa descarta lo que no puede procesar.

### Interfaz del reloj

#### `class Clock` (pública, abstracta)

- `now()`: instante actual.
- `sleep_until(t)`: espera hasta un instante.

#### `std::shared_ptr<Clock> make_real_clock()` (pública)

- **Devuelve:** un reloj que usa `steady_clock`.

#### `RealClock` y `kWaitSlice` (privadas)

- `RealClock`: implementación del reloj real.
- `kWaitSlice`: 10 ms. Es el tamaño máximo de cada espera, para poder atender una parada.

### Envoltorio `PacedSource`

#### `PacedSource(std::unique_ptr<FrameSource> inner, PaceMode mode, double speed_factor = 1.0, std::shared_ptr<Clock> clock = nullptr)` (pública, constructor)

- **Recibe:** la fuente a envolver, el modo, la velocidad y el reloj (o `nullptr` para el real).
- **Qué hace:** guarda todo. Si no se pasa reloj, usa el real.

#### `OpenResult open() noexcept` (pública)

- **Qué hace:** reinicia el estado, abre la fuente interna y, en `Realtime`, exige periodo.

| Caso | Respuesta |
|---|---|
| Sin fuente interna | `ok = false` |
| Velocidad ≤ 0 | `ok = false` |
| La fuente interna no abre | Devuelve su error tal cual |
| `Realtime` sin `frame_period` | `ok = false`; cierra la fuente interna y lo explica |

#### `void close() noexcept` (pública)

- Marca como cerrada, olvida el ancla y cierra la fuente interna.

#### `std::shared_ptr<const SeriesInfo> series_info() const noexcept` (pública)

- Delega en la fuente interna.

#### `ReadResult read(std::chrono::milliseconds timeout) noexcept` (pública)

- **Recibe:** el tiempo máximo que está dispuesto a esperar.
- **Devuelve:** el fotograma que toca en ese instante, o un estado.

| Caso | Respuesta |
|---|---|
| Sin `open()` previo | `Fatal` |
| Parada pedida | `EndOfSource` |
| Modo `Fast` | Pasa la lectura a la fuente interna sin cambios |
| Primera lectura en `Realtime` | Fija el ancla en el instante actual |
| El reloj va por delante | Salta hasta el fotograma que toca; los saltados suman a `dropped` |
| El fotograma aún no ha llegado y la espera supera `timeout` | `Timeout`; el fotograma no se consume, así que la siguiente llamada lo intenta de nuevo |
| El fotograma aún no ha llegado y la espera cabe en `timeout` | Espera en trozos de 10 ms |
| Se pide parar mientras espera | `EndOfSource` |
| La fuente interna acaba mientras se salta | Devuelve ese estado tal cual |

#### `void request_stop() noexcept` (pública)

- Marca la parada aquí y en la fuente interna.

#### `bool is_live() const noexcept` y `SourceStats stats() const noexcept` (públicas)

- `is_live`: delega en la fuente interna.
- `stats`: toma las entregas de la fuente interna y los descartes de este envoltorio.

#### `std::chrono::steady_clock::time_point due_time(std::uint64_t index) const noexcept` (privada)

- **Devuelve:** el instante en que el fotograma `index` debe reproducirse: ancla + índice × periodo / velocidad.

#### `std::uint64_t frame_index_at(std::chrono::steady_clock::time_point now) const noexcept` (privada)

- **Devuelve:** qué fotograma toca en el instante `now`.

| Caso | Respuesta |
|---|---|
| `now` anterior al ancla | 0 |

#### `bool wait_until(std::chrono::steady_clock::time_point t) noexcept` (privada)

- **Devuelve:** `true` si llegó la hora; `false` si se pidió parar.
- **Qué hace:** espera en trozos de 10 ms, comprobando la parada entre trozos.

#### `std::optional<ReadResult> skip_forward(std::uint64_t target, std::chrono::milliseconds timeout) noexcept` (privada)

- **Devuelve:** `nullopt` si el salto fue bien; un `ReadResult` si la fuente se acabó o falló por el camino.
- **Qué hace:** usa `skip_to` si la fuente lo ofrece (rápido, sin decodificar). Si no, lee y descarta (lento, y cuenta en `dropped_decoded`).

---

## Paso 11: Secuencia de imágenes PNG

### Explicación

Esta es la fuente real para sesiones grabadas en disco. Lee una carpeta donde cada imagen tiene un nombre del tipo `2026-10-28-1924_4-CapObj_0033.PNG`, acompañada opcionalmente de un fichero `.PNG.txt` con los ajustes de captura. Hace lo siguiente:

1. Escanea la carpeta en una única pasada, reconoce los PNG que siguen el patrón de ASICap y los ordena numéricamente por su índice `NNNN` (no alfabéticamente).
2. Lee los `.txt` para extraer la cámara, la geometría y los parámetros de adquisición (o usa `manual_series` si no hay ningún `.txt`).
3. Comprueba la geometría y valida la cabecera física IHDR del primer PNG antes de dar la apertura por buena.
4. Calcula la hora exacta de cada fotograma respetando la prioridad entre CSV, sesión, nombre de fichero (con décima `_d-` obligatoria) o vídeo AVI.
5. En cada `read()`, valida los primeros 33 bytes (IHDR) antes de decodificar con `dpot`, aplica los formatos de contrato (`RAW8` / `RAW16`) respetando `bits_per_sample <= image.bitDepth` para fijar `bits_per_sample` y `white_level`, y gestiona la herencia o tolerancia si falta o falla un `.txt` individual.

Si falta un número en la secuencia (`NNNN`), lo marca como `Corrupt` para que el resto del programa sepa que existe un hueco temporal, y continúa con el siguiente fotograma sin detenerse.

### Por qué existe

Es la vía principal para procesar y analizar campañas reales almacenadas en disco con exactamente el mismo contrato (`FrameSource` y `SkippableFrameSource`) que el resto de fuentes.

### Funciones públicas

#### `PngSequenceSource(PngSequenceConfig config)` (pública, constructor)

- **Recibe:** la configuración `PngSequenceConfig` (carpeta `directory`, identificador de cámara opcional `camera_id`, periodo opcional `frame_period`, ruta a `.txt` de serie opcional `series_txt`, y configuración mínima de respaldo `manual_series` / `manual_acquisition`).
- **Devuelve:** nada (constructor).
- **Qué hace:** almacena la configuración. No toca el disco hasta que se invoca `open()`.

#### `OpenResult open() noexcept` (pública)

- **Recibe:** nada; utiliza `config_`.
- **Devuelve:** `OpenResult` (`ok`, `message` de error si `ok == false`, y lista de `warnings`).
- **Qué hace, en orden:**
  1. Cierra cualquier estado previo (`close()`), reinicia `stats_` y limpia la petición de parada (`stop_requested_`).
  2. Escanea `config_.directory` en una sola pasada: indexa los `.PNG.txt` en un conjunto en memoria (`unordered_set`), ignora `series_txt` si está en la misma carpeta y filtra los `.PNG` que cumplen `parse_asicap_png_name`.
  3. Ordena los fotogramas por número `NNNN` (desempatando por nombre de ruta) y descarta duplicados con el mismo `NNNN` emitiendo un aviso.
  4. Resuelve los metadatos de serie (`SeriesInfo`) y adquisición inicial (`AcquisitionSettings`) usando `series_txt`, el primer `.PNG.txt` disponible o `manual_series`.
  5. Determina el identificador de cámara (`config_.camera_id` tiene prioridad sobre el `.txt`) y verifica que las dimensiones (`width`, `height`) sean positivas.
  6. Lee los primeros 33 bytes del primer PNG de la secuencia y valida su cabecera IHDR (`validate_png_header`) para detectar carpetas con imágenes corruptas o incompatibles desde el arranque.
  7. Construye la `SeriesInfo` compartida, comprueba la geometría con `check_geometry` y verifica si `FrameCount` (en series procedentes de vídeo AVI) coincide con el rango de fotogramas encontrados.
  8. Comprueba si existe `frame_times.csv` en la carpeta o en sus directorios padre y calcula `base_time_` para `since_series_start`.

**Casos excepcionales:**

| Caso | Respuesta |
|---|---|
| `config_.directory` vacío o no es un directorio existente | `ok = false` con mensaje descriptivo |
| Error del sistema al iterar la carpeta | `ok = false` con `ec.message()` |
| Ningún fichero `.PNG` válido en la carpeta | `ok = false` con mensaje y avisos previos |
| Fichero en la carpeta sin extensión `.PNG` o sin `_NNNN` | Aviso `"Fichero ignorado (no sigue patrón PNG de ASICap)"`; continúa |
| Dos ficheros con el mismo número `NNNN` | Aviso `"Número de fotograma NNNN duplicado"`; conserva el primero |
| El `.txt` de referencia falla al parsearse (`!txt.ok`) | `ok = false` con `txt.error` |
| No hay ningún `.txt` y tampoco se aportó `manual_series` | `ok = false` explicando que faltan parámetros mínimos |
| Sin `.txt`, pero se aportó `manual_series` | `ok = true` con aviso `"Sin .txt de ASICap: se usa la configuración mínima."` |
| `camera_id` vacío tanto en configuración como en `.txt` | `ok = false` (`"No se puede identificar la cámara"`) |
| `camera_id` de configuración distinto al del `.txt` | Aviso; prevalece `config_.camera_id` |
| `width <= 0` o `height <= 0` | `ok = false` (`"Dimensiones de imagen de la serie no válidas."`) |
| Primer PNG ilegible o con cabecera IHDR inválida/incompatible | `ok = false` (`"Primer fotograma inválido: ..."`) |
| `FrameCount` del `.txt` distinto del rango de fotogramas real | Aviso; marca `avi_consistent_ = false` (las horas por regla AVI quedarán `Unknown`) |
| Sin `frame_period` en una serie que no usa regla AVI | Aviso `"Sin frame_period: las horas por sesión y por nombre quedan Unknown."` |
| Excepción inesperada | Capturada internamente; llama a `close()` y devuelve `ok = false` |

#### `void close() noexcept` (pública)

- **Recibe:** nada.
- **Devuelve:** nada.
- **Qué hace:** marca la fuente como cerrada (`opened_ = false`), vacía `entries_`, libera `series_` y reinicia cursores (`cursor_`, `next_index_`, `first_number_`), banderas y tiempos base a sus valores iniciales. Es seguro llamarla varias veces o sobre una fuente sin abrir.

#### `std::shared_ptr<const SeriesInfo> series_info() const noexcept` (pública)

- **Recibe:** nada.
- **Devuelve:** puntero compartido a `SeriesInfo` si la fuente está abierta; `nullptr` si está cerrada.

#### `ReadResult read(std::chrono::milliseconds) noexcept` (pública)

- **Recibe:** un tiempo máximo de espera (ignorado en esta fuente porque la lectura en disco no es bloqueante en vivo).
- **Devuelve:** `ReadResult` (`status`, `frame`, `index`, `message` y `warnings`).
- **Qué hace, en orden:**
  1. Comprueba que la fuente esté abierta y que no se haya solicitado parada (`request_stop()`) ni alcanzado el final de `entries_`.
  2. Compara el índice esperado (`next_index_`) con el índice real del siguiente fichero (`e.number - first_number_`). Si hay un salto en la numeración, informa del hueco como `Corrupt` sin consumir aún el fichero actual.
  3. Verifica que el fichero exista en disco, avanza `cursor_` y `next_index_`, y valida los primeros 33 bytes (IHDR) antes de decodificar.
  4. Decodifica la imagen con `dpot::io::loadFrame` y comprueba que sus dimensiones reales coincidan con `series_`.
  5. Si el fotograma tiene su propio `.PNG.txt`, lo parsea con `parse_asicap_txt` y actualiza `last_acquisition_`; si no tiene `.txt` o este está corrupto/ilegible, emite un aviso y conserva los ajustes heredados.
  6. Calcula la marca temporal (`FrameTime`) y `since_series_start`.
  7. Valida `series_->colour_format` frente al contrato (`"RAW8"` o `"RAW16"`, sin asumir fórmulas $2^{\text{bits}} - 1$) y garantiza `bits_per_sample <= image.bitDepth`: fija `16` bits / `65535` si es `RAW16` y el PNG tiene $\ge 16$ bits, o `8` bits / `255` en caso contrario (emitiendo aviso si el formato no es `RAW8`/`RAW16` o si un `RAW16` viene en un PNG de 8 bits). Calcula la fase Bayer con `bayer_format_at`, incrementa `stats_.delivered` y devuelve `ReadStatus::Ok`.

**Casos excepcionales:**

| Caso | Respuesta |
|---|---|
| `read()` sin `open()` previo | `status = Fatal`, `frame = nullptr` |
| Se llamó a `request_stop()` | `status = EndOfSource` con mensaje de parada |
| Se alcanzó el final de la secuencia (`cursor_ >= entries_.size()`) | `status = EndOfSource` (idempotente en llamadas sucesivas) |
| Hueco en la numeración `NNNN` (`actual > expected`) | `status = Corrupt`, `index = expected`, incrementa `stats_.corrupt` y avanza `next_index_` (el fichero actual espera al siguiente `read()`) |
| El fichero existía en `open()` pero desapareció del disco | `status = Fatal` con la ruta desaparecida |
| Cabecera PNG truncada, firma inválida, no monocromo o tamaño IHDR distinto | `status = Corrupt`, `index = actual`, incrementa `stats_.corrupt` y consume el fichero |
| `dpot::io::loadFrame` falla o devuelve dimensiones distintas a la serie | `status = Corrupt`, `index = actual`, incrementa `stats_.corrupt` y consume el fichero |
| El `.PNG.txt` individual del fotograma no se puede leer o parsear (`!pt.ok`) | `status = Ok` con aviso; hereda `last_acquisition_` del fotograma anterior sin marcar `Corrupt` |
| Fotograma sin `.PNG.txt` propio | `status = Ok` con aviso indicando si hereda hacia atrás (índice 0) o del anterior |
| El `.txt` del fotograma cambia cámara, tamaño, recorte, flip o formato | `status = Ok` con avisos generados por `compare_series` |
| `Colour Format` distinto de `"RAW8"` y `"RAW16"` (ej. `"RAW12"`) | `status = Ok` con aviso; se asume `RAW8` (`8` bits, `white_level = 255`) |
| `Colour Format = "RAW16"` sobre un PNG de 8 bits | `status = Ok` con aviso; se limita a `8` bits y `white_level = 255` (`bits_per_sample <= image.bitDepth`) |
| Existe `frame_times.csv` cercano pero no tiene entrada para este PNG | `status = Ok` con aviso indicando que se usó hora de sesión o de nombre |
| Nombre de archivo sin décima `_d-` en `TimeSource::FILE_NAME` | `FrameTime{}` (`TimeBasis::None`, `TimeQuality::Unknown`) sin fallback al minuto |
| No hay hora utilizable (`TimeSource::NONE`) fuera de regla AVI | `status = Ok` con aviso `"Sin hora utilizable para este fotograma."` |
| Excepción inesperada durante la lectura | Capturada internamente; incrementa `stats_.corrupt` y devuelve `status = Corrupt` |

#### `void request_stop() noexcept`, `bool is_live() const noexcept` y `SourceStats stats() const noexcept` (públicas)

- **`request_stop()`:** activa atómicamente `stop_requested_`. Seguro llamarlo desde otro hilo.
- **`is_live()`:** devuelve siempre `false`.
- **`stats()`:** devuelve los contadores acumulados (`delivered` y `corrupt`) desde el último `open()`.

#### `SkippableFrameSource* skipper() noexcept` (pública)

- **Recibe:** nada.
- **Devuelve:** `this`, indicando que `PngSequenceSource` soporta saltos rápidos sin decodificar imágenes intermedias.

#### `bool skip_to(std::uint64_t index) noexcept` (pública)

- **Recibe:** el índice relativo de fotograma al que se desea saltar (`0` corresponde al primer PNG encontrado).
- **Devuelve:** `true` si el salto se realizó; `false` si no es válido.
- **Qué hace:** busca mediante búsqueda binaria (`std::lower_bound`) el primer fichero cuyo número sea mayor o igual a `first_number_ + index`, actualizando `cursor_` y `next_index_` sin abrir ni decodificar ningún PNG.

| Caso | Respuesta |
|---|---|
| Fuente cerrada (`!opened_`) | `false` |
| Salto hacia atrás (`index < next_index_`) | `false`, sin modificar el cursor |
| `index` cae en un hueco de numeración | `true`; el siguiente `read()` detectará el hueco y devolverá `Corrupt` |
| `index` más allá del último fotograma | `true`; `cursor_` queda al final y el siguiente `read()` devolverá `EndOfSource` |

### Funciones auxiliares públicas

#### `std::string validate_png_header(const std::uint8_t* bytes, std::size_t size, int expected_width, int expected_height)` (pública)

- **Recibe:** puntero a los primeros bytes del fichero, cantidad de bytes leídos y dimensiones esperadas (`0` para omitir comprobación de tamaño).
- **Devuelve:** cadena vacía `""` si la cabecera es válida, o una descripción del motivo del rechazo.
- **Qué hace:** comprueba los 8 bytes de firma PNG, que el primer chunk sea `IHDR` de 13 bytes, que el color sea escala de grises (`color_type == 0`), que la profundidad sea de 8 o 16 bits, y que ancho y alto coincidan con los esperados.

| Caso | Respuesta |
|---|---|
| `bytes == nullptr` o `size < 33` | `"Cabecera PNG truncada (< 33 bytes)"` |
| Firma de 8 bytes incorrecta | `"Firma PNG inválida"` |
| Primer chunk distinto de `IHDR` o longitud $\neq 13$ | `"Primer chunk no es IHDR válido"` |
| `color_type != 0` (por ejemplo RGB o paleta) | `"PNG no es monocromo (color_type=...)"` |
| `bit_depth` distinto de 8 y 16 | `"Profundidad de bits no soportada: ..."` |
| `expected_width > 0` y dimensiones distintas | `"Dimensiones IHDR incompatibles (WxH)"` |

### Funciones auxiliares privadas (namespace anónimo y miembros privados)

| Función | Qué recibe | Qué devuelve | Casos excepcionales |
|---|---|---|---|
| `iequals(a, b)` | Dos `std::string_view` | `true` si son iguales ignorando mayúsculas/minúsculas | Distinta longitud $\rightarrow$ `false` |
| `parse_asicap_png_name(filename)` | Nombre de fichero (sin ruta) | `std::optional<ParsedPngFilename>` con `nnnn` y `file_t0_utc` opcional ($\text{HHMM} + d \times 6\text{ s}$) | No acaba en `.png`, sin `_` o sufijo no numérico / fuera de rango $\rightarrow$ `nullopt`; sin prefijo `AAAA-MM-DD-HHMM_d-` o fecha/hora inválida $\rightarrow$ `file_t0_utc = nullopt` |
| `read_be32(p)` | Puntero a 4 bytes | `std::uint32_

---

## Paso 12: Tests bloqueantes

### Explicación

Un test es un programa que comprueba que otro programa hace lo que debe. Los tests **bloqueantes** son los que, si fallan, hacen que todo lo que hay encima sea poco fiable: la lectura de datos, las horas, el ritmo y la vista de las imágenes. Los demás casos (variantes raras, bordes numéricos, combinaciones de cabeceras) quedan para el equipo de testers.

Cada test es una lista de comprobaciones. La primera que falla detiene el programa con código de error, para que el fallo se vea claramente.

Estas funciones de generación de datos de prueba han sido programadas con el uso de IA.

### Ficheros

- `tests/UT_Blocking.cpp`: el único fichero de tests escrito por nosotros.
- `tests/data/asicap/asi2600mm_serie_avi.txt`: el `.txt` real de vídeo, necesario para el bloque 1.
- `dpot/testing/support/check.h` (de dpot): las macros `CHECK` y `CHECK_NEAR`.

### Funciones auxiliares del test (privadas al fichero)

#### `std::chrono::milliseconds ms(std::int64_t v)`

- **Recibe:** un número de milisegundos. **Devuelve:** una duración. Sin casos de error.

#### `fs::path fresh_dir(const std::string& name)`

- **Recibe:** un nombre.
- **Devuelve:** una carpeta vacía dentro de la temporal del sistema.
- **Qué hace:** borra la carpeta si existía y la vuelve a crear.
- **Casos excepcionales:** los errores de borrado se ignoran; si la creación falla, el test fallará más adelante.

#### `void write_text(const fs::path& p, const std::string& s)`

- **Recibe:** una ruta y un contenido.
- **Qué hace:** crea las carpetas intermedias y escribe el texto en binario.
- **Casos excepcionales:** si no puede escribir, el test fallará más adelante al no encontrar el fichero.

#### `void write_png(const fs::path& p, std::uint8_t v)`

- **Recibe:** una ruta y un valor.
- **Qué hace:** genera un PNG de 8×8 con todos los píxeles al valor indicado, multiplicado por 257.
- **Casos excepcionales:** si `saveFrame8` falla, la comprobación `CHECK` detiene el test.

#### `std::string png_name(int nnnn)`

- **Recibe:** un número.
- **Devuelve:** el nombre de fotograma `2026-10-28-1924_4-CapObj_NNNN.PNG` con cuatro cifras.

#### `PngSequenceConfig config_for(const fs::path& dir, std::optional<Nanos> period)`

- **Recibe:** una carpeta y un periodo opcional.
- **Devuelve:** una configuración con cámara `ASI2600MM` y serie mínima de 8×8 RAW8, sin `.txt`.

#### `class FakeClock`

- Reloj de prueba que solo avanza con `advance()`. `sleep_until` lo lleva al instante pedido sin esperar.

#### `std::vector<std::shared_ptr<const Frame>> memory_frames(std::uint64_t n, std::optional<Nanos> period)`

- **Recibe:** número de fotogramas y periodo opcional.
- **Devuelve:** una lista de fotogramas con índices consecutivos y una serie común.

### Bloques de comprobación

#### Bloque 1: el parser lee el `.txt` real de vídeo

- **Comprueba:** `ok`, cámara `ASI2600MM`, tamaño 6248 × 4176, salida `AVI` y ganancia positiva.
- **Si falla:** la lectura de ASICap está rota en todo el proyecto.
- **Si faltan los datos:** la comprobación `CHECK(fs::exists(avi))` **falla**; no se salta. Así un dato que falta no pasa desapercibido.

#### Bloque 2: una clave obligatoria ausente se reporta por nombre

- **Comprueba:** un `.txt` sin `Gain` devuelve `ok = false` y el error menciona `Gain`.
- **Si falla:** un `.txt` incompleto podría pasar en silencio con valores inventados.

#### Bloque 3: lectura con corrupto, hueco y final

- **Comprueba:** `Fatal` antes de `open()`; índices 0 `Ok`, 1 `Corrupt` (fichero roto), 2 `Corrupt` (hueco), 3 `Ok`; después `EndOfSource` fijo.
- **Si falla:** el contrato de lectura de secuencias no se cumple.

#### Bloque 4: horas por `captureTime`

- **Comprueba:**
  - Fotograma con fila en el CSV: hora `19:24:51.475`, origen `FramesCsv`, incertidumbre 450 ms.
  - Fotograma sin fila: cae a la carpeta de sesión, hora `19:24:41.785`, origen `SessionFolder`, sin `since_series_start` (las bases difieren) y con aviso.
- **Si falla:** las horas de todo el conjunto de datos serían incorrectas.

#### Bloque 5: ritmo

- **5a. `Fast`:** entrega todo sin avanzar el reloj y sin descartes.
- **5b. `Realtime`:** a 0 ms entrega el índice 0; a 100 ms, el 1; a 450 ms, salta al 4 y cuenta 2 descartados; después `EndOfSource`.
- **5c. `Realtime` sin periodo:** `open()` falla.
- **Si falla:** el modo en vivo descartaría o duplicaría fotogramas.

#### Bloque 6: `skip_to` sin decodificar

- **Comprueba:** saltar al índice 2 con un fichero corrupto en el 1 no produce `Corrupt` (porque no se decodifica), y `skip_to` hacia atrás devuelve `false`.
- **Si falla:** `Realtime` decodificaría fotogramas que va a descartar, con pérdida de rendimiento.

#### Bloque 7: escalas y vista sin copia

- **Comprueba:** 255 ↔ 65535; la vista `cv::Mat` es `CV_16UC1` y apunta al mismo buffer.
- **Si falla:** los algoritmos de `dpot` recibirían datos mal escalados o una copia.

---

## Anexo: prueba de arranque

#### `std::string hello_message()` (pública)

- **Devuelve:** el texto `"Hello World desde frame_source"`.
- **Qué hace:** comprueba que el módulo compila y se enlaza. Puede borrarse cuando haya fuentes reales en uso.

---

## Resumen del estado

| Paso | Estado | Observación |
|---|---|---|
| 1. Tipos básicos | Completo | |
| 2. Estructuras | Completo | |
| 3. Escalas | Completo | |
| 4. Fase Bayer | Completo | |
| 5. Parser `.txt` | Completo | Dos SUPUESTOS del contrato pendientes de Juan |
| 6. Geometría | Completo | |
| 7. Horas | Completo | Caso `fin ≤ inicio` en `time_from_avi` cubierto |
| 8. Interfaz | Completo | |
| 9. Memoria | Completo | |
| 10. Ritmo | Completo | |
| 11. Secuencia PNG | Completo | Rendimiento: `captureTime` lee el CSV en cada fotograma |
| 12. Tests bloqueantes | Completo | Los demás casos quedan para los testers |

**Supuestos pendientes de confirmar con Juan:**

1. El signo del desfase de `TimeZone` en horas sin `Z`.
2. La incertidumbre de un vídeo con un solo fotograma.

## Paso 13: Tests unitarios complementarios (`UT_PngSequenceSource`)

### Explicación

Mientras que `UT_Blocking.cpp` actúa como prueba de humo bloqueante usando datos externos de campaña, **`UT_PngSequenceSource.cpp`** es una batería de pruebas unitarias autocontenida. Genera sus propios directorios temporales, imágenes PNG sintéticas (de 8 y 16 bits) y ficheros `.txt` / `.csv` al vuelo, y los limpia automáticamente al terminar cada test mediante RAII (`TempDir`), asegurando que la fuente se destruya antes que el directorio temporal para evitar bloqueos de ficheros en Windows.

Utiliza las macros de aserción de `dpot` (`check.h`) en lugar de `assert()` estándar para garantizar que todas las verificaciones se ejecuten tanto en compilaciones `Debug` como `Release`.

### Ficheros

- `tests/UT_PngSequenceSource.cpp`: ejecutable de pruebas unitarias para `PngSequenceSource`, `MemoryFrameSource` y utilidades de vista/Bayer.
- `dpot/testing/support/check.h`: cabecera de soporte de `dpot` empleada para las comprobaciones en tiempo de ejecución.

### Utilidades internas del test (privadas al fichero)

| Elemento | Qué recibe | Qué hace / devuelve | Casos excepcionales |
|---|---|---|---|
| `struct TempDir` | Sufijo de nombre | Crea una carpeta limpia en `temp_directory_path()` y la borra en su destructor | Ignora errores del sistema al limpiar |
| `write_text_file(p, content)` | Ruta y texto | Crea subcarpetas necesarias y escribe el fichero en binario | Si falla, fallarán las comprobaciones posteriores |
| `make_asicap_txt(...)` | Ancho, alto, ganancia, exposición, `colour_format`, `flip` y `frame_count` opcional | Devuelve el texto formateado como un `.txt` real de ASICap | Ninguno |
| `write_synthetic_png8(p, w, h, base)` | Ruta, dimensiones y valor base | Genera un PNG monocromo de 8 bits válido usando `dpot::io::saveFrame8` | Comprueba con `CHECK(ok)` que la escritura tuvo éxito |
| `write_synthetic_png16(p, w, h, base)` | Ruta, dimensiones y valor base | Construye en memoria un PNG monocromo de 16 bits válido (firma, `IHDR`, flujo zlib/deflate con Adler-32 e `IEND`) sin depender de `opencv_imgcodecs` | Comprueba con `CHECK(out.good())` que la escritura tuvo éxito |

### Casos de prueba cubiertos

1. **`test_order_gaps_duplicates_and_no_copy_view`:**
   - Verifica que `read()` antes de `open()` devuelve `ReadStatus::Fatal`.
   - Comprueba la ordenación numérica empezando en índice no nulo (`0005`), el descarte con aviso de números `NNNN` duplicados (`0007`), la detección de huecos (`0006` $\rightarrow$ `ReadStatus::Corrupt`) y la idempotencia de `ReadStatus::EndOfSource`.
   - Valida que `Frame::view()` devuelve una `cv::Mat` de tipo `CV_16UC1` que apunta exactamente a la misma dirección de memoria que `image.px` (cero copias) y que `to_raw` recupera el valor original.
2. **`test_raw16_bits_and_white_level`:**
   - Carga un PNG sintético de 16 bits con `Colour Format = RAW16` en su `.txt`, verificando que `bits_per_sample == 16` y `white_level == 65535`.
3. **`test_ihdr_validation_and_txt_inheritance`:**
   - Comprueba la herencia hacia atrás cuando el primer fotograma (`0000`) carece de `.txt` y la herencia hacia delante en fotogramas posteriores (`0004`).
   - Verifica el rechazo como `Corrupt` de ficheros truncados (`0002`) o con dimensiones IHDR incompatibles (`0003`, `8x8` frente a `16x16`).
   - Comprueba que un `.PNG.txt` individual corrupto o ilegible (`0005`) **no** invalida el fotograma: devuelve `ReadStatus::Ok` con un *warning* y hereda los ajustes anteriores.
4. **`test_skip_to_and_beyond_end`:**
   - Verifica que `skip_to(2)` salta directamente al índice 2 sin decodificar un fotograma corrupto situado en el índice 1 (`stats().corrupt == 0`), que `skip_to(1)` hacia atrás devuelve `false`, y que `skip_to(99)` más allá del final devuelve `true` y hace que la siguiente lectura entregue `EndOfSource`.
5. **`test_request_stop_and_read_after_end`:**
   - Comprueba que tras llamar a `request_stop()` a mitad de secuencia, `read()` devuelve `ReadStatus::EndOfSource` de forma inmediata e idempotente en llamadas posteriores, manteniendo exacto el contador `stats().delivered`.
6. **`test_mismatched_frame_count_and_no_txt_open`:**
   - Verifica que una discrepancia entre `FrameCount` del `.txt` y los ficheros reales abre con `ok == true` pero emite un *warning*.
   - Comprueba que `open()` falla limpiamente (`ok == false`) cuando la carpeta no tiene ningún `.txt` ni `manual_series`.
7. **`test_time_priorities`:**
   - Verifica los tres escalones temporales y el rechazo sin décima: un fotograma listado en `frame_times.csv` recibe `TimeBasis::FramesCsv` (incertidumbre `450 ms`), el siguiente fotograma de la misma carpeta ausente en el CSV cae a `TimeBasis::SessionFolder` (incertidumbre `500 ms`) con aviso, un fotograma `AAAA-MM-DD-HHMM_d-...` sin CSV ni carpeta con fecha usa `TimeBasis::FileName` (incertidumbre $\ge 3000\text{ ms}$), y un fotograma sin décima `_d-` queda en `TimeBasis::None` / `TimeQuality::Unknown` sin fallback al minuto.
8. **`test_no_exceptions_on_malformed_inputs`:**
   - Comprueba explícitamente que ninguna entrada corrupta o fuera de rango escapa como excepción: carpeta inexistente, nombres con índices `NNNN` o fechas que desbordan enteros estándar, nombres sin patrón y ficheros `.txt` con valores numéricos extremos en `Exposure`, `Gain` y `FrameCount`.
9. **`test_memory_source_and_bayer_shift`:**
   - Comprueba el desplazamiento de fase Bayer (`bayer_format_at`) en las cuatro paridades de `(StartX, StartY)` y el comportamiento de `MemoryFrameSource` ante fotogramas válidos, punteros nulos (`Corrupt`) y fin de flujo (`EndOfSource`).
