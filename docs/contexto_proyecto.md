# Contexto del proyecto: centrado automático por imagen – Estación SLR del ROA

Última actualización: 16/12/2026 (versión consolidada del 03/12/2026 más las respuestas del ROA del 05/12, 13/12, 15/12 y 16/12/2026; historial al final).

## 1. Dominio
**SLR (Satellite Laser Ranging).** La estación dispara pulsos láser a satélites con retrorreflectores y mide el tiempo de ida y vuelta (d = c·t/2) con precisión milimétrica. Usos: órbitas, geodesia, sistemas de referencia y, cada vez más, basura espacial. La estación San Fernando (SFEL) forma parte de la red ILRS.

**El problema.** La montura sigue al objeto con predicciones orbitales, pero queda un desvío residual respecto al eje del telescopio receptor. Hoy lo corrige el operador a mano. Queremos medir automáticamente, en cada fotograma, dónde está el objeto (y el haz láser, si se ve) respecto a un punto de referencia de la imagen, y dar el desvío en píxeles y en segundos de arco Az/El. El ROA integrará esa salida en su bucle de control; nosotros no movemos la montura ni disparamos el láser.

## 2. Telescopios y cámaras (confirmado por el ROA)
Ambos telescopios van en la misma montura (la "U"); cada cámara está fija a su telescopio. Los valores de calibración son **provisionales**: el ROA volverá a calibrar cuando esté instalado el sistema óptico nuevo. La calibración actual es la de la noche del 28/10/2026, sin agrupar (Bin 1) (confirmado por el ROA el 13/12).

| | RASA-8 + ASI2600MM Pro | SFEL-RX600 + ASI585MC Pro |
|---|---|---|
| Papel | **Apuntador**: campo amplio. Apuntado inicial del haz láser y centrado inicial del objeto/estrella | **Receptor** (telescopio principal, espejo de 600 mm): centrado fino |
| Cámara | Monocroma, 6248 × 4176, píxel 3,76 µm | Color, mosaico Bayer RGGB (según el ROA; se comprueba con la prueba de subplanos), 3840 × 2160, píxel 2,9 µm |
| Focal efectiva | 400 mm | ~7,89 m (nominal 7,2 m) |
| Escala | **1,9325 ± 0,0003″/px** (plate solving; 1σ entre campos) | **0,0758 ± 0,0003″/px** (parejas de estrellas Gaia DR3; presupuesto de error). Comprobación: 206,265 × 2,9 µm / 7890 mm ≈ 0,0758 |
| Campo | 3,35° × 2,24° | 4,85′ × 2,73′ |
| Ejes de imagen | x = +Az, arriba = +El | x = +Az, arriba = +El |
| Giro respecto a la montura | −0,76° ± 0,09° (dispersión 1σ de 4 medidas), fijo | +1,0° ± 0,2° (presupuesto de error), fijo |
| Paridad | Normal (sin espejo) | Normal (sin espejo) |
| Volteo de captura (ASICap) | `Flip = Horizon` | `Flip = None` |
| Eje del telescopio | Centro de la imagen | **Se supone centrado** (centro del sensor): el ROA indica que no se puede medir (13/12) |
| Láser visible | Sí, como un cono; la punta marca la posición del láser (ROA, 16/12) | Sí, como un resplandor verde difuso que entra por el borde del diafragma; solo se distingue separando el canal verde (comprobado el 14/12, §3); con más ganancia también se ve el cono (ROA, 16/12), pero nosotros no tocamos la ganancia |

Las incertidumbres del receptor son presupuestos de error dominados por un sesgo supuesto en el centroide de estrellas saturadas, no 1σ estrictas. El objetivo del ROA es trabajar **al nivel del arcosegundo**: no hace falta afinar más.

**Convención del giro:** es el ángulo de la cruz Az/El de la montura vista en la imagen, positivo en sentido antihorario, y se aplica a la imagen. Con +1,0° (receptor) la dirección +El se inclina 1° hacia la izquierda; con −0,76° (RASA), 0,76° hacia la derecha. Verificada con Matar: el modelo de `dpot` da −18,12″ / −39,72″ frente a los −18″ / −40″ medidos por el ROA.

