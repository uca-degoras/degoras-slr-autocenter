/// @file scripted_detector.hpp
/// Detectores de prueba (objetivo y haz): devuelven lo que se les diga, por índice de fotograma. Sirven para probar el
/// pipeline sin imágenes ni detectores reales (issues 19 y 20). No leen los píxeles.

#pragma once

// C++ INCLUDES
#include <map>          // std::map
#include <stdexcept>    // std::runtime_error

// PROJECT INCLUDES
#include "degoras/core/detector.hpp"

// NAMESPACES
namespace degoras::core
{

class ScriptedDetector final : public TargetDetector
{
public:
    /// Qué devolver con el fotograma `index`. Sin entrada, «sin candidata».
    void set(std::uint64_t index, DetectionOutcome outcome) { outcomes_[index] = std::move(outcome); }

    /// Con el fotograma `index` el detector lanza una excepción (para probar la barrera del pipeline).
    void set_throw(std::uint64_t index) { throw_at_[index] = true; }

    /// Atajo: candidata en (x, y).
    void set_at(std::uint64_t index, double x, double y)
    {
        DetectionOutcome o;
        o.found = true;
        o.x_px = x;
        o.y_px = y;
        set(index, std::move(o));
    }

    std::size_t calls() const { return calls_; }
    std::size_t resets() const { return resets_; }

    /// Solo cuenta: el guion es configuración, no memoria de la serie.
    void reset() noexcept override { ++resets_; }

    DetectionOutcome detect(const frame_source::Frame& frame, const ModeContext&) override
    {
        ++calls_;
        if (throw_at_.count(frame.index)) throw std::runtime_error("detector de prueba: fallo forzado");
        const auto it = outcomes_.find(frame.index);
        return it == outcomes_.end() ? DetectionOutcome{} : it->second;
    }

private:
    std::map<std::uint64_t, DetectionOutcome> outcomes_;
    std::map<std::uint64_t, bool> throw_at_;
    std::size_t calls_ = 0;
    std::size_t resets_ = 0;
};

/// Haz guionizado, con las mismas reglas que `ScriptedDetector`.
class ScriptedBeamDetector final : public BeamDetector
{
public:
    /// Punta que se ve en el fotograma `index`. Sin entrada, el haz no se ve.
    void set_at(std::uint64_t index, double tip_x, double tip_y) { tips_[index] = BeamDetection{tip_x, tip_y}; }

    /// Con el fotograma `index` el detector lanza una excepción.
    void set_throw(std::uint64_t index) { throw_at_[index] = true; }

    std::size_t calls() const { return calls_; }
    std::size_t resets() const { return resets_; }

    void reset() noexcept override { ++resets_; }

    std::optional<BeamDetection> detect(const frame_source::Frame& frame, const ModeContext&) override
    {
        ++calls_;
        if (throw_at_.count(frame.index)) throw std::runtime_error("haz de prueba: fallo forzado");
        const auto it = tips_.find(frame.index);
        return it == tips_.end() ? std::nullopt : std::optional<BeamDetection>(it->second);
    }

private:
    std::map<std::uint64_t, BeamDetection> tips_;
    std::map<std::uint64_t, bool> throw_at_;
    std::size_t calls_ = 0;
    std::size_t resets_ = 0;
};

}   // namespace degoras::core
