# result
Estructura de salida del resultado de cada fotograma y su serialización a JSON (nlohmann-json). Sin dependencia de Qt.

## Contenido
- `degoras/result/tracking_types.hpp`: tipos de estado del seguimiento (`estados.md` §11, espacio `degoras::tracking`; `arquitectura.md` D7). La `TrackingMachine` y sus `Params` van en `libs/core`.
- `degoras/result/frame_result.hpp`: `FrameResult` y sus bloques (`contrato_salida.md` §2, espacio `degoras::result`).
- `degoras/result/serialize.hpp`: `to_json(const FrameResult&, int indent = -1) noexcept` (`contrato_salida.md` §3): `null` explícito, enumerados como texto (incluidos `CalibrationState::InvalidOptions` y `DazReason::InvalidInput`, `contrato_salida.md` §2), NaN e infinito a `null` con aviso en `warnings`.
- `degoras/result/far_from_center.hpp`: `far_from_center` y `mark_far_from_center`, el aviso «lejos del centro» (`calibracion.md` §8.4) como función pura del desvío y de un umbral.

nlohmann-json es dependencia privada: no aparece en las cabeceras públicas.