**Consecuencias:**
- **Conversión px → Az/El**: escala **y** giro de cada cámara; la fila de píxel crece hacia −El. Desvío = **objeto − referencia** (confirmado por el ROA).
- **Salida en dos formas**: corrección en cielo (dAz·cos El, dEl) siempre; corrección de encoder (dAz = dAz·cos El / cos El) cuando se conoce la elevación.
- **Muestreo**: con seeing ~2,7″, una estrella ocupa ~36 px de FWHM en la ASI585MC (sobremuestreada: se puede reducir resolución sin perder precisión) y ~1,4 px en la RASA (submuestreada: el centroide subpíxel es crítico).
- **Saturación**: muchas estrellas brillantes saturan en RAW8; su FWHM no es el seeing y su centroide puede sesgarse. Hay que detectarla y marcarla.
- **Puntos de referencia**: centro del sensor (por defecto), diafragma de campo de SFEL y eje del receptor. El diafragma **no está del todo sujeto y se mueve un poco**: su posición es un dato medido por sesión (desplazado unos +45…+53, +41…+80 px del centro en las medidas disponibles). El eje del C-SPAD se supone centrado de forma permanente: no se puede medir (ROA, 13/12). Campo del C-SPAD de 73″ × 73″ (≈ 963 px en la ASI585MC) (ROA, 16/12; el valor de 50″ del log ILRS posiblemente esté desfasado). Requisito (ROA, 16/12/2026): su recuadro va centrado por defecto y con un offset configurable en Az/El, porque el C-SPAD nunca está del todo centrado en el diafragma.
- **Agrupación 2×2**: todo el material está en Bin 1. La calibración también se hizo sin agrupar (Bin 1), confirmado por el ROA el 13/12/2026; sus imágenes muestran, sin embargo, picos de 1020 = 4 × 255, observación sin explicar. Agrupar o usar superpíxeles en SFEL queda como experimento.

