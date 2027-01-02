# Flujo de paso de Python a C++ del detector de haz

**Módulo:** detector del haz láser (experimento 2026-12-13, issue 15 / #28; fase de implementación de la issue 44)
**Ámbito:** traducción de `deteccion_haz.py` a `libs/core` y comprobación de que ambas versiones producen la misma salida.
**Documentos relacionados:** `beam_detector_documentacion.md` (API y funciones del C++).

---

## 1. Qué se ha hecho

Se ha hecho una **traducción fiel**, no una copia línea a línea. Cada función del `.cpp` tiene el nombre y la función de su equivalente en Python, y el orden de los pasos es el mismo. Las diferencias de lenguaje (tipos, memoria, errores) sí son distintas, y están listadas en la sección 2.2.

La traducción se ha verificado comparando la salida de ambas versiones sobre los mismos ficheros PNG (sección 6). El resultado es que coinciden en la decisión «visto / no visto» y en la posición de la punta en todos los bancos probados.

### 1.1 Entrada de cada versión

Las dos versiones no empiezan igual. Python recibe una ruta y carga la imagen él mismo; C++ recibe una imagen ya cargada por otra capa.

- **Python:** `detectar_haz_verde(ruta, tipo)` recibe la ruta de un PNG, lo carga con su propio código (PIL) y después ejecuta la detección.
- **C++:** `beam_bank.exe` crea un `PngSequenceSource` de `frame_source`, que carga cada PNG con `dpot` y entrega un `Frame`. Ese `Frame` es lo que recibe `BeamDetector::detect`.

**La traducción real es la detección, no la carga.** Lo traducido son los pasos de análisis del flujo: construcción de la señal, comprobación de haz, agrupación, extremos y punta. La carga de la imagen no está traducida: la hace `frame_source` (a través de `beam_bank`). Por eso el C++ equivale a la parte de detección de `detectar_haz_verde`, no a la función completa.

**Consecuencia para la comparación.** Cada lado lee los PNG con un lector distinto (PIL en Python, `dpot` en C++). La igualdad demostrada en la sección 6 es solo del algoritmo si ambos lectores producen los mismos píxeles de entrada. Ese punto no se ha verificado todavía; la comprobación pendiente consiste en calcular un estadístico por imagen (por ejemplo, la suma de píxeles) en Python con PIL y en C++ sobre `frame.view()`, y comparar los resultados.

### 2.1 Correspondencia de funciones

| Python (`deteccion_haz.py`) | C++ (`beam_detector.cpp`) |
|---|---|
| `mediana` / `np.median` | `mediana` |
| `np.percentile` (99.5) | `percentil_lineal` |
| `mascara_circular` | `mascara_circular` |
| `cargar_imagen_gris` | `cargar_imagen_gris` |
| `convertir_mosaico_a_color` / extracción de planos | `mosaico_de`, `plano_de`, `planos_de` |
| `calcular_verde_de_mas` | `calcular_verde_de_mas` |
| `realzar_verde` | `realzar_verde` |
| reducción 2×2 y cielo (RASA) | `reducir_2x2`, `cielo_rasa`, `senal_rasa` |
| `scipy.ndimage.gaussian_filter` | `nucleo_gaussiano`, `indice_reflejado`, `gaussian_filter` |
| comprobación de haz | `no_hay_haz` |
| `ndimage.label` (8 vecinos) | `etiquetar_8_vecinos` |
| `encontrar_mancha_mas_grande` | `encontrar_mancha_mas_grande` |
| `encontrar_extremos_de_mancha` | `encontrar_extremos_de_mancha` |
| brillo alrededor de cada extremo | `brillo_entorno`, `separar_punta_e_inicio` |
| paso a imagen completa | `a_imagen_completa_x`, `a_imagen_completa_y` |
| `detectar_haz_verde` / `ejecutar_pipeline` | `BeamDetector::detect` |

### 2.2 Diferencias deliberadas

Son diferencias de implementación o de alcance. No cambian el algoritmo.

| Aspecto | Python | C++ | Motivo |
|---|---|---|---|
| Precisión | `float32` en la carga | `double` en todo | Simplicidad; coincide con `float64` de numpy en el resto del cálculo. |
| Cámara | Autodetección (`AUTO`) | `series->camera_id` | La cámara ya es un dato de la serie en el proyecto. |
| Patrón Bayer | Solo RGGB | RGGB, GRBG, GBRG, BGGR | El proyecto necesita otros patrones. |
| Dimensiones impares (585MC) | Falla | Devuelve `nullopt` | No interrumpir el pipeline. |
| Salida | Punta e inicio | Solo la punta (`BeamDetection`) | El contrato de `core` solo guarda la punta. |
| Errores | Excepciones de Python | `std::optional`, sin excepciones propias | Convención del proyecto. |
| Gaussiana | `scipy.ndimage` | Implementación propia con las mismas reglas (radio 8, borde `reflect`) | Evitar diferencias de núcleo y de borde con OpenCV. |

Nota: la equivalencia es **funcional**. Las diferencias de la tabla anterior no alteran el resultado en los bancos probados, pero sí pueden hacerlo en datos que no hemos probado (por ejemplo, patrones Bayer distintos de RGGB, donde Python no tiene referencia).

---

## 3. Herramientas usadas

### 3.1 Código del detector (C++)

| Fichero | Ubicación | Qué es | Para qué sirve |
|---|---|---|---|
| `beam_detector.hpp` | `libs/core/include/degoras/core/` | Cabecera pública. | Define `BeamParams`, `CameraKind`, `camera_kind` y `BeamDetector`. |
| `beam_detector.cpp` | `libs/core/src/` | Implementación. | Contiene el port de cada función del Python. |
| `CMakeLists.txt` de `core` | `libs/core/` | Configuración de compilación. | Se añadió `src/beam_detector.cpp` a la librería `degoras_core`. |
| `beam_bank.cpp` | `libs/core/tools/` | Herramienta de línea de comandos. | Recorre una carpeta de PNG y escribe un CSV con el resultado por fotograma. Es el «ejecutable» que usamos para generar los CSV de C++. |

El ejecutable `beam_bank.exe` se compila con CMake en `build-ucrt64\libs\core\`. Se compila con:

```bash
cmake --build build-ucrt64 --target beam_bank -j
```

Su uso:

```bash
./build-ucrt64/libs/core/beam_bank.exe <carpeta> <ASI585MC|ASI2600MM> <salida.csv>
```

Lee los PNG de la carpeta con `PngSequenceSource` de `frame_source`, ejecuta `BeamDetector::detect` en cada fotograma y escribe una línea por fotograma: `indice,visto,x,y`.

### 3.2 Código del detector (Python)

| Fichero | Ubicación | Qué es | Para qué sirve |
|---|---|---|---|
| `deteccion_haz.py` | `prototypes/python/deteccion_haz/` | Detector original del experimento. | Es la referencia: el C++ se ha traducido desde aquí. No se ha modificado. |
| `exportar_python.py` | `prototypes/python/deteccion_haz/` | Script auxiliar nuestro. | Ejecuta `detectar_haz_verde` sobre una carpeta de PNG y escribe un CSV con el mismo formato que `beam_bank`. Argumentos: `<carpeta> <585MC|RASA> <salida.csv>`. |
| `comparar_beam.py` | `prototypes/python/deteccion_haz/` | Script auxiliar nuestro. | Compara **una pareja** de CSV (Python y C++). Usado para la primera comprobación, sobre `srn45/585mc/completa/s11`. |
| `comparar_todo.py` | `prototypes/python/deteccion_haz/` | Script auxiliar nuestro. | Empareja **todos** los CSV de `csv_py` y `csv_cpp` por nombre y compara cada pareja. Es la comprobación final. |
| `metricas_beam.py` | `prototypes/python/deteccion_haz/` | Script auxiliar nuestro. | Calcula falsos positivos, falsos negativos, detección y error de punta frente a `ground_truth.json`. **Escrito pero no ejecutado** todavía. |
| `renombrar_banco.ps1` | `prototypes/python/deteccion_haz/` | Script PowerShell auxiliar. | Copia los PNG de `pruebas_*` a `banco_asicap` con el nombre que exige `frame_source`. |
| `volcar_python.ps1` | `prototypes/python/deteccion_haz/` | Script PowerShell auxiliar. | Recorre todas las series de `pruebas_*` y llama a `exportar_python.py` para cada una. Genera `csv_py`. |

Se ejecutan así:

```powershell
python comparar_todo.py
.\renombrar_banco.ps1
.\volcar_python.ps1
```

Los scripts de `deteccion_haz` usan el entorno virtual `.venv` activo en PowerShell.

### 3.3 Comandos auxiliares de bash (UCRT64)

Estos comandos se pegaron en la terminal UCRT64, no en PowerShell.

| Comando | Qué hace |
|---|---|
| Bucle de `beam_bank.exe` sobre `banco_asicap` | Recorre todas las carpetas con PNG, asigna `ASI2600MM` a las de `rasa` y `ASI585MC` al resto, y escribe `csv_cpp\<ruta_con_guiones_bajos>.csv`. Muestra `FALLO: <ruta>` si una serie falla. |
| Bucle de creación de `.txt` | Copia la plantilla de su cámara a cada PNG de `banco_asicap` que no tenga `.txt`. |
| `sed -i` sobre `Capture Area Size` | Corrige el tamaño en los `.txt` de `banco_asicap`: 800 × 600 para la 585MC de `srn25` y `srn80` (salvo `completa`), y 6248 × 4176 para la RASA `completa`. |

### 3.4 Comandos PowerShell sueltos

Se usaron para inspeccionar, no para generar resultados:

| Comando | Qué hace |
|---|---|
| `Get-ChildItem ... -Recurse -Directory` | Listar la estructura de carpetas de `pruebas_*`. |
| `Get-Content <ruta>.txt` | Ver el contenido de una plantilla `.txt`. |
| Conteo de PNG y `.txt` por carpeta | Comprobar que cada serie tiene el mismo número de PNG y de `.txt`. |
| Script de tamaños con `PIL` | Leer el tamaño real de los PNG por carpeta (la lectura con `[IO.File]` dio valores incorrectos). |
| Conteo de `visto = 1` por CSV | Comprobar que la comparación no es trivial (que el detector encuentra el haz). |

---

## 4. Estructura de carpetas

```
C:\Users\javio\Desktop\python\deteccion_haz\
├── deteccion_haz.py                 (original; no se toca)
├── pruebas_srn25\                   (bancos originales; 585mc y rasa)
├── pruebas_srn45\                   (bancos originales)
├── pruebas_srn80\                   (bancos originales)
├── banco_asicap\                    (copia renombrada para frame_source; es la que usa C++)
│   └── pruebas_srnNN\{585mc,rasa}\<escenario>\sNNN\
│       ├── 2026-12-13-1200_0-Sint_NNNN.PNG
│       └── 2026-12-13-1200_0-Sint_NNNN.PNG.txt
├── csv_cpp\                         (salida de beam_bank.exe, un CSV por serie)
└── csv_py\                          (salida de exportar_python.py, un CSV por serie)

S:\workspace\prototypes\python\deteccion_haz\
├── deteccion_haz.py, exportar_python.py, comparar_beam.py, comparar_todo.py,
│   metricas_beam.py, renombrar_banco.ps1, volcar_python.ps1
S:\workspace\build-ucrt64\libs\core\beam_bank.exe
```


---

## 5. Problemas encontrados y cómo se resolvieron

| Problema | Causa | Solución |
|---|---|---|
| `No se encontraron ficheros PNG válidos` | `PngSequenceSource` exige el nombre ASICap (`AAAA-MM-DD-HHMM_d-Nombre_NNNN.PNG`). | Copiar a `banco_asicap` con ese nombre. |
| `Ningún fotograma tiene .txt` | `PngSequenceSource` necesita un `.txt` de cámara por serie. Los bancos de `srn25` y `srn80` no lo tenían. | Generar el `.txt` a partir de una plantilla de la misma cámara. No cambia la detección, solo los metadatos que lee el lector. |
| `Dimensiones IHDR incompatibles` | La plantilla de la 585MC decía 3840 × 2160, pero las series de `srn25` y `srn80` son de 800 × 600; la RASA `completa` es de 6248 × 4176. | Corregir `Capture Area Size` con `sed` en las copias. |
| Los PNG de `srn45\585mc` miden 3840 × 2160 | No coincide con la tabla del experimento (800 × 600). | Se ha dejado como está y se anota como discrepancia pendiente de aclarar con el autor del generador. |
| Bloques de PowerShell ejecutados en bash (o al revés) | Los comandos son distintos según el intérprete. | Guardar el bloque de PowerShell en un `.ps1` y ejecutarlo como fichero. |
| `volcar_python.ps1` no generaba nada | El patrón con `-Recurse` sobre `pruebas_*` no devolvía carpetas. | Buscar primero las carpetas `pruebas_*` y después los PNG dentro de cada una. |

---

## 6. Cómo replicar la comparativa punto por punto

Requisitos: MSYS2 con UCRT64, CMake, Ninja y Python 3 con `PIL` y el entorno virtual `.venv`. Los datos están en `C:\Users\javio\Desktop\python\deteccion_haz\`.

### Paso 1. Compilar el detector de C++

En la terminal **UCRT64**, desde la raíz del repositorio:

```bash
cd /s/workspace
cmake -S . -B build-ucrt64 -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-ucrt64 --target beam_bank -j
```

Comprobar que existe `build-ucrt64/libs/core/beam_bank.exe`.

### Paso 2. Crear el banco con nombres ASICap

En **PowerShell**, desde `S:\workspace\prototypes\python\deteccion_haz`:

```powershell
.\renombrar_banco.ps1
```

Crea `C:\Users\javio\Desktop\python\deteccion_haz\banco_asicap\`. Comprobar que hay ficheros:

```powershell
(Get-ChildItem "C:\Users\javio\Desktop\python\deteccion_haz\banco_asicap" -Recurse -File).Count
```

### Paso 3. Generar los `.txt` que falten

En **UCRT64**:

```bash
B=/c/Users/javio/Desktop/python/deteccion_haz/banco_asicap
TPL585="$B/pruebas_srn45/585mc/completa/s11/2026-12-13-1200_0-Sint_0000.PNG.txt"
TPLRASA="$B/pruebas_srn45/rasa/haz_fuerte/s102/2026-12-13-1200_0-Sint_0000.PNG.txt"

find "$B" -iname '*.PNG' | while read -r f; do
    [ -f "$f.txt" ] && continue
    case "$f" in */rasa/*) cp "$TPLRASA" "$f.txt" ;; *) cp "$TPL585" "$f.txt" ;; esac
done
```

### Paso 4. Corregir el tamaño en los `.txt`

En **UCRT64**:

```bash
B=/c/Users/javio/Desktop/python/deteccion_haz/banco_asicap

# 585MC de srn25 y srn80 (salvo completa): 800 x 600
for d in "$B"/pruebas_srn*/585mc/*/s*; do
    case "$d" in */completa/*) continue;; esac
    sed -i 's/^Capture Area Size = .*/Capture Area Size = 800 * 600/' "$d"/*.txt
done

# RASA completa de srn25 y srn80: 6248 x 4176
for d in "$B"/pruebas_srn*/rasa/completa/s111; do
    sed -i 's/^Capture Area Size = .*/Capture Area Size = 6248 * 4176/' "$d"/*.txt
done
```

### Paso 5. Generar los CSV de C++

En **UCRT64**, desde `/s/workspace`:

```bash
B=/c/Users/javio/Desktop/python/deteccion_haz/banco_asicap
OUT=/c/Users/javio/Desktop/python/deteccion_haz/csv_cpp
mkdir -p "$OUT"

find "$B" -iname '*.png' -exec dirname {} \; | sort -u | while read -r d; do
    rel=${d#$B/}
    nombre=$(echo "$rel" | tr '/' '_')
    cam=ASI585MC
    case "$rel" in */rasa/*) cam=ASI2600MM ;; esac
    ./build-ucrt64/libs/core/beam_bank.exe "$d" "$cam" "$OUT/$nombre.csv" || echo "FALLO: $rel"
done
```

Si no aparece ningún `FALLO:`, las 37 series están generadas.

### Paso 6. Generar los CSV de Python

En **PowerShell**, con el `.venv` activo:

```powershell
cd S:\workspace\prototypes\python\deteccion_haz
.\volcar_python.ps1
```

Este script lee los PNG **originales** de `pruebas_*` (no `banco_asicap`) y escribe en `csv_py\`. El contenido del script es:

```powershell
$script = "S:\workspace\prototypes\python\deteccion_haz"
$datos  = "C:\Users\javio\Desktop\python\deteccion_haz"
$out    = "$datos\csv_py"

Set-Location $script
New-Item -ItemType Directory -Force -Path $out | Out-Null

$carpetas = Get-ChildItem $datos -Directory -Filter "pruebas_*" |
    ForEach-Object { Get-ChildItem $_.FullName -Recurse -File -Filter *.png } |
    ForEach-Object { $_.Directory.FullName } |
    Sort-Object -Unique

"Series encontradas: $($carpetas.Count)"

foreach ($d in $carpetas) {
    $rel = $d.Substring($datos.Length + 1)
    $nombre = $rel -replace '[\\/]', '_'
    $cam = if ($rel -match '\\rasa\\') { "RASA" } else { "585MC" }
    Write-Host ">> $rel"
    python "$script\exportar_python.py" $d $cam "$out\$nombre.csv"
}
```

Debe aparecer `Series encontradas: 37` (o el número de series del banco).

### Paso 7. Comparar todas las parejas

En **PowerShell**, desde `prototypes\python\deteccion_haz`:

```powershell
python comparar_todo.py
```

Debe salir `emparejadas: 37` y `discrepancias totales: 0`.

### Paso 8. Comparación exacta (opcional, para afirmar igualdad textual)

`comparar_todo.py` compara con tolerancia de 1e-3 px. Para comprobar que los ficheros son idénticos en texto:

```powershell
$ok = 0; $dif = 0
Get-ChildItem "C:\Users\javio\Desktop\python\deteccion_haz\csv_py\*.csv" | ForEach-Object {
    $p = $_.FullName
    $c = Join-Path "C:\Users\javio\Desktop\python\deteccion_haz\csv_cpp" $_.Name
    if ((Get-Content $p -Raw) -eq (Get-Content $c -Raw)) { $ok++ } else { $dif++; "DIFIERE: $($_.Name)" }
}
"Idénticos: $ok   Diferentes: $dif"
```

Con `Diferentes: 0`, los 37 ficheros son idénticos.

### Paso 9. Comprobar que la comparación no es trivial

Si todas las series dieran `visto = 0`, la comparación sería vacía. Para contar los fotogramas con haz por serie:

```powershell
Get-ChildItem "C:\Users\javio\Desktop\python\deteccion_haz\csv_cpp\*.csv" | ForEach-Object {
    $n = (Import-Csv $_.FullName | Where-Object { $_.visto -eq "1" }).Count
    "{0,4}  {1}" -f $n, $_.Name
}
```

### Paso 10. Métricas frente a la verdad (pendiente)

Para comparar con `ground_truth.json` (falsos positivos y negativos, error de punta), existe `metricas_beam.py`. Todavía no se ha ejecutado:

```powershell
python metricas_beam.py "C:\Users\javio\Desktop\python\deteccion_haz\pruebas_srn45\585mc\completa\s11\ground_truth.json" csv_cpp\pruebas_srn45_585mc_completa_s11.csv
```

---

## 7. Qué demuestra y qué no

**Demuestra**, para los bancos del experimento en `banco_asicap`: que el detector de C++ y el de Python toman la misma decisión «visto / no visto» y dan la misma posición de la punta en todos los fotogramas.

**No demuestra:**

- Que el detector acierte. Eso se mide con `ground_truth.json` (Paso 10), que está pendiente.
- Equivalencia en datos reales. Todos los bancos son sintéticos.
- Equivalencia con patrones Bayer distintos de RGGB, porque los bancos son RGGB.
- Equivalencia de las señales intermedias (exceso de verde, gaussiana, agrupación). Solo se ha comparado la salida final.
- Que PIL (Python) y `dpot` (C++) lean los mismos píxeles de cada PNG. Ambos lados cargan la imagen con lectores distintos y esa igualdad no está comprobada (ver sección 1.1).
- Coincidencia con las Tablas 1 y 2 del experimento, por dos motivos: la resolución de `srn45\585mc` (3840 × 2160) no es la de la tabla (800 × 600), y la numeración de bancos debe revisarse.

---