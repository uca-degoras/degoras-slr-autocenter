// Sesión con MemoryFrameSource y detector de prueba: entrega todos los resultados en orden y termina sola al fin de la
// serie; los controles desde otro hilo se aplican entre fotogramas.

// C++ INCLUDES
#include <cstdio>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

void test_delivers_everything_in_order()
{
    constexpr std::uint64_t kFrames = 200;
    MemConfig m = memory_config(kFrames, series_585());
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(!session.started() && session.state() == tracking::SessionState::Running);
    CHECK(session.start());
    CHECK(!session.start());   // una sola vez
    CHECK(session.wait_finished(milliseconds(10000)));   // termina sola al fin de la serie
    session.join();
    CHECK(session.finished() && session.state() == tracking::SessionState::Finished && session.failure().empty());

    const auto out = sink->snapshot();
    CHECK(out.size() == kFrames + 1);   // un resultado por fotograma y el de fin de serie
    ResultChecker check;
    for (std::uint64_t k = 0; k < kFrames; ++k)
    {
        const core::FrameOutput& o = *out[static_cast<std::size_t>(k)];
        check.check(o.result);
        CHECK(o.result.frame_index == k && o.result.session_state == tracking::SessionState::Running);
        CHECK(o.frame && o.frame->index == k);   // el fotograma que originó el resultado
        CHECK(o.result.track_state == (k < 2 ? tracking::TrackState::Searching : tracking::TrackState::Tracking));
    }
    const core::FrameOutput& end = *out.back();
    CHECK(end.result.session_state == tracking::SessionState::Finished && end.result.input_status == tracking::InputStatus::Finished);
    CHECK(!end.frame && end.result.track_state == tracking::TrackState::Tracking);
    CHECK(session.stats().frames == kFrames + 1);
    CHECK(!session.start());   // ya terminada: no se relanza
}

/// request_reset y set_bind_options desde otro hilo se aplican entre fotogramas, una sola vez.
void test_controls_from_another_thread()
{
    constexpr std::uint64_t kFrames = 400;
    MemConfig m = memory_config(kFrames, series_585());
    m.detector->gate_at = 30;
    m.detector->gate_open = false;
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start());
    CHECK(wait_until([&] { return sink->size() == 30; }, milliseconds(5000)));   // el 31.º espera en la compuerta
    const auto ref = reference_of(series_585());
    calibration::BindOptions opt;
    opt.manual_reference = std::make_pair(ref.first + 4.0, ref.second);
    session.set_bind_options(opt);
    session.request_reset(tracking::ResetReason::Operator);
    m.detector->gate_open = true;
    CHECK(session.wait_finished(milliseconds(20000)));
    session.join();

    int resets = 0, manual = 0;
    std::size_t first_manual = 0, reset_at = 0;
    const auto out = sink->snapshot();
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const auto& r = out[i]->result;
        if (r.transition && r.transition->reset == tracking::ResetReason::Operator) { ++resets; reset_at = i; }
        if (r.reference.name == "manual") { if (manual++ == 0) first_manual = i; }
    }
    CHECK(resets == 1 && manual > 0);
    CHECK(out.back()->result.counters.resets == 1);
    // Desde el primer resultado con la referencia nueva, todos la llevan; y antes del reinicio no hubo ninguna pérdida de orden.
    for (std::size_t i = first_manual; i + 1 < out.size(); ++i) CHECK(out[i]->result.reference.name == "manual");
    CHECK(reset_at == 31 && first_manual == 31);   // se aplican en el paso siguiente a la compuerta
    for (std::size_t i = 1; i < out.size(); ++i)
        if (out[i]->frame) CHECK(out[i]->result.frame_index == out[i]->frame->index);
}

}   // namespace

int main()
{
    test_delivers_everything_in_order();
    test_controls_from_another_thread();
    std::puts("IT_SessionFlow: OK");
    return 0;
}