## 3. Datos
- **FITS: no se usan por ahora.** El sistema real trabaja con imágenes en memoria. Para pruebas: **PNG y vídeos AVI** de ASICap. El pack del disco externo incluye además series FITS (`.FIT`) de la noche del 05/11, y leerlas no es necesario por ahora: **[Propuesta]** no usar CFITSIO mientras haya las mismas estrellas en PNG.
- **RAW8** por ahora; RAW16 más adelante.
- **Material disponible**: series de calibración de la noche del 28/10/2026 (Polaris, Matar, Altair, FK5 1481), de las dos cámaras, entregadas con el paquete del ROA (§4). Las imágenes (4,1 GB) no van al repositorio.
- **Pack del disco externo** (carpeta `PARA_ALUMNOS_2026`, unos 200 GB; fecha de entrega sin registrar). Las imágenes no van al repositorio.
  - **Cámaras:** `Celestron\CapObj\` = RASA (ASI2600MM) y `Rx\CapObj\` = receptor (ASI585MC, RAW8 Bayer RGGB). Comprobado con los `.txt` de ASICap en cuatro series.
  - **Satélites:** BEACONC, CRYOSAT2, ETALON2, HY2B, HY2E, LAGEOS2, PAZ, SARAL, STARLETTE, TANDEMX y TERRASARX.
  - **Estrellas:** Altair, Deneb, FK5 1481, Matar, Polaris, FK5 838, FK5 908 y SALM.
  - **Noches:** 28/10/2026 y 05/11/2026.
  - **Formatos:** series PNG de 50 fotogramas con su `.txt` (TERRASARX tiene 101 y 127); vídeos AVI con su `.txt` (de 1,2 a 35 GB cada uno; son casi todo el volumen); series FITS (`.FIT`) de FK5 908 y SALM del 05/11.
- **Vídeos reales de pasadas:** hay vídeos AVI y series PNG de pasadas de satélites en el pack (ver arriba). En ellos los operadores mueven el haz y la montura, y el objeto "se vuelve loco" mientras la montura se estabiliza: hay que detectar y descartar esos tramos.
- **Haz láser en datos reales** (comprobado el 14/12; la hora de cada serie es la de la fecha de los ficheros, con 1 s de resolución):
  - **STARLETTE, 28/10:** el láser se enciende a las 18:28:21 UTC y se ve a la vez en las dos cámaras. Receptor, serie `Rx 2026-10-28_18_28_09Z` (300 ms): fotogramas 0–39 sin haz y 40–49 con haz. RASA, serie `Celestron 2026-10-28_18_28_15Z` (100 ms): fotogramas 0–21 sin haz y 22–49 con haz.
  - **LAGEOS2, 28/10:** haz en toda la serie, tanto en el receptor (`Rx 2026-10-28_19_42_56Z`, 400 ms) como en la RASA (`Celestron 2026-10-28_19_42_57Z`).
  - **Aspecto en la RASA:** un cono por perspectiva; la punta del cono marca la posición del láser (ROA, 16/12).
  - **Aspecto en el receptor:** no es una traza, sino un resplandor verde difuso que entra por el borde del diafragma; en LAGEOS2 se desplaza del borde hacia el centro. Solo se distingue separando el canal verde de R y B (exceso de verde G − k·(R+B)/2, con k = mediana(G)/mediana((R+B)/2) dentro del diafragma). En un visor normal, la imagen RAW sale gris. Según el ROA (16/12), es el mismo cono, que con la ganancia de estas series solo se ve como resplandor.
  - **Obturador rodante:** si el láser se enciende durante la lectura, solo parte del fotograma recoge el haz (fotograma 21 de la RASA de STARLETTE).
  - El láser sale por un telescopio lanzador distinto de los de seguimiento y recepción; el ROA corrige su desalineación con un sistema propio (ROA, 16/12).
- **Posición de la estación** (`pointing::sfelSite()`): 36,465258° N, 6,205305° W, 98,2684 m.

**Ficheros de ASICap:**
- **Nombre**: `AAAA-MM-DD-HHMM_d-CapObj_NNNN.PNG`, hora UTC con décimas de minuto; `NNNN` = número de fotograma. El nombre **trunca** las décimas (confirmado en 6 de 8 sesiones).
- **Un `.txt` por fotograma** (`<nombre>.PNG.txt`; 367 para 372 PNG en el material del 28/10). Empieza con una cabecera que identifica la cámara (`[ZWO ASI2600MM Pro]`, `[ZWO ASI585MC Pro]`) y sigue con líneas `Clave = Valor`, con unidades dentro del valor (`100ms`, `-0.5 C`, `6248 * 4176`). Incluye exposición, ganancia, Bin, área de captura y su origen (StartX/StartY), formato, debayer, temperatura, `Brightness` (offset o nivel de negro), `Flip` y `Timestamp Frames = OFF`, además de parámetros de USB y autoexposición que no usamos.
- **Los ajustes cambian dentro de una serie** (por ejemplo, 5 ganancias distintas en 17 fotogramas de RASA/Matar): ganancia, exposición y temperatura son datos por fotograma.
- **ASI585MC**: `Debayer Type = RGGB` con `Raw Format = ON` (mosaico en bruto) y `Flip = None`. **ASI2600MM**: `Flip = Horizon`. La calibración se hizo con esta misma configuración: no hay que voltear nada. La convención «x = +Az» vale para imágenes con ese volteo: si una fuente no lo aplicara, el signo de x cambiaría, por eso el volteo esperado es un parámetro de la calibración de cada cámara. DegorasZwoASI es configurable y aplicará el volteo que haga falta.
- **Valores típicos de las series del 28/10**: exposición 100 ms, ganancias entre 214 y 606 según serie y fotograma, temperatura del sensor en torno a −0,5 °C, `Hardware Bin = OFF`, `High Speed Mode = OFF`.
- **Vídeos AVI**: su `.txt` añade `Output Format = *.AVI`, `StartCapture`, `EndCapture`, `TimeZone = 0` y `FrameCount`. Ejemplo (`2026-10-28-1916_5-CapObj.AVI`, Altair, ASI2600MM): `StartCapture = 2026-10-28T19:16:31.237Z`, `EndCapture = 2026-10-28T19:17:35.494Z`, 226 fotogramas, ~3,5 fps (0,2856 s entre fotogramas; el límite lo pone la lectura USB del sensor de 26 MP), ~5,9 GB sin comprimir.

**Hora de cada fotograma:**
- `images/frame_times.csv` (`path,utc`, ISO 8601 con milisegundos y Z): hora de **escritura** del PNG según el reloj del PC de captura; exactitud absoluta sin comprobar. El primer fotograma se escribe 0,2–1,1 s después del inicio de la sesión.
- Respaldos: carpeta de sesión (inicio de captura al segundo, UTC) y nombre del fichero.
- Periodos medidos: RASA 0,285 s; SFEL 0,240 s.

**Lectura de vídeo:** la configuración PoC compila OpenCV **sin FFmpeg**, así que `cv::VideoCapture` no abre estos AVI. QtMultimedia queda descartada porque obligaría a leer vídeo desde la interfaz (Qt solo en la GUI). Por ahora, los AVI se convierten a secuencias PNG con un script de prueba en Python (`opencv-python` sí trae FFmpeg); la solución definitiva es añadir FFmpeg a OpenCV en el entorno: el ROA lo aceptó el 13/12 y lo añadimos nosotros con vcpkg (`opencv4[ffmpeg]`); mientras no esté, se siguen convirtiendo los AVI a PNG.

**Elevación y montura:** el ROA pasó el 15/12/2026 el log de posiciones de la montura del 28/10 (`posiciones.dat`, 2,6 MB). Va a la carpeta compartida del equipo, no al repositorio.
- **Qué es (ROA, 15/12):** lecturas de los encoders de la montura, corregidas para que sean coordenadas absolutas en el cielo, con acimut 0° = norte y elevación 0° = horizontal.
- **Formato:** una línea por muestra, «hora UTC ISO;acimut;elevación», en grados con 6 decimales (ejemplo: `2026-10-28T18:36:48.865Z;0.7693;36.4065`). Fin de línea CRLF.
- **Cobertura:** 59 554 muestras, cada 0,5 s, desde el 28/10/2026 13:30 UTC hasta el 29/10/2026 12:17 UTC. Sin líneas vacías ni mal formadas, siempre en orden de tiempo. Acimut de 0 a 360° (N = 0°, E = 90°); elevación de −0,2° a 85,6° (aparcada a −0,2° al final).
- **Huecos:** 9 de más de 5 s. Los de la noche son de 19:13:07 a 19:15:10 y de 19:31:06 a 19:32:55. Ninguno afecta a las series de calibración ni a las del haz.
- **Comprobación (15/12):** comparado con el Az/El calculado con SuperNOVAS 1.8.0 (atmósfera estándar) a la hora de las series de calibración, las diferencias son de 0,0003° a 0,0022° (≤ 8″): Polaris 18:36:49, Altair 19:18:04, Matar 19:24:41 y FK5 1481 19:30:04.
- **Refracción:** la elevación del log coincide con la refractada, no con la geométrica (a esas alturas la refracción es de 17″ a 78″). Las coordenadas del log son observadas (confirmado por el ROA, 16/12), así que para comparar con ellas hay que aplicar la refracción (§9).
- **Velocidad de la montura durante las series:** STARLETTE ≈ 524″/s (a unos 13° de elevación), LAGEOS2 ≈ 160″/s y Altair ≈ 15″/s (sidérea).
- **Uso [Propuesta]:** la elevación de cada fotograma del 28/10 se obtiene interpolando el log a la hora del fotograma.
- **En operación**, la elevación debería llegar con cada fotograma. Con estrellas también se puede calcular a partir de la hora del fotograma, la posición de la estación y la de catálogo; con satélites haría falta la predicción orbital o la telemetría de la montura.

## 4. Base del ROA: librería `dpot` (entregada el 17/11/2026)
Librería estática C++17 `DegorasOpticalTracking` (namespace `dpot`), integrada **sin modificar** en `libs/dpot/`. Tiene 8 capas con reglas de dependencia comprobadas por un test (`UT_LayerRules`) y no usa vcpkg ni OpenCV: faster-astap y stb van en `thirdparty/`. El ROA nos da libertad completa para usarla, integrarla y modificarla; es una prueba de concepto. Es la base del modo estrellas y de la conversión a Az/El.

- **Contenido**: detección (`detectStars`, `findBlobs` con elongación, fondo por rejilla), medida (`measureStar`, `measureSpot` con centroide en ventana y centro de gravedad), plate solving con **faster-astap** incluido (`solve::Solver`, sin excepciones, un solve a la vez por instancia; 12–17 ms por imagen RASA en memoria según su documentación, sin verificar; leer un PNG de 26 MP cuesta ~100 ms), modelo de cámara (`pointing::CameraModel{arcsecPerPixel, rollDeg, mirrored, axisX, axisY}`, con las dos cámaras fijas en código; `frameToMount` y `starOffset` dan `MountOffset{dAzCosEl, dEl}` en arcsec; su documentación describe el giro de la RASA como dependiente de la elevación, de −0,6° a −0,8°, pero el ROA indica usar el valor fijo), Az/El aproximados (`toHorizon`), catálogo FK5 y nombres IAU, lectura de PNG y de hora (`io::loadFrame`, `io::captureTime`). Herramientas `dpot_identify` y `dpot_spot`.
- **Tests**: 15; con los dos toolchains pasan 13 y 2 salen omitidos (`IT_SpotSfel`, `IT_SolveRasa`) porque necesitan las imágenes y la base de estrellas D80 (1,3 GB), que no van en el repositorio (`docs/dpot_databases_LEEME.txt`). Con la D80 y las imágenes colocadas, los tests de integración funcionan (comprobado por el equipo, 07/12/2026).
- **Convenciones**: píxeles en base 0, x a la derecha, y hacia abajo, centro del píxel superior izquierdo en (0,0). Ángulos en radianes salvo sufijo Deg/Arcsec. `common::Frame` guarda `uint16`; los datos de 8 bits van ×257 y `raw(x,y)` devuelve el valor original.
- **faster-astap** ([Pop-Vlad/faster-astap](https://github.com/Pop-Vlad/faster-astap), port C++17 del solver de ASTAP): `astap_solve` es una réplica de `astap_cli` unas 8 veces más rápida, y `astap_index_solve` usa un índice de todo el cielo para resolver a ciegas en milisegundos. Hay paquete de Python (`pip install faster-astap`) útil para experimentos. ASTAP como programa gráfico solo sirve para apilar imágenes.
- **Licencias**: `dpot` es GPL-3.0-or-later (Degoras Project Team); faster-astap, MPL-2.0 (con un parche mínimo); stb, MIT o dominio público; catálogo de nombres IAU-CSN, Creative Commons **con atribución** (citar al WG Star Names de la IAU).
- **Lo que no tiene** (y cubren nuestros contratos): interfaz de fuente de fotogramas, carga de calibración desde JSON, dAz de encoder, salida única serializable, máquina de estados y señal de montura.
- **Método de referencia del ROA** (experimentos de calibración): detección por fondo + 3σ; centroide en ventana (4σ) y centro de gravedad; seeing como FWHM de estrellas no saturadas (mediana 2,7″ esa noche).
- **Overlay de referencia**: estrella principal (rojo), otras estrellas (verde), trayectoria en todos los fotogramas (amarillo), centro de imagen (magenta), diafragma (naranja), campo del C-SPAD (cian) (73″ × 73″, con offset Az/El configurable; ROA, 16/12), ejes +Az/+El, escala en arcsec y texto con centroide y desvío en px y en arcsec.

## 5. Requisitos de la aplicación
- **Aplicación de experimentación**, escritorio, **Qt** simple. Sin interfaces web.
- **Entrada**: ficheros (imágenes y vídeos). En el sistema real se leerá de las cámaras con **DegorasZwoASI** (antes citado como DegorasASI; [DegorasProjectTeam/DegorasZwoASI](https://github.com/DegorasProjectTeam/DegorasZwoASI), wrapper del ROA sobre el SDK de ZWO). No es obligatorio integrarlo, pero **la arquitectura debe permitirlo fácilmente**. Admite lecturas bloqueantes en bucle o un callback que vaya metiendo los fotogramas en una estructura; elegimos nosotros (ROA, 13/12). **[Propuesta]** lectura bloqueante dentro de la fuente, que encaja con el contrato *pull*.
- **Una sola aplicación con tres modos**: **estrellas**, **satélite** y **haz láser**, sobre el mismo núcleo (propuesta de Ángel, «lo más elegante»).
- **Salida**: estructura C++ **serializable a JSON** (nlohmann-json), mostrada como etiquetas y overlay. Campos mínimos: desvío en **píxeles y en arcsec**, con el acimut en las dos formas (cielo y encoder), posición del centroide y estado de detección; ampliable (seeing/FWHM, haz láser, saturación…).
- **Estado del seguimiento**: el bucle del ROA recibe el estado del seguimiento en cada resultado, haya o no cambios (ROA, 13/12).
- **Objetivos**: satélites con retrorreflector y también **basura espacial** (ROA, 05/12/2026).
- **Satélites: trabajo relativo al punto de referencia.** No hace falta su posición real en el cielo: basta la distancia al punto de referencia con la escala calibrada.
- **Señal "montura aplicando offsets / en tránsito"**: hoy no existe; el ROA la añadirá. La aplicación debe estar preparada para recibirla y **dejar de actuar mientras esté activa**. **La definición de la señal la proponemos nosotros**, y los cortes del enlace serán de microsegundos: el algoritmo debe seguir (ROA, 05/12/2026). El filtrado de maniobras por análisis de imagen es complementario.
- **Haz láser**: lo hacemos nosotros. Color → canal verde; monocroma → por forma o diferencia temporal. No siempre se verá; si se detecta, se añade a la salida. No hay un tiempo normal sin verlo; en el futuro podría haber una señal de "láser disparando" (ROA, 05/12/2026). Requisito (ROA, 16/12/2026): la punta del cono marca la posición del láser; la corrección la lleva al punto de apuntado, que es la posición del objeto más un offset configurable en Az/El (por defecto 0, 0 = sobre el objeto; a veces se dispara algo a la izquierda y abajo).
- **Plate solving**: con faster-astap dentro de `dpot`. Con posición de la montura, resolución acotada; sin ella, a ciegas. Una vez resuelta una placa, volver a resolver es rápido.
- **Satélites**: no hay herramienta conocida; toca investigar.
- **Python + OpenCV** permitido para experimentos.
- **Tiempo real de operador**: ~100 ms por fotograma; arranque de 4–5 s aceptable.
- **Pérdida de blanco**: estado "perdido", último valor congelado, sin excepciones ni cierres. Una vez detectado el satélite, la posición se mantiene aunque no se encuentre; para basura espacial vale el mismo criterio o uno configurable (ROA, 05/12/2026).
- **Red (ZMQ)**: solo si da tiempo (zeromq/cppzmq no están en la configuración del entorno).
- **Licencia**: el repositorio va bajo **GPL-3.0-or-later**, como `dpot`. El copyright de nuestro código va a nombre de los autores; el ROA nos citará como colaboradores al integrarlo. Los ficheros de faster-astap conservan su licencia MPL-2.0.

## 6. Flujo de procesado (propuesta)
1. **Estabilidad**: detectar maniobras de la montura o del haz (salto brusco del centroide, emborronamiento, cambio global de la imagen, señal de montura) y marcar el fotograma como "inestable" sin usarlo para el vector.
2. **Preprocesado**: fondo, ruido, máscara del diafragma y saturación (detectada en bruto, antes de filtrar).
3. **Detección y centroide**: fondo + kσ, centroide en ventana; en SFEL, opcionalmente superpíxel o agrupación.
4. **Desvío**: respecto al punto de referencia configurable, en px y en arcsec Az/El.
5. **Haz láser**: punta del cono (verde en la 585MC; forma o diferencia temporal en la 2600MM) y vector de la punta al punto de apuntado (objeto + offset).
6. **Salida**: estructura → JSON, etiquetas y overlay.

Máquina de estados: *buscando → siguiendo → inestable (maniobra) → siguiendo*, y *perdido* (último valor congelado). Detalle en `docs/diseno/estados.md`.

## 7. Entorno de desarrollo
- **Generador**: github.com/AngelVeraHerrera/WindowsDevDrive-Env-Setup. Configuración oficial: `drivenv-cfg_proc-video_v1.0.0.json` (Degoras Project PoC-proc-video, 9/11/2026).
- **Toolchains**: **ucrt64** (GCC 16.2.0, recomendado) y **clang64**; el código debe compilar con los dos.
- **Portabilidad**: el código del producto debe ser portable a Linux/UNIX: nada de `windows.h` ni APIs propietarias; usar la biblioteca estándar (`std::filesystem`, `std::thread`, `std::chrono`).
- **Versiones**: Qt 6.11.2, OpenCV 4.14.0 (sin FFmpeg; se añadirá con vcpkg, aceptado por el ROA el 13/12), spdlog 1.17.0, fmt 12.2.0, nlohmann-json, curl 8.23.0, openssl 3.6.5.
- **Estándar de C++**: C++20 confirmado por el ROA (13/12): no es un problema y ellos pasarán a C++20 más adelante. `dpot` sigue en C++17 en su target.
- **Letra de unidad**: libre al generar; un disco importado conserva la del original (en el de Juan, `S:`, entorno `DegorasPoCProcVideo`). El VHDX se monta con una tarea al arrancar; si `S:` no aparece, montar el `.vhdx` de `C:\DevDrives` con doble clic.
- **Generación completa**: ~6 h 30 min, pico de 17,5 GB de RAM (OpenCV con GCC). Con 16 GB de RAM, bajar la concurrencia o importar un disco exportado (`tools\Export-DevDrive.ps1`).
- Sin Hyper-V (Windows Home, o Pro sin activarlo): `force_diskpart: true`. Ángel pide comentarios sobre ese camino (el paso 1 abortaba por falta de Hyper-V antes de llegar a la alternativa con diskpart).
- **Lanzadores**: uno de consola y uno de Qt Creator por toolchain (`S:\env\launcher\...`). Compilar siempre desde ellos: otra consola puede colar un CMake o un compilador de Windows. CMake + Ninja con el toolchain de vcpkg; compilaciones en `S:\bt\<triplet>`. QMake prohibido.
- **SuperNOVAS 1.8.0**: no viene en la configuración. Se instala con el overlay del repositorio, en cada lanzador: `vcpkg install "supernovas[cpp]" --overlay-ports=vcpkg-overlays`. El port de la baseline del entorno (1.7.2, Unlicense, depende de curl) no compila con MinGW (falta `<threads.h>`); el overlay de Ángel lleva el parche `mingw-srwlock.patch`. Se enlaza con `find_package(supernovas CONFIG REQUIRED)`.

## 8. Arquitectura
Targets CMake separados; Qt solo en `apps/gui`.

1. **libs/dpot**: librería del ROA (detección, medida, plate solving, modelo de cámara). Sin modificar.
2. **frame_source**: interfaz "siguiente fotograma + hora + metadatos". Implementaciones: secuencia PNG (sobre `dpot`), memoria (tests) y ritmo Fast/Realtime; vídeo cuando haya FFmpeg; DegorasZwoASI en el futuro. Contrato: `docs/diseno/fuente_fotogramas.md`.
3. **calibration**: parámetros por cámara desde un JSON, construidos sobre `pointing::CameraModel`; puntos de referencia y conversión px → arcsec. Contrato: `docs/diseno/calibracion.md`.
4. **core** (C++ puro): estabilidad, preprocesado, detección, centroide, haz, conversión y máquina de estados. Devuelve siempre un resultado con estado. Contrato de estados: `docs/diseno/estados.md`.
5. **astrometry**: plate solving (faster-astap vía `dpot`) y Az/El observados con SuperNOVAS.
6. **mount_signal**: entrada de la señal de montura (hoy simulada o manual), ampliada a señales externas (issue 5), incluida la futura `laser_firing`.
7. **result**: estructura de salida y serialización JSON.
8. **gui** (Qt Widgets): vídeo, overlay y etiquetas; procesado en otro hilo.
9. **cli + tests**: procesar series sin GUI y volcar CSV/JSON para la memoria de I+D.

## 9. Astrometría precisa (Az/El observados de estrellas)
- Usar **SuperNOVAS**, no la aproximación `pointing/horizon.h` de `dpot`, que no aplica nutación, aberración ni refracción. Para cos(El) en la corrección de encoder, la aproximación basta salvo cerca del cénit.
- Posición de la estación: `pointing::sfelSite()`.
- Parámetros de orientación de la Tierra (interpolar linealmente a la hora de cada imagen):

| Fecha | xp (″) | yp (″) | UT1−UTC (s) |
|---|---|---|---|
| 2026-10-28, 0h UTC | 0,144251 | 0,318440 | −0,0517904 |
| 2026-10-29, 0h UTC | 0,142830 | 0,318192 | −0,0526037 |

  TAI−UTC = 37 s. Hacia las 19:12 UTC del 28/10 (fracción ≈ 0,8): xp ≈ 0,143114″, yp ≈ 0,318242″, UT1−UTC ≈ −0,052441 s.
- **Unidades en SuperNOVAS 1.8.0** (comprobadas en el código fuente de la v1.8.0):
  - UT1−UTC en segundos.
  - `xp`, `yp` en `novas_make_frame()` van en mas (miliarcosegundos): los EOP del IERS vienen en segundos de arco (`novas_eop` los guarda en ″) y se multiplican por 1000. Fuente: documentación de `novas_make_frame()` en `src/c99/frames.c`.
  - Desde la 1.8, `novas_set_time()` no usa el parámetro `leap`: toma los segundos intercalares de su tabla interna. Se puede pasar 37, pero no tiene efecto (la documentación recomienda 0 o −1). Fuente: documentación de `novas_set_time()` en `src/c99/timescale.c`. Comprobado numéricamente el 13/12/2026.
- **Flujo recomendado**: `novas_make_frame` → `novas_sky_pos` → `novas_app_to_hor`, con el modelo de refracción elegido.
- **Refracción** — Requisito (ROA, 17/11/2026; sustituido el 16/12, ver al final del bullet): presión, temperatura y humedad de la noche, buscadas en un histórico meteorológico; si no se encuentran, atmósfera estándar a nivel del mar. La presión es la de la estación (a 98 m), no el QNH de los METAR. La fuente de los valores se cita en el registro de experimentos. La humedad se rellena a mano en el observador. El 13/12 Ángel indicó que «la refracción ya está aplicada en las imágenes»; interpretación, compatible con la respuesta del ROA del 16/12: todas nuestras medidas son relativas dentro de la imagen, donde la refracción afecta igual a todos los puntos y la solución la absorbe (`experimento/docs/11_apuntado_altaz.md`, líneas 29 y 152: < 1″ entre puntos a 3′); solo haría falta para comparar Az/El absolutos con los encoders de la montura. Comprobado el 15/12: el log de la montura (coordenadas absolutas en el cielo) da elevaciones que coinciden con las refractadas (≤ 8″) y no con las geométricas (17″–78″ de diferencia), así que para comparar Az/El absolutos con la montura hay que aplicar la refracción (§3). En las medidas relativas dentro de la imagen sigue absorbiéndose. El ROA (16/12): «sobre la refracción no os preocupéis»; las posiciones de la montura se toman como ya refractadas. **[Propuesta]** En el cálculo con SuperNOVAS basta la atmósfera estándar (**SUPUESTO**; diferencias ≤ 8″ con el log de la montura, §3); no se busca el histórico meteorológico.

## 10. Preguntas abiertas
- Patrón Bayer de la ASI585MC: las posiciones del verde, (0,1) y (1,0), quedan confirmadas con el haz de 532 nm (14/12); falta distinguir R de B con la prueba de subplanos sobre un PNG real.
- FFmpeg: aceptado por el ROA el 13/12; pendiente de añadirlo con vcpkg (`opencv4[ffmpeg]`) y probarlo.
- Si al final hay ZMQ, añadir zeromq/cppzmq a la configuración.
- Formato de la señal de montura: lo propone el equipo (requisito, ROA 05/12); propuesta en `docs/diseno/senales_externas.md` (issue 5, #18, en revisión), pendiente de enviar al ROA tras la revisión.

## 11. Organización
- **Comunicación**: Discord con Ángel Vera (entorno, arquitectura, ASTAP), Jesús Relinque Madroñal (contacto técnico del ROA) y los técnicos de la estación.
- **Repositorio oficial**: `uca-degoras/degoras-slr-autocenter`. Todo cambio entra por pull request con al menos una revisión; las tareas están en `docs/plan-issues.md` y en las issues de GitHub.
- **Plazo**: final del cuatrimestre.
- **Registro de experimentos** desde el primer día (técnica, parámetros, datos, resultado, decisión), también de lo descartado.

## 12. Historial
- **03/11/2026**: reunión inicial con el ROA.
- **11/11/2026**: segunda ronda de respuestas de Ángel (cámaras, ejes, salida en dos formas, formato de datos, plate solving).
- **17/11/2026**: entrega del paquete `dpot` con las imágenes del 28/10; indicación de usar SuperNOVAS con los EOP y refracción.
- **18/11/2026**: licencia GPL-3.0-or-later, giro de la RASA fijo y libertad completa sobre `dpot`.
- **23/11/2026**: overlay de SuperNOVAS 1.8.0 con el parche para MinGW.
- **30/11/2026**: respuestas sobre la calibración (signo, incertidumbres, escala de la RASA, elevación, diafragma, eje del C-SPAD y validez).
- **03/12/2026**: versión consolidada de este documento.
- **05/12/2026**: respuestas sobre vector retenido (la posición se mantiene aunque no se encuentre el satélite; basura espacial, mismo criterio o uno configurable), señal de montura (la definición la proponemos nosotros; cortes de microsegundos, el algoritmo sigue) y haz (no hay un tiempo normal sin verlo).
- **07/12/2026**: los tests de integración de `dpot` con la base D80 funcionan en el equipo. Enviado al ROA el estado del proyecto con nuevas preguntas (C++17, DegorasASI, registro de la montura) y la petición de FFmpeg en el entorno.
- **08/12/2026**: plan de la Fase 3 aprobado; issues 18–28 creadas como #42–#52. Portabilidad a Linux/UNIX añadida como requisito del entorno (§7).
- **09/12/2026**: el criterio de refracción (§9) se marca como requisito del ROA del 17/11; la pregunta abierta queda limitada al registro meteorológico propio de la estación.
- **13/12/2026**: cerradas las preguntas sobre SuperNOVAS 1.8.0 (unidades de `xp`/`yp` en mas; `leap` sin efecto en `novas_set_time`) con el código fuente (§9).
- **13/12/2026**: respuestas del ROA (estado en cada resultado, C++20, DegorasZwoASI con lectura bloqueante o callback, FFmpeg con vcpkg, Bin 1, calibración del 28/10 sin agrupar, C-SPAD no medible y su campo, registro de la montura y comentario sobre la refracción).
- **14/12/2026**: la issue 5 (señales externas) pasa a ser compartida, la lidera Juan con Guille; borrador del contrato `senales_externas.md` en revisión (#18). Preguntas al ROA sobre refracción, C-SPAD y registro de la montura. Pack de imágenes del disco externo: haz visible en las dos cámaras (STARLETTE y LAGEOS2).
- **15/12/2026**: el ROA pasa el log de posiciones de la montura del 28/10 (encoders corregidos a coordenadas absolutas en el cielo; comprobado con las estrellas de calibración, ≤ 8″); pregunta al ROA sobre la geometría del láser.
- **16/12/2026**: respuestas del ROA: refracción (posiciones de la montura ya refractadas), C-SPAD (73″ × 73″ con offset Az/El configurable) y geometría del láser (lanzador distinto; la punta del cono marca la posición del láser y se lleva al objeto más un offset Az/El).

**Correspondencia con la numeración anterior** (los contratos y el plan de issues escritos antes del 03/12 citan la antigua):

| Antes | Ahora |
|---|---|
| §1–§3 | §1–§3 (mismos temas) |
| §4 (método de referencia del ROA) | §4 (dentro de la librería `dpot`) |
| §5, §6, §7 | §5, §6, §7 |
| §8.1 frame_source | §8.2 |
| §8.2 core | §8.4 |
| §8.3 calibration | §8.3 |
| §8.4 astrometry | §8.5 |
| §8 «5b» mount_signal | §8.6 |
| §8.5 result | §8.7 |
| §8.6 gui | §8.8 |
| §8.7 cli + tests | §8.9 |
| §9 (preguntas abiertas) | §10 |
| §10 (organización) | §11 |
| §11 (paquete del ROA, hallazgos y respuestas) | §2–§4 (cámaras, datos y `dpot`), §7 (entorno y SuperNOVAS) y §9 (astrometría) |
