# Plan de issues – Fases 1 a 3

Issues del proyecto. Cada issue describe la tarea; el diseño se redacta en `docs/diseno/`, el
código en `libs/`, `apps/` o `prototypes/`, y todo se revisa mediante pull request.

**Milestones:** issues 1–9 → *Fase 1 – Contratos* (diseño). Issues 10–17 y 29–31 → *Fase 2 – Pipeline con
datos de calibración* (implementación y prototipos que ya se pueden empezar). Issues 18–28 → *Fase 3 –
Integración y validación* (núcleo, aplicaciones y pruebas del sistema).
**Referencias:** apartados (§) de `docs/contexto_proyecto.md` (versión del 05/12/2026).
**Reparto:** por carga de trabajo, no por equipos de ámbito (ver la tabla de carga del final). Cada persona
redacta o programa al menos una issue y revisa varias. Los responsables son orientativos y se
pueden cambiar de común acuerdo.
**Orden recomendado:** Fase 1: 1 → 3 → 2 → 4 → 5 → 6; la 7, la 8 y la 9 en paralelo.
Fase 2: la 13 y la 16 pueden empezar ya; la 10 cuando se apruebe la 1; la 11 cuando exista la 10; la 12 en paralelo, cuando se apruebe la 1; la 14 y la 15
cuando exista la 13; la 17 en paralelo con la 8 (la instalación ya está hecha); la 29 y la 30 pueden empezar ya (contratos aprobados); la 31 tras la 30.
Fase 3: la 18 cuando se aprueben la 2, la 3, la 4 y la 6 y existan la 11, la 29, la 30 y la 31; la 19 y la 20 tras la 18; la 21, la 22 y la 23 en paralelo con ellas;
la 24 al empezar la fase; la 25, la 26 y la 27 con el sistema montado; la 28 al final.
**Revisión:** basta con una aprobación para fusionar (regla de `main`). Cuando una issue tiene
varios revisores, se espera la opinión de todos antes de fusionar; los marcados como
opcionales no bloquean. Quien hace una PR no la aprueba.

---

## 1. Contrato de la interfaz de fuente de fotogramas

