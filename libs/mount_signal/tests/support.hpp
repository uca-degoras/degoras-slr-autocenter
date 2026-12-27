// Utilidades de los tests de mount_signal: reloj controlado, mensajes y horas de fotograma sintéticos.

#pragma once

// C++ INCLUDES
#include <chrono>
#include <cstdint>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/mount_signal/mount_signal.hpp"

namespace ms_test
{

using namespace degoras::mount_signal;
namespace tr = degoras::tracking;
using std::chrono::milliseconds;
using SysTime = std::chrono::system_clock::time_point;

/// 2026-10-28T19:18:00Z
inline SysTime t0() { return SysTime(std::chrono::duration_cast<SysTime::duration>(std::chrono::seconds(1793215080))); }
inline SysTime at(long long ms) { return t0() + std::chrono::duration_cast<SysTime::duration>(milliseconds(ms)); }

/// Reloj controlado: el tiempo solo avanza con advance(). La hora UTC «de pared» arranca en t0() y avanza igual.
class ManualClock final : public Clock
{
public:
    std::chrono::steady_clock::time_point now() const noexcept override { return steady_; }
    SysTime utc_now() const noexcept override { return t0() + std::chrono::duration_cast<SysTime::duration>(elapsed_); }
    void advance(milliseconds d) { steady_ += d; elapsed_ += d; }

private:
    std::chrono::steady_clock::time_point steady_{std::chrono::steady_clock::time_point(std::chrono::seconds(1000))};
    milliseconds elapsed_{0};
};

inline SignalMessage msg(SignalId id, bool active, long long utc_ms, std::uint64_t seq)
{
    return SignalMessage{id, active, at(utc_ms), seq};
}

/// Hora de fotograma: instante `utc_ms` (desde t0), semiancho `u_ms`.
inline frame_source::FrameTime frame(long long utc_ms, long long u_ms = 0,
                                     frame_source::TimeQuality q = frame_source::TimeQuality::Measured)
{
    frame_source::FrameTime t;
    t.utc = at(utc_ms);
    t.uncertainty = std::chrono::duration_cast<frame_source::Nanos>(milliseconds(u_ms));
    t.quality = q;
    return t;
}

inline frame_source::FrameTime no_time() { return frame_source::FrameTime{}; }

inline bool is_active(const MountReading& r) { return r.status == tr::MountSignalStatus::Active; }

}   // namespace ms_test
