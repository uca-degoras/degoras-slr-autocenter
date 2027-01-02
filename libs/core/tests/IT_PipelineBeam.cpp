// Haz con un BeamDetector aparte (arquitectura.md §5.2): en los modos estrellas y satélite su resultado va a laser_beam,
// manda sobre DetectionOutcome::beam y nunca cambia nada del objetivo, tampoco cuando falla. En modo haz no se ejecuta.

// C++ INCLUDES
#include <cstdio>
#include <limits>

// PROJECT INCLUDES
#include "pipeline_support.hpp"

using namespace pt;

namespace
{

/// Modos en los que el haz es secundario.
constexpr tracking::Mode kModes[] = {tracking::Mode::Stars, tracking::Mode::Satellite};

/// Pone un haz guionizado en la configuración y devuelve un puntero no propietario para manipularlo.
core::ScriptedBeamDetector* add_beam(Bench& b)
{
    auto beam = std::make_unique<core::ScriptedBeamDetector>();
    core::ScriptedBeamDetector* raw = beam.get();
    b.config.beam_detector = std::move(beam);
    return raw;
}

core::DetectionOutcome target(double x, double y)
{
    core::DetectionOutcome o;
    o.found = true;
    o.x_px = x;
    o.y_px = y;
    return o;
}

/// Lanza algo que no es std::exception.
class OddBeamDetector final : public core::BeamDetector
{
public:
    std::optional<core::BeamDetection> detect(const fs::Frame&, const core::ModeContext&) override { throw 7; }
};

/// Anota el modo que recibe.
class ModeBeamDetector final : public core::BeamDetector
{
public:
    explicit ModeBeamDetector(tracking::Mode& seen) : seen_(seen) {}
    std::optional<core::BeamDetection> detect(const fs::Frame&, const core::ModeContext& context) override
    {
        seen_ = context.mode;
        return std::nullopt;
    }

private:
    tracking::Mode& seen_;
};

/// Con el haz secundario: visto, no visto y corrección de la punta al objeto.
void test_seen_as_secondary()
{
    for (const tracking::Mode mode : kModes)
    {
        Bench b(series_585());
        b.source->ok(0).ok(1);
        b.config.mode = mode;
        b.config.params.confirm_frames = 1;
        core::ScriptedBeamDetector* beam = add_beam(b);
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        const double ox = p.bound().ref_x_px + 10.0, oy = p.bound().ref_y_px + 5.0;
        for (const std::uint64_t k : {0, 1}) b.detector->set_at(k, ox, oy);
        beam->set_at(0, ox - 30.0, oy + 12.0);

        const result::FrameResult seen = p.step();
        CHECK(seen.mode == mode && seen.laser_beam.beam_seen);
        CHECK(*seen.laser_beam.tip_x_px == ox - 30.0 && *seen.laser_beam.tip_y_px == oy + 12.0);
        CHECK(seen.laser_beam.correction_reason == result::CorrectionReason::None && seen.laser_beam.correction);
        CHECK_NEAR(seen.laser_beam.correction->dx_px, -30.0, 1e-9);
        CHECK_NEAR(seen.laser_beam.correction->dy_px, 12.0, 1e-9);

        const result::FrameResult unseen = p.step();
        CHECK(!unseen.laser_beam.beam_seen && !unseen.laser_beam.tip_x_px && !unseen.laser_beam.correction);
        CHECK(unseen.laser_beam.correction_reason == result::CorrectionReason::NoBeam);
        CHECK(beam->calls() == 2);

        Bench c(series_585());
        c.source->ok(0);
        c.config.mode = mode;
        tracking::Mode got = mode == tracking::Mode::Stars ? tracking::Mode::Beam : tracking::Mode::Stars;
        c.config.beam_detector = std::make_unique<ModeBeamDetector>(got);
        (void)c.start().step();
        CHECK(got == mode);
    }
}

/// En modo haz manda el detector del objetivo: el BeamDetector no se ejecuta, aunque esté configurado.
void test_beam_mode()
{
    Bench b(series_585());
    b.source->ok(0).ok(1);
    b.config.mode = tracking::Mode::Beam;
    b.config.params.confirm_frames = 1;
    core::ScriptedBeamDetector* beam = add_beam(b);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    core::DetectionOutcome o = target(500.0, 400.0);
    o.beam = core::BeamDetection{500.0, 400.0};
    for (const std::uint64_t k : {0, 1}) b.detector->set(k, o);
    beam->set_at(0, 530.0, 400.0);   // en el 1 no lo ve
    for (int k = 0; k < 2; ++k)
    {
        const result::FrameResult r = p.step();
        CHECK(r.track_state == TrackState::Tracking && r.laser_beam.beam_seen);
        CHECK(*r.laser_beam.tip_x_px == 500.0 && *r.laser_beam.tip_y_px == 400.0);
        CHECK(r.laser_beam.correction);
        CHECK_NEAR(r.laser_beam.correction->dx_px, 0.0, 1e-9);
    }
    CHECK(beam->calls() == 0);
}

/// Sin BeamDetector, una punta no finita del detector del objetivo no se publica.
void test_target_beam_not_finite()
{
    Bench b(series_585());
    b.source->ok(0);
    core::Pipeline& p = b.start();
    CHECK(p.open().ok);
    core::DetectionOutcome o = target(500.0, 400.0);
    o.beam = core::BeamDetection{std::numeric_limits<double>::quiet_NaN(), 400.0};
    b.detector->set(0, o);
    const result::FrameResult r = p.step();
    CHECK(!r.laser_beam.beam_seen && !r.laser_beam.tip_x_px && !r.laser_beam.tip_y_px);
}

/// Con beam_detector, DetectionOutcome::beam se ignora: también si el detector de haz no ve nada o lanza. Sin él, vale.
void test_precedence()
{
    for (const bool with_beam_detector : {true, false})
    {
        Bench b(series_585());
        b.source->ok(0).ok(1).ok(2);
        core::ScriptedBeamDetector* beam = with_beam_detector ? add_beam(b) : nullptr;
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        core::DetectionOutcome o = target(500.0, 400.0);
        o.beam = core::BeamDetection{111.0, 222.0};
        for (const std::uint64_t k : {0, 1, 2}) b.detector->set(k, o);
        if (beam)
        {
            beam->set_at(0, 333.0, 444.0);   // 1: no lo ve; 2: lanza
            beam->set_throw(2);
        }
        for (int k = 0; k < 3; ++k)
        {
            const result::FrameResult r = p.step();
            const result::LaserBeamOutput& lb = r.laser_beam;
            if (!beam) CHECK(lb.beam_seen && *lb.tip_x_px == 111.0 && *lb.tip_y_px == 222.0);
            else if (k == 0) CHECK(lb.beam_seen && *lb.tip_x_px == 333.0 && *lb.tip_y_px == 444.0);
            else CHECK(!lb.beam_seen && !lb.tip_x_px);
        }
    }
}

/// La misma secuencia sin haz, con haz y con un haz que falla da lo mismo del objetivo.
void test_never_changes_the_target()
{
    enum class Beam { None, Seen, Faulty };
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    const auto run = [&](tracking::Mode mode, Beam kind)
    {
        Bench b(series_585());
        for (std::uint64_t k = 0; k < 16; ++k) b.source->ok(k);
        b.config.mode = mode;
        core::ScriptedBeamDetector* beam = kind == Beam::None ? nullptr : add_beam(b);
        core::Pipeline& p = b.start();
        CHECK(p.open().ok);
        // Objetivo: confirma (0 a 3), salta (4), se queda quieto (5 a 8) y desaparece (9 a 15 → Lost con N = 4).
        for (std::uint64_t k = 0; k < 9; ++k)
            b.detector->set_at(k, p.bound().ref_x_px + (k < 4 ? 0.0 : 300.0), p.bound().ref_y_px);
        for (std::uint64_t k = 0; beam && k < 16; ++k)
        {
            if (kind == Beam::Seen) beam->set_at(k, 100.0 * static_cast<double>(k), 50.0);
            else if (k % 3 == 0) beam->set_throw(k);
            else beam->set_at(k, k % 3 == 1 ? nan : 10.0, k % 3 == 2 ? inf : 10.0);
        }
        std::vector<result::FrameResult> out;
        ResultChecker check;
        for (int k = 0; k < 16; ++k)
        {
            out.push_back(p.step());
            check.check(out.back());
            const result::FrameResult& r = out.back();
            CHECK(r.laser_beam.beam_seen == (kind == Beam::Seen));
            CHECK(has_warning(r, "haz: excepción: haz de prueba") == (kind == Beam::Faulty && k % 3 == 0));
            CHECK(has_warning(r, "punta no finita") == (kind == Beam::Faulty && k % 3 != 0));
        }
        return out;
    };
    for (const tracking::Mode mode : kModes)
    {
        const auto base = run(mode, Beam::None);
        CHECK(base[3].track_state == TrackState::Tracking && base[4].track_state == TrackState::Unstable);
        CHECK(base[15].track_state == TrackState::Lost);
        for (const Beam kind : {Beam::Seen, Beam::Faulty})
        {
            const auto with = run(mode, kind);
            for (std::size_t k = 0; k < base.size(); ++k)
            {
                // Se iguala lo único que puede cambiar (el haz y sus avisos) y se compara todo lo demás por su JSON.
                result::FrameResult a = base[k], c = with[k];
                c.laser_beam = a.laser_beam;
                c.warnings = a.warnings;
                CHECK(result::to_json(a) == result::to_json(c));
            }
        }
    }
}

/// Las barreras son independientes: si lanza el detector del objetivo, el haz se publica; si falta, también.
void test_independent_of_target_detector()
{
    for (const bool with_target_detector : {true, false})
    {
        Bench b(series_585());
        b.source->ok(0);
        core::ScriptedBeamDetector* beam = add_beam(b);
        beam->set_at(0, 20.0, 30.0);
        b.detector->set_throw(0);
        if (!with_target_detector) b.config.detector.reset();
        const result::FrameResult r = b.start().step();
        CHECK(has_warning(r, with_target_detector ? "detector: excepción" : "no hay detector"));
        CHECK(r.laser_beam.beam_seen && *r.laser_beam.tip_x_px == 20.0);
        CHECK(r.laser_beam.correction_reason == result::CorrectionReason::NoTarget && !r.vector);
    }
    Bench b(series_585());
    b.source->ok(0);
    b.config.params.confirm_frames = 1;
    b.config.beam_detector = std::make_unique<OddBeamDetector>();
    b.detector->set_at(0, 100.0, 100.0);
    const result::FrameResult r = b.start().step();
    CHECK(has_warning(r, "detector de haz: excepción desconocida") && !r.laser_beam.beam_seen);
    CHECK(r.track_state == TrackState::Tracking && r.session_state == tracking::SessionState::Running);
}

/// Sin fotograma utilizable (ilegible o incoherente con la serie) no se llama; con la señal de montura activa, sí.
void test_when_it_runs()
{
    Bench b(series_585());
    const auto other = make_series("ASI585MC", 1920, 1080, fs::PixelFormat::BayerRGGB);   // otro tamaño
    b.source->ok(0).corrupt(1).timeout().ok_with(3, other).ok(4);
    mount_signal::ManualMount mm = mount_signal::make_manual_mount();
    b.config.mount = std::move(mm.signal);
    core::ScriptedBeamDetector* beam = add_beam(b);
    for (std::uint64_t k = 0; k < 5; ++k) beam->set_at(k, 20.0, 30.0);
    core::Pipeline& p = b.start();
    CHECK(p.step().laser_beam.beam_seen);
    for (int k = 1; k <= 3; ++k) CHECK(!p.step().laser_beam.beam_seen);
    CHECK(beam->calls() == 1);
    mm.control->set_active(true);
    CHECK(p.step().laser_beam.beam_seen && beam->calls() == 2);
}

}   // namespace

int main()
{
    test_seen_as_secondary();
    test_beam_mode();
    test_target_beam_not_finite();
    test_precedence();
    test_never_changes_the_target();
    test_independent_of_target_detector();
    test_when_it_runs();
    std::puts("IT_PipelineBeam: OK");
    return 0;
}
