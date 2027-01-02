/// @file loop_source.hpp
/// Bucle de la serie (`--loop`, simulador.md §6, [Decidido, 26/12/2026]).
///
/// Se coloca ENCIMA de la fuente PNG y DEBAJO de `ReadAheadSource` (cada réplica lleva la suya): `skip_to(i)` se traduce a
/// `i mod N` y la lectura anticipada no se entera de que hay bucle, así que el primer fotograma de cada vuelta se
/// decodifica por adelantado como cualquier otro. El `index` entregado sigue creciendo (posición en la vuelta + vuelta ×
/// longitud) y la hora es la original + duración de la serie × número de vuelta, sin cambiar `basis` ni `quality`, con un
/// aviso en `warnings` en el primer fotograma de cada vuelta.

#pragma once

// C++ INCLUDES
#include <atomic>       // std::atomic
#include <cstdint>      // enteros de tamaño fijo
#include <memory>       // std::unique_ptr, std::shared_ptr

// PROJECT INCLUDES
#include "frame_source/frame_source.hpp"

// NAMESPACES
namespace degoras::simulator
{

/// Lo que comparten con el resto de la cadena (incidencias y señal de montura): la longitud de la vuelta y cuántas
/// vueltas se han empezado.
struct LapInfo
{
    std::atomic<std::uint64_t> length{0};   // número de fotogramas de una vuelta; 0 = aún desconocida
    std::atomic<std::uint64_t> laps{0};     // vuelta en curso (la que lleva el último fotograma entregado)
};

/// SUPUESTOS:
///  - La duración de la serie es (número de fotogramas × periodo): así el primer fotograma de una vuelta sigue al último
///    de la anterior en un periodo. Sin periodo en la serie, la hora no se desplaza (y se avisa).
///  - La fuente interior solo salta hacia delante (contrato de `SkippableFrameSource`): para volver al principio de la
///    serie hay que cerrarla y abrirla de nuevo. Eso lo hace cada réplica, por su cuenta, al cruzar de vuelta: es solo
///    escanear la carpeta y validar las cabeceras (sin decodificar nada) y queda oculto por la lectura anticipada. La
///    cadena de arriba (`ReadAheadSource`, `IncidentSource`, `PacedSource`) no se cierra ni se reabre.
///  - Con `length` conocida (parámetro del constructor) se puede saltar a cualquier vuelta sin haber leído la primera;
///    sin ella, se aprende al llegar al final de la primera y solo hay una réplica que lea en orden.
class LoopSource final : public frame_source::FrameSource, public frame_source::SkippableFrameSource
{
public:
    /// `length`: fotogramas de una vuelta si ya se conocen (0 = se aprende al terminar la primera). `count_laps`: si esta
    /// fuente anota en `lap_info->laps` la vuelta en curso; con lectura anticipada por encima, lo hace quien entrega
    /// (`IncidentSource`), porque las réplicas van por delante de lo entregado.
    LoopSource(std::unique_ptr<frame_source::FrameSource> inner, std::shared_ptr<LapInfo> lap_info,
               std::uint64_t length = 0, bool count_laps = true);

    frame_source::OpenResult open() noexcept override;
    void close() noexcept override;
    std::shared_ptr<const frame_source::SeriesInfo> series_info() const noexcept override;
    frame_source::ReadResult read(std::chrono::milliseconds timeout) noexcept override;
    void request_stop() noexcept override;
    bool is_live() const noexcept override;
    frame_source::SourceStats stats() const noexcept override;
    frame_source::SkippableFrameSource* skipper() noexcept override;

    /// Solo hacia delante en el índice entregado; si cruza de vuelta (longitud conocida) reabre la fuente interior.
    bool skip_to(std::uint64_t index) noexcept override;

private:
    frame_source::ReadResult read_impl(std::chrono::milliseconds timeout);
    /// Vuelve la fuente interior al principio y pasa a la vuelta `lap`. false (con el motivo) si no se puede reabrir.
    bool rewind_to_lap(std::uint64_t lap, std::string& error);
    frame_source::ReadResult shifted(frame_source::ReadResult r) const;

    std::unique_ptr<frame_source::FrameSource> inner_;
    std::shared_ptr<LapInfo> info_;
    bool opened_ = false;
    std::atomic<bool> stop_{false};
    std::uint64_t length_cfg_ = 0;
    bool count_laps_ = true;
    std::uint64_t lap_ = 0;                  // vuelta en curso (0 = la primera)
    std::uint64_t next_in_lap_ = 0;          // siguiente índice de la fuente interior dentro de la vuelta
    bool warned_no_period_ = false;
    std::shared_ptr<const frame_source::SeriesInfo> series_;
};

}   // namespace degoras::simulator
