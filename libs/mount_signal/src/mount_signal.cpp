// Fábricas públicas y adaptadores finos MountSignal / LaserFiring sobre el núcleo común.

// C++ INCLUDES
#include <chrono>

// PROJECT INCLUDES
#include "degoras/mount_signal/mount_signal.hpp"
#include "signal_core.hpp"

// NAMESPACES
namespace degoras::mount_signal
{

namespace
{

using detail::SignalCore;

class SystemClock final : public Clock
{
public:
    std::chrono::steady_clock::time_point now() const noexcept override { return std::chrono::steady_clock::now(); }
};

std::shared_ptr<Clock> clock_or_default(std::shared_ptr<Clock> clock) noexcept
{
    return clock ? std::move(clock) : make_system_clock();
}

class MountAdapter final : public MountSignal
{
public:
    explicit MountAdapter(std::shared_ptr<SignalCore> core) : core_(std::move(core)) {}

    MountReading read(const frame_source::FrameTime& time, std::uint64_t index) noexcept override
    {
        const detail::RawReading r = core_->read(time, index);
        if (!r.configured)
            return {tracking::MountSignalStatus::NotConfigured, false};
        return {r.active ? tracking::MountSignalStatus::Active : tracking::MountSignalStatus::Inactive, r.link_lost};
    }
    void reset() noexcept override { core_->reset(); }
    SignalStats stats() const noexcept override { return core_->stats(); }
    std::vector<std::string> warnings() const noexcept override { return core_->warnings(); }

private:
    std::shared_ptr<SignalCore> core_;
};

class LaserAdapter final : public LaserFiring
{
public:
    explicit LaserAdapter(std::shared_ptr<SignalCore> core) : core_(std::move(core)) {}

    // Solo informa. Un corte del enlace ya llega como active == false: «no disparando», sin indicador (§4).
    tracking::LaserFiringStatus read(const frame_source::FrameTime& time, std::uint64_t index) noexcept override
    {
        const detail::RawReading r = core_->read(time, index);
        if (!r.configured)
            return tracking::LaserFiringStatus::NotConfigured;
        return r.active ? tracking::LaserFiringStatus::Active : tracking::LaserFiringStatus::Inactive;
    }
    void reset() noexcept override { core_->reset(); }
    SignalStats stats() const noexcept override { return core_->stats(); }
    std::vector<std::string> warnings() const noexcept override { return core_->warnings(); }

private:
    std::shared_ptr<SignalCore> core_;
};

std::unique_ptr<MountSignal> mount_of(std::shared_ptr<SignalCore> core) noexcept
{
    try
    {
        if (!core)
            core = detail::make_unconfigured_core({"sin memoria al crear la señal"});
        return std::make_unique<MountAdapter>(std::move(core));
    }
    catch (...)
    {
        return nullptr;   // solo sin memoria: no hay forma de devolver un objeto sin asignarlo
    }
}

std::unique_ptr<LaserFiring> laser_of(std::shared_ptr<SignalCore> core) noexcept
{
    try
    {
        if (!core)
            core = detail::make_unconfigured_core({"sin memoria al crear la señal"});
        return std::make_unique<LaserAdapter>(std::move(core));
    }
    catch (...)
    {
        return nullptr;
    }
}

}   // namespace

std::shared_ptr<Clock> make_system_clock() noexcept
{
    try
    {
        return std::make_shared<SystemClock>();
    }
    catch (...)
    {
        return nullptr;
    }
}

std::unique_ptr<MountSignal> make_unconfigured_mount() noexcept { return mount_of(detail::make_unconfigured_core()); }

ManualMount make_manual_mount() noexcept
{
    std::shared_ptr<ManualControl> control;
    auto core = detail::make_manual_core(control);
    return {mount_of(std::move(core)), control};
}

std::unique_ptr<MountSignal> make_scripted_mount(std::filesystem::path events, std::shared_ptr<Clock>) noexcept
{
    return mount_of(detail::make_script_core(SignalId::Mount, events));
}

std::unique_ptr<MountSignal> make_scripted_mount_from_text(std::string_view events, std::shared_ptr<Clock>) noexcept
{
    return mount_of(detail::make_script_core_from_text(SignalId::Mount, events));
}

MessageMount make_message_mount(SignalParams params, std::shared_ptr<Clock> clock) noexcept
{
    std::shared_ptr<MessageSink> sink;
    auto core = detail::make_message_core(SignalId::Mount, params, clock_or_default(std::move(clock)), sink);
    return {mount_of(std::move(core)), sink};
}

std::unique_ptr<LaserFiring> make_unconfigured_laser() noexcept { return laser_of(detail::make_unconfigured_core()); }

ManualLaser make_manual_laser() noexcept
{
    std::shared_ptr<ManualControl> control;
    auto core = detail::make_manual_core(control);
    return {laser_of(std::move(core)), control};
}

std::unique_ptr<LaserFiring> make_scripted_laser(std::filesystem::path events, std::shared_ptr<Clock>) noexcept
{
    return laser_of(detail::make_script_core(SignalId::LaserFiring, events));
}

MessageLaser make_message_laser(SignalParams params, std::shared_ptr<Clock> clock) noexcept
{
    std::shared_ptr<MessageSink> sink;
    auto core = detail::make_message_core(SignalId::LaserFiring, params, clock_or_default(std::move(clock)), sink);
    return {laser_of(std::move(core)), sink};
}

}   // namespace degoras::mount_signal