- **Labels:** `diseño`, `docs`
- **Responsable:** Juan · **Revisores:** Javi, Ramón
- **Estado:** aprobada (PR #3 del oficial, `docs/diseno/fuente_fotogramas.md`).
- **Objetivo:** Documentar el contrato de `frame_source` que permita sustituir los ficheros (PNG, vídeo) por DegorasASI sin tocar el core.
- **Requisito que cubre:** §3 (formato de las capturas, hora estimada, metadatos del `.txt`), §5 (Entrada; la arquitectura debe permitir DegorasASI) y §8.2.
- **Depende de:** —
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Recoge qué entrega la fuente por fotograma (imagen en bruto, profundidad de bits y nivel de saturación, fase Bayer, marca de tiempo con su calidad, metadatos de serie) y cómo se señalan el fin, los fotogramas ilegibles y los fallos sin excepciones.
  - [x] Indica las implementaciones previstas (secuencia PNG, vídeo, futuro DegorasASI) y justifica la ausencia de dependencia de Qt.
  - [x] Define el ritmo de reproducción (Fast / Realtime) y la política de descarte.
  - [x] Alineado con la librería `dpot` (§4): qué tipo de imagen se usa (`dpot::common::Frame` o `cv::Mat`) y cómo se convierte sin copias innecesarias.
  - [x] Las dudas sobre el formato de vídeo, FFmpeg, el patrón Bayer y DegorasASI están listadas como preguntas al ROA.

## 2. Contrato de salida (resultado y JSON)

- **Labels:** `diseño`, `docs`, `pregunta-ROA`
- **Responsable:** Dani · **Revisores:** Jose (cumplimiento del §5 y del DERS, documento de requisitos del equipo de análisis), Juan
- **Estado:** aprobada (PR #32 del oficial, `docs/diseno/contrato_salida.md`).
- **Objetivo:** Documentar la estructura de resultado que produce el core y su serialización a JSON (nlohmann-json).
- **Requisito que cubre:** §5 (Salida) y §8.7.
- **Depende de:** 1 (índice, hora y calidad del fotograma; descartados) y 3 (conversión px → arcsec).
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Cubre los campos mínimos de §5: desvío en píxeles y en arcsec, acimut en sus dos formas (dAz·cos El y dAz), posición del centroide y estado de detección, y cómo se amplía (FWHM, haz láser, saturación…).
  - [x] Define cómo se representa el estado, incluidos «perdido» con el último valor congelado e «inestable».
  - [x] Define qué se publica cuando no se conoce la elevación (dAz no calculable) o el fotograma es ilegible.
  - [x] Lista como pregunta al ROA cualquier detalle del formato JSON que deban consumir ellos.

## 3. Contrato de calibración por cámara

- **Labels:** `diseño`, `docs`, `pregunta-ROA`
- **Responsable:** Juan · **Revisores:** Manulo, Adriana
- **Estado:** aprobada (PR #12 del oficial, `docs/diseno/calibracion.md`; ampliada con `calibration::Deviation` en la PR #35).
- **Objetivo:** Documentar los parámetros de calibración de cada cámara, la conversión de píxeles a arcsec Az/El y el formato del fichero JSON que los carga, partiendo del `pointing::CameraModel` de `dpot` (escala, giro, paridad y eje ya implementados) y completando lo que le falta.
- **Requisito que cubre:** §2 (tabla de telescopios y cámaras y sus consecuencias) y §8.3.
- **Depende de:** 1 (`camera_id`, recorte StartX/StartY, volteo de adquisición).
- **Relacionadas:** 8 (el `CameraModel` de `dpot` cubre parte de la calibración).
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Cada parámetro está ligado a la fila de la tabla de §2 de la que procede, con su incertidumbre.
  - [x] Recoge la convención del giro confirmada por el ROA (ángulo de la cruz Az/El en la imagen, antihorario positivo, valor fijo por cámara) y la de los ejes, con la fórmula px → arcsec y un ejemplo numérico por cámara.
  - [x] Añade lo que `CameraModel` no tiene: carga desde JSON, `camera_id`, volteo de adquisición (distinto de `mirrored`), tamaño del sensor y dAz del encoder.
  - [x] Define los puntos de referencia (centro de imagen por defecto, diafragma, eje del receptor) y cómo les afecta el recorte.
  - [x] Define qué ocurre si el `camera_id` no tiene calibración o no casa con la serie.
  - [x] Queda claro qué valores están confirmados y cuáles no (eje del receptor/C-SPAD, patrón Bayer).
  - [x] Las dudas abiertas están listadas como preguntas al ROA.

## 4. Máquina de estados del seguimiento

- **Labels:** `diseño`, `docs`
- **Responsable:** Juan · **Revisores:** Ramón, Mireya; opcional: Santi (requisito de robustez, §5)
- **Estado:** aprobada (PR #13 del oficial, `docs/diseno/estados.md`).
- **Objetivo:** Documentar los estados del seguimiento y las condiciones de transición entre ellos.
- **Requisito que cubre:** §5 (pérdida de blanco sin excepciones ni cierres) y §6 (estabilidad y máquina de estados).
- **Depende de:** 1 (fotogramas ilegibles y descartados) y 2 (qué se publica en cada estado).
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Incluye diagrama de estados (Mermaid) con los estados de §6: buscando, siguiendo, inestable y perdido.
  - [x] Cada transición indica qué evento la dispara, con sus parámetros configurables, y qué se publica en el resultado.
  - [x] Define la prioridad entre «inestable» y la señal de montura activa (issue 5).
  - [x] Indica cómo se comprobará en un experimento que no hay cierres ni excepciones al perder el blanco.

## 5. Contrato de las señales externas (señal de montura y `laser_firing`)

- **Labels:** `diseño`, `docs`, `pregunta-ROA`
- **Responsable:** Juan, con Guille · **Revisores:** Adrián, Jose
- **Estado:** aprobada (PR #69 del oficial, `docs/diseno/senales_externas.md`).
- **Objetivo:** Documentar la señal de montura («montura aplicando offsets / en tránsito») y la futura `laser_firing` como entradas del módulo de señales externas (`mount_signal`). La definición de la señal la propone el equipo (requisito, ROA 05/12); los cortes del enlace serán de microsegundos y el procesado sigue.
- **Requisito que cubre:** §5 (señal de montura) y §8.6 (`mount_signal`, señales externas).
- **Depende de:** 4.
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Indica qué hace el core con la señal activa y al desactivarse, de forma coherente con `estados.md` §6.
  - [x] Definición propuesta de la señal: nivel o evento, cuándo se desactiva, retraso respecto a la imagen y `mount_link_timeout`.
  - [x] `laser_firing` prevista y solo informativa (no cambia el estado del objetivo).
  - [x] Define cómo se simula o se activa a mano mientras el ROA no la tenga.
  - [ ] Propuesta enviada al ROA para su visto bueno.

## 6. Arquitectura de módulos y dependencias

- **Labels:** `diseño`, `docs`
- **Responsable:** Guille, con Juan · **Revisores:** Javi, Dani
- **Estado:** aprobada (PR #34 del oficial, `docs/diseno/arquitectura.md`; alineada con CTest en la PR #78).
- **Objetivo:** Cerrar la arquitectura de la fase: módulos, responsabilidades, dependencias entre targets CMake y modos de la aplicación (estrellas, satélite, haz láser).
- **Requisito que cubre:** §5 (una aplicación con tres modos; Qt solo en la interfaz) y §8 (módulos).
- **Depende de:** 1–5.
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Diagrama (Mermaid) de módulos y dependencias, con Qt solo en `apps/gui`.
  - [x] Indica qué hilo ejecuta cada parte (lectura, procesado, GUI).
  - [x] Indica dónde encajan `libs/dpot` y faster-astap, y qué implican sus licencias (GPL-3.0-or-later del repo; MPL-2.0 en los ficheros de faster-astap).

## 7. Plantilla del registro de experimentos y formato de volcado de la CLI

- **Labels:** `diseño`, `experimento`, `docs`
- **Responsable:** Mireya y Adriana · **Revisores:** Ramón, Manulo
- **Objetivo:** Definir la plantilla común del registro de experimentos y el formato CSV/JSON que vuelca la CLI, para comparar técnicas y alimentar la memoria de I+D.
- **Requisito que cubre:** §8.9 (cli + tests) y §11 (registro de experimentos desde el primer día).
- **Depende de:** 2 (campos del resultado).
- **Criterios de terminado:**
  - [ ] Plantilla en `docs/experimentos/` con: técnica, parámetros, datos usados, métrica, resultado, coste por fotograma y decisión (también para lo descartado).
  - [ ] Formato de volcado de la CLI definido (columnas del CSV o esquema JSON).
  - [ ] Revisado y aprobado por el equipo.

## 8. Modo estrellas: adopción de la librería `dpot`

- **Labels:** `diseño`, `mapeo-estrellas`, `docs`
- **Responsable:** Guille · **Revisores:** Adrián, Juan
- **Estado:** aprobada (PR #41 del oficial, `docs/diseno/modo_estrellas.md`).
- **Objetivo:** Documento corto de diseño del modo estrellas sobre la librería del ROA (`DegorasOpticalTracking`, `dpot`): qué se usa tal cual, qué se sustituye y cómo se elige la estrella principal. El cálculo de Az/El con SuperNOVAS se diseña e implementa en la issue 17.
- **Requisito que cubre:** §4 (librería dpot y método de referencia del ROA) y §5 (plate solving, modo estrellas).
- **Depende de:** —
- **Relacionadas:** 3 (el `CameraModel` de `dpot` cubre parte de la calibración), 16 (verificación de `dpot`) y 17 (instalación de SuperNOVAS y cálculo de Az/El).
- **Criterios de terminado:**
  - [x] Documento en `docs/diseno/` revisado y aprobado por el equipo.
  - [x] Tabla de las funciones de `dpot` que se usan tal cual (carga, hora, detección, medida, plate solving, WCS, `frameToMount`) y cuáles se sustituyen (`toHorizon` → SuperNOVAS, issue 17).
  - [x] Cómo se elige la estrella principal y cómo se obtiene la posición predicha que exige `measureStar` (plate solving → `skyToFrame`).

## 9. Diseño de la interfaz: bocetos de los tres modos y overlay

- **Labels:** `diseño`, `gui`, `docs`
- **Responsable:** Dani · **Revisores:** Mireya, Juan
- **Objetivo:** Diseñar la interfaz Qt de la aplicación: los tres modos (estrellas, satélite y haz láser), las etiquetas de resultado y estado, y el overlay sobre la imagen.
- **Requisito que cubre:** §4 (overlay de referencia del ROA), §5 (aplicación Qt simple, tres modos, salida como etiquetas y overlay) y §8.8 (gui).
- **Depende de:** 2 (campos de la salida que muestra) y 4 (estados que se indican al operador).
- **Criterios de terminado:**
  - [ ] Bocetos en `docs/diseno/` revisados y aprobados por el equipo.
  - [ ] El overlay sigue la referencia del ROA (§4): estrella principal en rojo, otras en verde, trayectoria en amarillo, centro de imagen en magenta, diafragma en naranja, campo del C-SPAD en cian (con su offset), ejes +Az/+El y escala en arcsec.
  - [ ] Indica cómo se muestran los estados (buscando, siguiendo, inestable, perdido) y el número de fotogramas descartados.
  - [ ] Lista los campos de la salida que necesita la interfaz (entrada para la issue 2).
  - [ ] Esqueleto Qt Widgets que muestra una imagen con un overlay de prueba, sin lógica de procesado (Qt solo en `apps/gui`).

---

# Fase 2 – Pipeline con datos de calibración

Implementación y prototipos. Reglas comunes: PR pequeñas (un tema por PR), tests con datos
sintéticos de solución conocida, compilar con ucrt64 y clang64, y cada técnica probada con su
entrada en `docs/experimentos/` (también lo descartado).

## 10. Lector del `.txt` de ASICap y metadatos por fotograma

- **Labels:** `imagen-apuntado`
- **Responsable:** Javi · **Revisores:** Mireya, Manulo
- **Objetivo:** Implementar el lector del `.txt` por fotograma descrito en `fuente_fotogramas.md` (§3.1): cabecera con el modelo, `Clave = Valor` con unidades, claves obligatorias y opcionales, avisos.
- **Requisito que cubre:** §3 y §4 del contexto; contrato de la issue 1.
- **Depende de:** 1 (aprobada).
- **Criterios de terminado:**
  - [ ] Código en `libs/frame_source` sin Qt y sin excepciones hacia fuera.
  - [ ] Identificación de cámara (configuración → cabecera → tamaño) con la comprobación cruzada y la del recorte.
  - [ ] Reglas de aviso: `Raw Format`/`Debayer`, `Timestamp Frames = ON`, claves duplicadas; claves desconocidas ignoradas.
  - [ ] Tests con los tres `.txt` reales de `tests/data/asicap/` y con casos sintéticos de error.

## 11. `PngSequenceSource` y `MemoryFrameSource`

- **Labels:** `imagen-apuntado`
- **Responsable:** Manulo · **Revisores:** Mireya, Javi
- **Objetivo:** Implementar la fuente de secuencias PNG sobre `dpot` (`io::loadFrame`) y la fuente en memoria para tests, según el contrato de la issue 1.
- **Requisito que cubre:** §3, §5 (Entrada) y §8.2.
- **Depende de:** 1 (aprobada) y 10 (lector del `.txt`).
- **Criterios de terminado:**
  - [ ] Orden por `NNNN`, índice relativo al primero, huecos como `Corrupt`, duplicados avisados.
  - [ ] Validación de la cabecera PNG (IHDR), ajustes por fotograma y herencia si falta el `.txt`.
  - [ ] Hora por prioridad: `frame_times.csv` → carpeta de sesión → nombre, con calidad e incertidumbre.
  - [ ] `skip_to` sin decodificar; vista `cv::Mat` sin copia sobre el `Frame` de `dpot`.
  - [ ] Tests: orden, huecos, corruptos, horas y «ningún caso lanza».

## 12. `PacedSource` (ritmo Fast / Realtime)

- **Labels:** `imagen-apuntado`
- **Responsable:** Adrián · **Revisores:** Adriana, Ramón
- **Objetivo:** Implementar el decorador de ritmo del contrato: Fast sin descarte; Realtime entrega el fotograma del instante actual, salta con `skip_to` y cuenta `dropped` y `dropped_decoded`.
- **Requisito que cubre:** §5 (~100 ms por fotograma, simulador en vivo).
- **Depende de:** 1 (aprobada).
- **Relacionadas:** 11 (`MemoryFrameSource`). Mientras no exista, las pruebas usan un doble de prueba propio, que se sustituye por `MemoryFrameSource` cuando esté.
- **Criterios de terminado:**
  - [ ] Reloj inyectable; Realtime sin periodo falla en `open()`; `request_stop()` despierta las esperas.
  - [ ] Tests con reloj simulado, incluido el de «los saltados no se decodifican».

## 13. Generador de imágenes sintéticas de posición conocida

- **Labels:** `experimento`
- **Responsable:** Ramón · **Revisores:** Adriana, Adrián
- **Objetivo:** Script (Python, marcado PRUEBA) que genera series PNG con su `.txt` y un fichero de verdad (posición real de cada objeto): fondo con ruido, estrellas puntuales o en trazo, satélite tenue, traza del haz y saturación, para las dos cámaras (escala, FWHM, Bayer RGGB o mono).
- **Requisito que cubre:** §2 (muestreo: ~1,4 px FWHM en la RASA, ~36 px en la 585MC) y §11 (registro de experimentos).
- **Depende de:** —
- **Criterios de terminado:**
  - [ ] Parámetros configurables y semilla fija (reproducible).
  - [ ] Series de ejemplo pequeñas en `tests/data/` y el resto generadas bajo demanda.
  - [ ] Documentado en `prototypes/python/` y en el registro de experimentos.

## 14. Prototipo: detección y centroide del satélite

- **Labels:** `experimento`, `imagen-apuntado`
- **Responsable:** Ramón · **Revisores:** Mireya, Juan
- **Objetivo:** Probar en Python técnicas de fondo, detección y centroide subpíxel (umbral kσ, centroide en ventana, centro de gravedad, ajuste gaussiano), apoyándose en lo que ya hace `dpot` (`detectStars`, `findBlobs`, `measureSpot`), y distinguir satélite de estrella por elongación y movimiento.
- **Requisito que cubre:** §5 (modo satélite, relativo al centro), §6 (flujo de procesado).
- **Depende de:** 13. Se valida también con las series reales del 28/10 (estrellas).
- **Criterios de terminado:**
  - [ ] Error del centroide medido frente a la verdad sintética, por técnica y por cámara.
  - [ ] Falsos positivos y negativos medidos; coste por fotograma estimado.
  - [ ] Saturación detectada en bruto, antes de filtrar.
  - [ ] Entradas en el registro de experimentos con la técnica elegida y las descartadas.

## 15. Prototipo: detección del haz láser

- **Labels:** `experimento`, `imagen-apuntado`
- **Responsable:** Javi · **Revisores:** Adriana, Dani
- **Objetivo:** Probar en Python la detección de la traza verde: canal verde en la ASI585MC (mosaico RGGB) y forma o diferencia temporal en la ASI2600MM (mono). Evaluar el `greenExcess` de `dpot`.
- **Requisito que cubre:** §5 (haz láser: no siempre se verá; si se detecta, se añade a la salida) y §6.
- **Depende de:** 13 (traza sintética). Datos reales con haz: pack del disco externo (contexto §3): receptor STARLETTE 2026-10-28_18_28_09Z (0–39 sin haz, 40–49 con haz) y LAGEOS2 2026-10-28_19_42_56Z (haz en toda la serie).
- **Criterios de terminado:**
  - [ ] Detección y posición medidas frente a la verdad sintética; casos sin haz sin falsos positivos.
  - [ ] Coste por fotograma estimado y limitaciones documentadas.
  - [ ] Entradas en el registro de experimentos.

**Nota.** Validación con datos reales: recomendada. En el receptor, el haz real es un resplandor por el borde del diafragma, no una traza como en las imágenes sintéticas (contexto §3). Lo que hay que localizar es la punta del cono, que marca la posición del láser (contexto §5, ROA 16/12).

## 16. Compilación reproducible y verificación de `dpot`

- **Labels:** `mapeo-estrellas`
- **Responsable:** Adrián · **Revisores:** Manulo, Guille
- **Objetivo:** `CMakePresets.json` en la raíz (ucrt64 y clang64, Debug y Release, como los de `dpot`) para evitar el problema del PATH, y verificar `dpot` con datos: base D80 descargada fuera del repo, `IT_SolveRasa` e `IT_SpotSfel` ejecutados.
- **Requisito que cubre:** §7 (entorno) y §4 (la librería `dpot`).
- **Depende de:** —
- **Criterios de terminado:**
  - [ ] Presets funcionando en los dos toolchains; README con la forma de compilar.
  - [ ] Base D80 descargada según `docs/dpot_databases_LEEME.txt`, fuera del repositorio, en `databases/` de la raíz (que el `.gitignore` ya excluye); tests de integración (`IT_SolveRasa`, `IT_SpotSfel`) ejecutados; tiempo de plate solving medido (¿12–17 ms?) y anotado en el registro de experimentos.

## 17. SuperNOVAS: instalación y cálculo de Az/El observados

- **Labels:** `mapeo-estrellas`
- **Responsable:** Manulo · **Revisores:** Adrián, Guille
- **Objetivo:** Dejar SuperNOVAS instalable en los dos toolchains (SuperNOVAS 1.8.0 con el overlay de Ángel y su parche `mingw-srwlock.patch`, instalado con `vcpkg install "supernovas[cpp]" --overlay-ports=vcpkg-overlays`), y diseñar e implementar el cálculo de Az/El observados de las estrellas en sustitución de `pointing::toHorizon`.
- **Requisito que cubre:** §7 (entorno: instalación de SuperNOVAS) y §9 (SuperNOVAS, EOP, refracción).
- **Depende de:** —
- **Relacionadas:** 8 (qué se usa de `dpot` y elección de la estrella principal).
- **Criterios de terminado:**
  - [x] Instalación documentada en el README y probada en ucrt64 y clang64.
  - [ ] Diseño breve en `docs/diseno/` revisado por el equipo: EOP del §9 interpolados por imagen, TAI−UTC, posición de `pointing::sfelSite()`, flujo `novas_make_frame` → `novas_sky_pos` → `novas_app_to_hor` y unidades de xp/yp comprobadas en `novas.h`.
  - [ ] Refracción con atmósfera estándar, marcada como SUPUESTO: el ROA indica no preocuparse por la refracción y tomar las posiciones de la montura como ya refractadas (contexto §9, 16/12).
  - [ ] Az/El de estrellas FK5 de las series del 28/10 comparados con la aproximación de `pointing/horizon.h` y anotados en el registro de experimentos.

## 29. `libs/calibration`: implementación del contrato de calibración

- **Labels:** `integracion`
- **Responsable:** Juan · **Revisores:** Manulo, Mireya
- **GitHub:** se asigna al crear la issue.
- **Objetivo:** Implementar `calibracion.md`: carga y validación del JSON sin excepciones (§10), `bind` (§12), `to_sky` y `to_deviation` (§2.2 y §11), `sky_to_px` y `deviation_between` (§4.4) y `calibration_bound` (§9).
- **Requisito que cubre:** §2 (tabla de telescopios y cámaras) y §8.3 (`calibration`); contrato de la issue 3.
- **Depende de:** 3 (aprobada) y 1 (`SeriesInfo`, implementado en la PR #56).
- **Relacionadas:** 18 (`core` usa `to_deviation`).
- **Criterios de terminado:**
  - [ ] Sin Qt y sin excepciones hacia fuera.
  - [ ] JSON de las dos cámaras en el repositorio.
  - [ ] Los 15 tests de `calibracion.md` §14 (los 1–4, 8–10, 13, 14 y 15 sin imágenes ni SuperNOVAS).
  - [ ] Tests registrados con `if(BUILD_TESTING)` (`arquitectura.md` §9.3).

## 30. `libs/result`: tipos de salida y serialización JSON

- **Labels:** `integracion`
- **Responsable:** Juan · **Revisores:** Dani (autor del contrato 2), Adriana
- **GitHub:** se asigna al crear la issue.
- **Objetivo:** Implementar los tipos de `contrato_salida.md` §2 y los de `estados.md` §11 en el espacio `tracking` (`arquitectura.md` D7), y la serialización JSON con nlohmann-json según §3: `null` explícito, enums como texto, NaN/inf → `null` con aviso y `correction` con las claves de vector.
- **Requisito que cubre:** §5 (salida serializable a JSON) y §8.7 (`result`); contratos de las issues 2, 3 y 4.
- **Depende de:** 2 (aprobada), 3 y 4.
- **Relacionadas:** 18 y 31 (usan estos tipos).
- **Criterios de terminado:**
  - [ ] Sin Qt; `to_json` no lanza.
  - [ ] Test que reproduce el ejemplo JSON de `contrato_salida.md` §4.
  - [ ] Test con NaN e infinito.
  - [ ] Un test por fila de la tabla de §4.

## 31. `libs/mount_signal`: señales externas

- **Labels:** `integracion`
- **Responsable:** Juan · **Revisores:** Guille (coautor del contrato 5), Adrián
- **GitHub:** se asigna al crear la issue.
- **Objetivo:** Implementar la interfaz `MountSignal` y la implementación simulada o manual según `senales_externas.md`, con `mount_link_timeout` y reloj inyectable (`arquitectura.md` §7).
- **Requisito que cubre:** §5 (señal de montura «en tránsito») y §8.6 (`mount_signal`, señales externas); contrato de la issue 5.
- **Depende de:** 5 (aprobada) y 30 (tipos `tracking`).
- **Relacionadas:** 18 (`core`).
- **Criterios de terminado:**
  - [ ] Sin Qt y sin excepciones.
  - [ ] Tests del corte del enlace (dentro y fuera del timeout) con reloj simulado.
  - [ ] Los tests que pida `senales_externas.md`.

---

# Fase 3 – Integración y validación

Núcleo, aplicaciones y pruebas del sistema completo. Mismas reglas comunes que la Fase 2. A partir de la
Fase 3, las testers revisan las issues de sus programadores (Adriana: Manulo y Adrián; Mireya: Javi y
Ramón). En las Fases 1 y 2 se mantienen los revisores ya asignados. Las issues 24 a 27 son las pruebas
que solo se pueden hacer con el sistema montado.

**Numeración en GitHub:** las issues 18–28 se crearon el 08/12/2026 como #42 (issue 18) a #52 (issue 28): plan N = #(N+24). Las 1–17 son plan N = #(N+13).

## 18. Núcleo: pipeline por fotograma (`core`)

- **Labels:** `integracion`
- **Responsable:** Juan, con Adrián · **Revisores:** Adriana, Mireya
- **Objetivo:** Implementar `core::Pipeline` (un paso por fotograma, sin hilos) y `core::Session` (bucle en el hilo de procesado) según la arquitectura (con `tracking::TrackingMachine` y `Params` de `estados.md` en `libs/core`, `arquitectura.md` D7): leer de la fuente, detectar, convertir con `calibration::to_deviation`, aplicar la máquina de estados y producir el `FrameResult`.
- **Requisito que cubre:** §5 (salida, pérdida de blanco, ~100 ms por fotograma), §6 (flujo) y §8.4 (`core`).
- **Depende de:** 2, 3, 4, 6, 11, 29, 30 y 31.
- **Relacionadas:** 19 y 20 (modos).
- **Criterios de terminado:**
  - [ ] `core` sin Qt; ninguna excepción sale del hilo de procesado (barrera de `arquitectura.md` §7).
  - [ ] `Session` entrega `FrameOutput` (fotograma + `FrameResult`) al `ResultSink`; parada limpia con `request_stop()`.
  - [ ] `tracking::TrackingMachine` y `Params` de `estados.md` implementados en `libs/core` (D7), con tests de transiciones.
  - [ ] Tests de integración con `MemoryFrameSource`: secuencia conocida → estados y vectores esperados.
  - [ ] Tiempo por fotograma (lectura y procesado) medido y anotado en el registro de experimentos.

## 19. Modo estrellas en el núcleo

- **Labels:** `integracion`, `mapeo-estrellas`
- **Responsable:** Manulo · **Revisores:** Adriana, Javi
- **Objetivo:** Integrar en `core` el modo estrellas: plate solving con `dpot`, elección de la estrella principal y medida con posición predicha (diseño de la issue 8), y Az/El con SuperNOVAS (issue 17).
- **Requisito que cubre:** §4, §5 (modo estrellas, plate solving) y §9.
- **Depende de:** 8, 17 y 18.
- **Criterios de terminado:**
  - [ ] Sobre las series del 28/10 se obtiene el desvío de la estrella principal en px y arcsec, en las dos cámaras.
  - [ ] El plate solving no se hace en cada fotograma (solo al buscar o perder la placa); tiempo de arranque medido.
  - [ ] Comparación con los desvíos medidos por el ROA (Matar: −18″ / −40″) anotada en el registro de experimentos.

## 20. Modos satélite y haz en el núcleo

- **Labels:** `integracion`, `imagen-apuntado`
- **Responsable:** Javi y Ramón · **Revisores:** Juan, Mireya
- **Objetivo:** Pasar a C++ las técnicas elegidas en los prototipos de detección del satélite (14) y del haz (15) e integrarlas en `core` como estrategias de detección (`arquitectura.md` §5).
- **Requisito que cubre:** §5 (satélite relativo a la referencia; haz) y §6.
- **Depende de:** 14, 15 y 18.
- **Criterios de terminado:**
  - [ ] Las técnicas elegidas, implementadas sin Qt y sin excepciones; las descartadas, documentadas en el registro.
  - [ ] Sobre imágenes sintéticas (13): error de centroide y falsos positivos/negativos dentro de lo medido en los prototipos.
  - [ ] Modo satélite: pérdida y recuperación del blanco según `estados.md`; modo haz: «visto / no visto» en cada resultado.

## 21. CLI: procesado sin interfaz y volcado

- **Labels:** `integracion`
- **Responsable:** Adrián · **Revisores:** Adriana, Manulo
- **Objetivo:** Aplicación de consola que procesa una serie (PNG, y vídeo cuando haya FFmpeg) sin GUI y vuelca un `FrameResult` por fotograma en CSV/JSON con el formato de la issue 7, para la memoria de I+D y las pruebas.
- **Requisito que cubre:** §8.9 (cli + tests) y §11 (registro de experimentos).
- **Depende de:** 7 y 18.
- **Criterios de terminado:**
  - [ ] `apps/cli`: parámetros de serie, cámara, modo, referencia y ritmo (Fast/Realtime).
  - [ ] Volcado CSV y JSON válido; código de salida 0 aunque se pierda el blanco.
  - [ ] Funciona en ucrt64 y clang64.

## 22. GUI con vídeo y overlay

- **Labels:** `integracion`, `gui`
- **Responsable:** Dani, con Guille · **Revisores:** Mireya, Ramón
- **Objetivo:** Interfaz Qt Widgets sobre los bocetos de la issue 9: vídeo, overlay (colores de referencia del ROA), etiquetas de resultado y estado, elección de modo y de referencia. El procesado va en otro hilo (`arquitectura.md` §6).
- **Requisito que cubre:** §4 (overlay de referencia), §5 (aplicación Qt, tres modos) y §8.8 (gui).
- **Depende de:** 9 y 18.
- **Criterios de terminado:**
  - [ ] Qt solo en `apps/gui`; recibe `FrameOutput` sin bloquear el procesado («último gana»).
  - [ ] Overlay completo: objetivo, otras estrellas, trayectoria, centro, diafragma, campo del C-SPAD (con su offset), punta del haz, punto de apuntado (objeto + offset) y vector entre ambos, ejes +Az/+El, escala y texto con desvío.
  - [ ] Estados y avisos siempre visibles (`Lost` con el último vector, `jump_check = Disabled`, calibración `Missing`…).
  - [ ] La interfaz no se congela ni se cierra al perder el blanco.

## 23. Simulador «en vivo»

- **Labels:** `integracion`
- **Responsable:** Juan · **Revisores:** Adrián, Javi
- **Objetivo:** Reproducir series reales o sintéticas a la cadencia real de la cámara (Realtime) como si fuera la cámara en directo, con opción de inyectar incidencias (blanco perdido, imagen negra, fotogramas corruptos, señal de montura).
- **Requisito que cubre:** §5 (entrada; tiempo real de operador) y §8.2 (frame_source).
- **Depende de:** 11, 12 y 13.
- **Criterios de terminado:**
  - [ ] Reproduce a 0,285 s (RASA) y 0,240 s (SFEL) por fotograma, o al periodo configurado.
  - [ ] Incidencias configurables y reproducibles (semilla fija).
  - [ ] Usable desde la CLI y la GUI.

## 24. QA: plan de pruebas del sistema

- **Labels:** `qa`, `docs`
- **Responsable:** Adriana, Mireya y Jose (trazabilidad con el DERS) · **Revisores:** Juan, Santi
- **Objetivo:** Documento con las pruebas del sistema completo: qué se prueba, con qué datos (sintéticos, series del 28/10, vídeos de pasadas cuando lleguen), criterio de aprobado y trazabilidad requisito → prueba.
- **Requisito que cubre:** §5 (todos los requisitos) y DERS.
- **Depende de:** 2, 4 y 6.
- **Criterios de terminado:**
  - [ ] Documento en `docs/` revisado y aprobado por el equipo.
  - [ ] Cada requisito de §5 del contexto y del DERS tiene al menos una prueba.
  - [ ] Recoge las pruebas que ya piden los contratos (estados §13, calibración §14, fuente) sin duplicarlas.

## 25. QA: robustez

- **Labels:** `qa`
- **Responsable:** Mireya y Santi · **Revisores:** Ramón, Juan
- **Objetivo:** Comprobar con el sistema completo que la aplicación nunca lanza excepciones ni se cierra: pérdida de blanco, imagen negra o saturada, fotogramas corruptos, cortes de la señal de montura y calibración ausente.
- **Requisito que cubre:** §5 (pérdida de blanco sin excepciones ni cierres).
- **Depende de:** 18, 21 y 23.
- **Criterios de terminado:**
  - [ ] Cada incidencia del plan de pruebas ejecutada con el simulador: cero excepciones y cero cierres; estado y vector retenido correctos.
  - [ ] Prueba larga (al menos 1 h en Realtime) sin crecimiento de memoria.
  - [ ] Resultados en el registro de experimentos.

## 26. QA: rendimiento y precisión

- **Labels:** `qa`
- **Responsable:** Adriana · **Revisores:** Manulo, Javi
- **Objetivo:** Medir con el sistema completo el tiempo por fotograma y el arranque, y la precisión del desvío frente a la solución conocida.
- **Requisito que cubre:** §5 (~100 ms por fotograma, arranque de 4–5 s) y §2 (nivel del arcosegundo).
- **Depende de:** 18, 19, 20 y 21.
- **Criterios de terminado:**
  - [ ] Tiempo por etapa y total, por cámara y por toolchain; arranque con plate solving.
  - [ ] Error del desvío frente a imágenes sintéticas y frente a los valores del ROA (Matar).
  - [ ] Conclusiones y límites anotados en el registro de experimentos.

## 27. QA: portabilidad

- **Labels:** `qa`
- **Responsable:** Adriana y Mireya · **Revisores:** Guille, Adrián
- **Objetivo:** Comprobar que todo compila y pasa los tests en ucrt64, clang64 y Linux (GCC), sin APIs de Windows.
- **Requisito que cubre:** §7 (dos toolchains y código portable a Linux/UNIX).
- **Depende de:** 18, 21 y 22.
- **Criterios de terminado:**
  - [ ] Compilación y `ctest` sin fallos en los tres entornos; resultados anotados.
  - [ ] Sin `windows.h` ni APIs propietarias (búsqueda en el código).

## 28. Demo y entrega al ROA

- **Labels:** `docs`
- **Responsable:** Antonio (coordina), con Santi (memoria y actas) · **Revisores:** todo el equipo
- **Objetivo:** Preparar la demostración para el ROA y cerrar la memoria de I+D con el registro de experimentos.
- **Requisito que cubre:** §11 (organización, plazo y registro de experimentos).
- **Depende de:** 24, 25, 26 y 27.
- **Criterios de terminado:**
  - [ ] Guion de la demo y prueba previa con el simulador y datos reales.
  - [ ] Memoria de I+D con decisiones, alternativas descartadas y resultados medidos.
  - [ ] Entrega acordada con el ROA (código, documentación e instrucciones de compilación).

---

## Carga por persona (issues como responsable, no revisiones)

| Persona | Rol | Fases 1–2 | Fase 3 | Total | Revisa |
|---|---|---|---|---|---|
| Juan | Diseñador | 1, 3, 4, 5, 6, 29, 30, 31 | 18 (lidera), 23 | 10 | 2, 8, 9, 14, 20, 24, 25 |
| Guille | Diseñador | 5, 6, 8 | 22 (con Dani) | 4 | 16, 17, 27, 31 |
| Adrián | Programador | 12, 16 | 18, 21 | 4 | 5, 8, 13, 17, 23, 27, 31 |
| Manulo | Programador | 11, 17 | 19 | 3 | 3, 7, 10, 16, 21, 26, 29 |
| Javi | Programador | 10, 15 | 20 | 3 | 1, 6, 11, 19, 23, 26 |
| Ramón | Programador | 13, 14 | 20 | 3 | 1, 4, 7, 12, 22, 25 |
| Dani | Diseñador | 2, 9 | 22 | 3 | 6, 15, 30 |
| Adriana | Tester | 7 | 24, 26, 27 | 4 | 3, 12, 13, 15, 18, 19, 21, 30 |
| Mireya | Tester | 7 | 24, 25, 27 | 4 | 4, 9, 10, 11, 14, 18, 20, 22, 29 |
| Jose | Analista | — | 24 | 1 (+ DERS) | 2, 5 |
| Santi | Analista | — | 25, 28 | 2 (+ actas) | (4), 24 |
| Antonio | Líder | — | 28 | 1 (+ coordinación y memoria) | — |

Las issues compartidas cuentan para cada persona. «Revisa» se calcula con los revisores de las issues 1–27 y 29–31; los paréntesis son revisiones opcionales, y la issue 28 la revisa todo el equipo. La carga de Juan es mayor a propósito: sus
contratos de la Fase 1 (1, 3, 4, 5 y 6) están aprobados. Jose, Santi y Antonio tienen además el análisis, las actas y la coordinación. Las issues 10 y 15 intercambiaron revisora (Mireya en la 10, Adriana en la 15) el 14/12/2026. La issue 5 pasa a ser compartida el 14/12/2026: la lidera Juan, con Guille. El 20/12/2026 se añaden las issues 29–31 (implementación de calibración, salida y señales externas), que el plan no recogía; las asume Juan.
