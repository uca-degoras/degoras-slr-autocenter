Cómo se organiza la solución (desacoplada de la #23)

Como el lector del .txt (Plan 10 / Issue #23) aún no está fusionado en main, aislamos el parseo del .txt en su propia cabecera/unidad (txt_parser.hpp / txt_parser.cpp) con exactamente los tipos y reglas de fuente_fotogramas.md §3.1.
Cuando Javi suba su PR, solo habrá que conectar o sustituir esa unidad sin tocar PngSequenceSource ni MemoryFrameSource

libs/frame_source/
├── CMakeLists.txt
├── include/frame_source/
│   ├── types.hpp                   # Enums, FrameTime, SeriesInfo, AcquisitionSettings, Frame, ReadResult, OpenResult, SourceStats, to_raw/to_scaled
│   ├── frame_source.hpp            # Interfaces FrameSource y SkippableFrameSource
│   ├── txt_parser.hpp              # Parser de <nombre>.PNG.txt y series_txt (§3.1)
│   ├── png_sequence_source.hpp     # PngSequenceSource + PngSequenceConfig
│   └── memory_frame_source.hpp     # MemoryFrameSource (para tests)
├── src/
│   ├── types.cpp                   # Frame::view() sin copia sobre dpot::common::Frame
│   ├── txt_parser.cpp              # Implementación del parser .txt + tabla cámara + comprobaciones
│   ├── png_sequence_source.cpp     # Orden NNNN, huecos/duplicados, IHDR 33B, herencia .txt, prioridad hora, skip_to
│   └── memory_frame_source.cpp     # Implementación en memoria
└── tests/
    └── ut_frame_source.cpp         # Suite completa (orden, huecos, IHDR, herencia, horas, skip_to, sin copia, noexcept)


1. Cabeceras públicas (libs/frame_source/include/frame_source/)

Sobre types.hpp:
Implementa los tipos exactos de §2, §3 y §4 de fuente_fotogramas.md, las funciones auxiliares de escala to_raw/to_scaled y el método Frame::view() sin copia sobre dpot::common::Frame.

Sobre frame_source.hpp:
Define las interfaces FrameSource y SkippableFrameSource con todas sus operaciones noexcept.

Sobre txt_parser.hpp:
Interfaz desacoplada para leer los .txt de ASICap (por fotograma o series_txt) y resolver la identificación de cámara y las comprobaciones cruzadas según §3 y §3.1.



2. Implementación (libs/frame_source/src/)

Sobre types.cpp (vista cv::Mat sin copia y rotación Bayer):
El punto crítico de la vista sin copia: cv::Mat recibe const_cast<std::uint16_t*>(image.px.data()) con paso static_cast<std::size_t>(image.width) * sizeof(std::uint16_t), por lo que view().data == reinterpret_cast<uchar*>(image.px.data()).

Sobre txt_parser.cpp:
Implementa todas las reglas de §3.1 (CRLF/LF, recorte de espacios, unidades us/ms/s, temperatura C, ancho * alto, ISO 8601, claves repetidas con aviso, claves desconocidas ignoradas, tabla modelo $\rightarrow$ camera_id, y comprobación cruzada de tamaño/recorte).

Sobre png_sequence_source.cpp:
Cumple todos los requisitos de §2.3, §5, §6.1 y §7 de fuente_fotogramas.md:   
Orden por NNNN e índice relativo al primero (NNNN - first_nnnn), huecos como Corrupt, duplicados avisados (se conserva el primero y se añade warning en OpenResult::warnings).
Validación previa de la cabecera PNG (IHDR) leyendo exactamente los primeros 33 bytes (firma PNG de 8 bytes + longitud/tipo IHDR de 8 bytes + width, height, bit_depth, color_type + CRC) antes de llamar a dpot::io::loadFrame. Comprueba que color_type == 0 (escala de grises, 1 canal), bit_depth == 8 || 16 y dimensiones iguales a SeriesInfo.
Ajustes por fotograma y herencia si falta el .txt (usa los del fotograma anterior leído; si falta en el primero, los del primer .txt disponible en la serie).
Hora por prioridad (SeriesStartEnd si viene de series_txt de AVI $\rightarrow$ FramesCsv CSV - 0.65s ± 0.45s $\rightarrow$ SessionFolder S + 0.5s + i*periodo ± 0.5s $\rightarrow$ FileName con décima de minuto t0 + 3s + i*periodo ± 3s $\rightarrow$ Unknown), con quality, basis, uncertainty y since_series_start.
skip_to sin decodificar y ningún caso lanza (noexcept + try/catch).

Sobre memory_frame_source.cpp:
Implementación en memoria para pruebas unitarias y de integración (enable_skipper configurable para probar ambos caminos de PacedSource: con skip_to y decodificando intermedios).

