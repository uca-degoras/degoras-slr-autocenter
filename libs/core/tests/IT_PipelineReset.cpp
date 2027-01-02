// Reinicio de los detectores (arquitectura.md §5.2): en cada apertura correcta y al atender un reinicio pedido, antes
// de detectar en ese paso y siempre en el hilo que da los pasos.

// C++ INCLUDES
#include <cstdio>
#include <string>
#include <thread>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

/// Orden de las llamadas a los dos detectores («R» reset, «D» detect; minúsculas, el haz) y si todas fueron en un hilo.
struct CallLog
{
    std::string calls;
    std::thread::id thread;
    bool one_thread = true;

    void add(char c) noexcept
    {
        if (calls.empty()) thread = std::this_thread::get_id();
        else if (thread != std::this_thread::get_id()) one_thread = false;
        calls += c;
    }
};

class LoggingDetector final : public core::TargetDetector
{
public:
    explicit LoggingDetector(CallLog& log) : log_(log) {}
    void reset() noexcept override { log_.add('R'); }
    core::DetectionOutcome detect(const fs::Frame&, const core::ModeContext&) override { log_.add('D'); return {}; }

private:
    CallLog& log_;
};

class LoggingBeamDetector final : public core::BeamDetector
{
public:
    explicit LoggingBeamDetector(CallLog& log) : log_(log) {}
    void reset() noexcept override { log_.add('r'); }
    std::optional<core::BeamDetection> detect(const fs::Frame&, const core::ModeContext&) override
    {
        log_.add('d');
        return std::nullopt;
    }

private:
    CallLog& log_;
};

/// Detector sin memoria: no implementa `reset` y debe seguir valiendo.
class PlainDetector final : public core::TargetDetector
{
public:
    core::DetectionOutcome detect(const fs::Frame&, const core::ModeContext&) override { return {}; }
};

Bench logging_bench(CallLog& log, std::uint64_t frames)
{
    Bench b(series_585());
    for (std::uint64_t k = 0; k < frames; ++k) b.source->ok(k);
    b.config.detector = std::make_unique<LoggingDetector>(log);
    b.detector = nullptr;
    b.config.beam_detector = std::make_unique<LoggingBeamDetector>(log);
    return b;
}

void test_open()
{
    CallLog log;
    Bench b = logging_bench(log, 3);
    core::Pipeline& p = b.start();
    CHECK(log.calls.empty());
    CHECK(p.open().ok && log.calls == "Rr");       // también en la primera apertura
    (void)p.step();
    (void)p.step();
    CHECK(log.calls == "RrDdDd");                  // un reinicio por apertura, no uno por paso
    CHECK(p.open().ok && log.calls == "RrDdDdRr");
    const result::FrameResult r = p.step();        // el NewSeries de la máquina no los reinicia otra vez
    CHECK(r.transition && r.transition->reset == tracking::ResetReason::NewSeries && log.calls == "RrDdDdRrDd");
    CHECK(p.open().ok && p.open().ok);             // dos aperturas seguidas, sin pasos en medio
    CHECK(log.calls == "RrDdDdRrDdRrRr");

    CallLog lazy;                                  // apertura perezosa en el primer step()
    Bench c = logging_bench(lazy, 1);
    (void)c.start().step();
    CHECK(lazy.calls == "RrDd");

    CallLog refused;                               // una apertura que falla no abre ninguna serie
    Bench d = logging_bench(refused, 1);
    d.source->refuse_open_ = true;
    core::Pipeline& q = d.start();
    CHECK(!q.open().ok);
    (void)q.step();
    CHECK(refused.calls.empty());
}

void test_requested_reset()
{
    using tracking::ResetReason;
    for (const ResetReason reason : {ResetReason::Operator, ResetReason::ModeChange, ResetReason::GeometryChange})
    {
        CallLog log;
        Bench b = logging_bench(log, 4);
        core::Pipeline& p = b.start();
        (void)p.step();
        p.request_reset(reason);
        p.request_reset(reason);                   // dos peticiones antes del paso son un solo reinicio
        CHECK(log.calls == "RrDd");                // pedirlo no toca los detectores: se atiende en el paso
        const result::FrameResult r = p.step();
        CHECK(log.calls == "RrDdRrDd");
        CHECK(r.transition && r.transition->reset == reason && r.counters.resets == 1);
        (void)p.step();
        CHECK(log.calls == "RrDdRrDdDd");
        p.request_reset(reason);                   // una apertura posterior ya los reinicia: no se repite en el paso
        CHECK(p.open().ok);
        (void)p.step();
        CHECK(log.calls == "RrDdRrDdDdRrDd");
    }
}

/// El reinicio se atiende en su paso aunque no haya fotograma: el siguiente ya no trae memoria vieja.
void test_reset_without_frame()
{
    CallLog log;
    Bench b = logging_bench(log, 1);
    b.source->corrupt(1).ok(2);
    core::Pipeline& p = b.start();
    (void)p.step();
    p.request_reset(tracking::ResetReason::Operator);
    CHECK(p.step().input_status == tracking::InputStatus::NoImage && log.calls == "RrDdRr");
    (void)p.step();
    CHECK(log.calls == "RrDdRrDd");
}

void test_scripted_and_default()
{
    Bench b(series_585());
    b.source->ok(0).ok(1);
    auto beam = std::make_unique<core::ScriptedBeamDetector>();
    core::ScriptedBeamDetector* raw = beam.get();
    b.config.beam_detector = std::move(beam);
    core::Pipeline& p = b.start();
    (void)p.step();
    p.request_reset(tracking::ResetReason::Operator);
    (void)p.step();
    CHECK(b.detector->resets() == 2 && raw->resets() == 2);

    Bench c(series_585());                         // `reset` vacío por defecto y sin detector de haz
    c.source->ok(0).ok(1);
    c.config.detector = std::make_unique<PlainDetector>();
    core::Pipeline& q = c.start();
    (void)q.step();
    q.request_reset(tracking::ResetReason::Operator);
    CHECK(q.step().counters.resets == 1);
}

/// Pedido a la sesión desde otro hilo, el reinicio se ejecuta en el hilo de procesado, antes de detectar.
void test_session_thread()
{
    CallLog log;
    Bench b = logging_bench(log, 2);
    core::Session session(std::move(b.config), nullptr);
    session.request_reset(tracking::ResetReason::Operator);   // antes de start(): se atiende en el primer paso
    CHECK(log.calls.empty());
    CHECK(session.start());
    CHECK(session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(log.calls == "RrRrDdDd");
    CHECK(log.one_thread && log.thread != std::this_thread::get_id());
}

}   // namespace

int main()
{
    test_open();
    test_requested_reset();
    test_reset_without_frame();
    test_scripted_and_default();
    test_session_thread();
    std::puts("IT_PipelineReset: OK");
    return 0;
}
