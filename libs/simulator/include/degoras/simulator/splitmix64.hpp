/// @file splitmix64.hpp
/// Generador de números pseudoaleatorios propio (simulador.md §5, [Propuesta]).
///
/// Por qué no `<random>`: las distribuciones de la biblioteca estándar (`std::uniform_*_distribution`) no están
/// especificadas y dan resultados distintos en MSVC, libstdc++ y libc++, y el proyecto compila con ucrt64, clang64 y
/// Linux. SplitMix64 (Steele, Lea y Flood, 2014) está definido por tres líneas de aritmética sin signo de 64 bits, y la
/// conversión a número en [0, 1) se escribe a mano: la misma semilla da la misma secuencia en cualquier toolchain.

#pragma once

// C++ INCLUDES
#include <cstdint>   // std::uint64_t

// NAMESPACES
namespace degoras::simulator
{

class SplitMix64
{
public:
    explicit SplitMix64(std::uint64_t seed = 0) noexcept : state_(seed) {}

    /// Siguiente número de 64 bits.
    std::uint64_t next() noexcept
    {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /// Número en [0, 1): los 53 bits altos entre 2^53 (exacto en un double).
    double next_unit() noexcept { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }

private:
    std::uint64_t state_;
};

}   // namespace degoras::simulator
