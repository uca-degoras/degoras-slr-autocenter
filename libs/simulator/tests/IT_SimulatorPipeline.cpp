// El simulador dentro de core::Pipeline y core::Session (simulador.md §7): los fotogramas negros y los corruptos no
// cierran la sesión, la señal de montura llega al resultado y --loop no acaba la serie. Con las series sintéticas
// pequeñas de tests/data y la calibración vacía (solo píxeles; calibracion.md: «vacía = Missing»).

// C++ INCLUDES
#include <algorithm>

// PROJECT INCLUDES
#include "degoras/core/detector.hpp"
#include "degoras/core/pipeline.hpp"
#include "degoras/core/result_sink.hpp"
#include "degoras/core/session.hpp"
#include "degoras/simulator/simulator.hpp"
#include "support.hpp"

using namespace st;
using namespace degoras;
using namespace degoras::simulator;

namespace
{

/// Detector de prueba: «encuentra» el objeto salvo en un fotograma completamente a cero (lo que ve un detector real
/// con una imagen negra). No mira nada más: solo se prueba la cadena.
class BlackAwareDetector final : public core::TargetDetector
{
public:
    core::DetectionOutcome detect(const fs::Frame& frame, const core::ModeContext&) override
    {
        core::DetectionOutcome o;
        const bool all_zero = std::all_of(frame.image.px.begin(), frame.image.px.end(), [](std::uint16_t p) { return p == 0; });
        if (!all_zero)
        {
            o.found = true;
            o.x_px = frame.image.width / 2.0 + 3.0;
            o.y_px = frame.image.height / 2.0 + 2.0;
        }
        return o;
    }
};

Scenario scenario()
{
    Scenario s;
    s.series = "tests/data/sinteticas/585mc_muestra";
    s.camera_id = "ASI585MC";
    s.frame_period = milliseconds(240);
    s.segments = {ScenarioSegment{"otra", "tests/data/sinteticas/rasa_muestra"}};
    Incident black;
    black.kind = IncidentKind::Black;
    black.at = 1;
    Incident corrupt;
    corrupt.kind = IncidentKind::Corrupt;
    corrupt.at = 2;
    s.incidents = {black, corrupt};
    s.mount = {ScenarioMountEvent{3, "active"}};
    return s;
}

core::PipelineConfig config_of(SimulatorSetup& setup)
{
    core::PipelineConfig cfg;
    cfg.source = std::move(setup.source);
    cfg.mount = std::move(setup.mount);
    cfg.detector = std::make_unique<BlackAwareDetector>();
    return cfg;
}

void test_pipeline_step()
{
    SimulatorOptions o;
    o.mode = fs::PaceMode::Fast;
    SimulatorSetup setup = make_simulator(scenario(), o);
    CHECK(setup.source && setup.mount);
    core::Pipeline p(config_of(setup));
    CHECK(p.open().ok);
    std::vector<result::FrameResult> r;
    for (int i = 0; i < 5; ++i) r.push_back(p.step());
    for (int i = 0; i < 5; ++i)
        CHECK(r[i].session_state == tracking::SessionState::Running);
    CHECK(r[0].input_status == tracking::InputStatus::Ok && r[0].frame_index == 0);
    CHECK(r[1].input_status == tracking::InputStatus::Ok);       // negro: llega imagen, el detector no ve nada
    CHECK(r[2].input_status == tracking::InputStatus::NoImage);  // corrupto: sin imagen
    CHECK(r[3].input_status == tracking::InputStatus::Ok);
    CHECK(r[0].mount_signal == tracking::MountSignalStatus::NotConfigured || r[0].mount_signal == tracking::MountSignalStatus::Inactive);
    CHECK(r[3].mount_signal == tracking::MountSignalStatus::Active);
    CHECK(r[4].mount_signal == tracking::MountSignalStatus::Active);
    const result::FrameResult end = p.step();
    CHECK(end.session_state == tracking::SessionState::Finished);
    const IncidentStats st = setup.control->stats().incidents;
    CHECK(st.black == 1 && st.corrupt == 1);
}

void test_session_with_loop_and_stop()
{
    SimulatorOptions o;
    o.mode = fs::PaceMode::Fast;
    o.loop = true;
    SimulatorSetup setup = make_simulator(scenario(), o);
    CHECK(setup.source);
    const std::shared_ptr<SimulatorControl> control = setup.control;
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(config_of(setup), sink);
    CHECK(session.start());
    CHECK(wait_until([&] { return sink->size() >= 30; }, milliseconds(20000)));
    session.request_stop();
    CHECK(session.wait_finished(milliseconds(20000)));
    session.join();
    const auto out = sink->snapshot();
    CHECK(out.size() >= 30);
    std::size_t no_image = 0;
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const result::FrameResult& r = out[i]->result;
        if (i + 1 < out.size()) CHECK(r.session_state == tracking::SessionState::Running);
        if (r.input_status == tracking::InputStatus::NoImage) { ++no_image; CHECK(r.frame_index % 5 == 2); }
    }
    CHECK(no_image >= 5);                         // un corrupto por vuelta (posición 2 de cada 5)
    CHECK(control->stats().laps >= 5);
    CHECK(out.back()->result.session_state == tracking::SessionState::Finished);
}

void test_session_fast_without_loop_finishes()
{
    SimulatorOptions o;
    o.mode = fs::PaceMode::Fast;
    o.read_ahead.workers = 3;
    SimulatorSetup setup = make_simulator(scenario(), o);
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(config_of(setup), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(20000)));
    session.join();
    CHECK(sink->size() == 6);   // 5 fotogramas y el cierre de la serie
}

}   // namespace

int main()
{
    test_pipeline_step();
    test_session_with_loop_and_stop();
    test_session_fast_without_loop_finishes();
    std::printf("IT_SimulatorPipeline: OK\n");
    return 0;
}
