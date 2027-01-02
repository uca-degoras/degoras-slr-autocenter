// LoopSource: índices crecientes, hora desplazada, avisos por vuelta, longitud de la vuelta y salto entre vueltas.

// PROJECT INCLUDES
#include "degoras/simulator/incident_source.hpp"
#include "degoras/simulator/loop_source.hpp"
#include "degoras/simulator/read_ahead_source.hpp"
#include "support.hpp"

using namespace st;
using namespace degoras::simulator;

namespace
{

bool has_warning(const fs::ReadResult& r, const char* text)
{
    for (const auto& w : r.warnings)
        if (w.find(text) != std::string::npos) return true;
    return false;
}

void test_laps()
{
    FakeSpec spec;
    spec.frames = 5;
    auto info = std::make_shared<LapInfo>();
    LoopSource loop(std::make_unique<FakeSource>(spec), info);
    CHECK(loop.open().ok);
    CHECK(info->length == 0);
    const auto period = std::chrono::duration_cast<fs::TimePoint::duration>(milliseconds(250));
    for (std::uint64_t n = 0; n < 17; ++n)
    {
        const fs::ReadResult r = loop.read(milliseconds(0));
        CHECK(r.status == fs::ReadStatus::Ok);
        CHECK(r.index == n && r.frame->index == n);                       // el índice sigue creciendo
        CHECK(r.frame->image.px[0] == n % 5 + 1);                          // el contenido vuelve a empezar
        // Hora original + duración de la serie (5 × 250 ms) × vuelta; basis y calidad no cambian.
        CHECK(*r.frame->time.utc == t0() + period * static_cast<std::int64_t>(n));
        CHECK(r.frame->time.quality == fs::TimeQuality::Measured);
        CHECK(*r.frame->time.since_series_start == std::chrono::duration_cast<fs::Nanos>(milliseconds(250) * static_cast<std::int64_t>(n)));
        // El aviso, solo en el primer fotograma de cada vuelta (menos la primera).
        CHECK(has_warning(r, "vuelta") == (n >= 5 && n % 5 == 0));
        if (n >= 5) CHECK(info->length == 5);
        CHECK(info->laps == n / 5);
    }
    loop.close();
}

// Sin bucle de fin: la serie vacía no da vueltas infinitas; el fallo al reabrir se entrega como Fatal.
void test_edge_cases()
{
    FakeSpec empty;
    empty.frames = 0;
    LoopSource a(std::make_unique<FakeSource>(empty), nullptr);
    CHECK(a.open().ok);
    CHECK(a.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
    LoopSource none(nullptr, nullptr);
    CHECK(!none.open().ok);
    FakeSpec spec;
    spec.frames = 3;
    LoopSource closed(std::make_unique<FakeSource>(spec), nullptr);
    CHECK(closed.read(milliseconds(0)).status == fs::ReadStatus::Fatal);
}

void test_stop()
{
    FakeSpec spec;
    spec.frames = 3;
    LoopSource loop(std::make_unique<FakeSource>(spec), nullptr);
    CHECK(loop.open().ok);
    for (int i = 0; i < 4; ++i) CHECK(loop.read(milliseconds(0)).status == fs::ReadStatus::Ok);
    loop.request_stop();
    CHECK(loop.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
}

// skip_to: dentro de la primera vuelta, y entre vueltas una vez conocida la longitud.
void test_skip()
{
    FakeSpec spec;
    spec.frames = 5;
    auto info = std::make_shared<LapInfo>();
    LoopSource loop(std::make_unique<FakeSource>(spec), info);
    CHECK(loop.open().ok);
    CHECK(loop.skipper() == &loop);
    CHECK(loop.read(milliseconds(0)).index == 0);
    CHECK(loop.skip_to(3));
    CHECK(loop.read(milliseconds(0)).index == 3);
    CHECK(loop.read(milliseconds(0)).index == 4);
    const fs::ReadResult r = loop.read(milliseconds(0));   // empieza la vuelta 2
    CHECK(r.index == 5 && info->length == 5);
    CHECK(loop.skip_to(13));                               // vuelta 3, posición 3
    const fs::ReadResult s = loop.read(milliseconds(0));
    CHECK(s.index == 13 && s.frame->image.px[0] == 4);
    CHECK(!loop.skip_to(8));                                // hacia atrás
    FakeSpec ns = spec;
    ns.skippable = false;
    LoopSource noskip(std::make_unique<FakeSource>(ns), nullptr);
    CHECK(noskip.skipper() == nullptr);
}

// Con --loop, las incidencias por índice se aplican sobre la posición en la vuelta, también con lectura anticipada.
void test_incidents_by_lap_position_with_read_ahead()
{
    FakeSpec spec;
    spec.frames = 6;
    ReadAheadConfig ra;
    ra.workers = 2;
    auto info = std::make_shared<LapInfo>();
    // El bucle va debajo de la lectura anticipada: una instancia por réplica.
    auto replica = [spec, info]() -> std::unique_ptr<fs::FrameSource> {
        return std::make_unique<LoopSource>(std::make_unique<FakeSource>(spec), info, 6, false);
    };
    auto loop = std::make_unique<ReadAheadSource>(replica, ra);
    IncidentConfig cfg;
    cfg.lap_length = std::shared_ptr<std::atomic<std::uint64_t>>(info, &info->length);
    cfg.laps = std::shared_ptr<std::atomic<std::uint64_t>>(info, &info->laps);
    Incident c;
    c.kind = IncidentKind::Corrupt;
    c.at = 2;
    cfg.incidents = {c};
    IncidentSource src(std::move(loop), cfg);
    CHECK(src.open().ok);
    // Primera vuelta: el escenario se aplica con índice = posición. Segunda y tercera: mod 6.
    for (std::uint64_t n = 0; n < 20; ++n)
    {
        const fs::ReadResult r = src.read(milliseconds(0));
        CHECK(r.index == n);
        CHECK((r.status == fs::ReadStatus::Corrupt) == (n % 6 == 2));
    }
    CHECK(info->laps == 19 / 6);   // la vuelta del último fotograma entregado, no la de las réplicas que van por delante
    src.close();
    CHECK(spec.counters->alive.load() == 0);
}

// Cadena nueva: bucle debajo de la lectura anticipada. El primer fotograma de cada vuelta llega en su periodo (con un reloj
// controlado: ni se descarta nada, ni se salta un índice, ni se cierra la cadena de arriba) y la hora sigue a la del último
// de la vuelta anterior en un periodo.
void test_no_gap_at_lap_boundary()
{
    FakeSpec spec;
    spec.frames = 6;
    auto clock = std::make_shared<ManualClock>();
    auto info = std::make_shared<LapInfo>();
    auto replica = [spec, info]() -> std::unique_ptr<fs::FrameSource> {
        return std::make_unique<LoopSource>(std::make_unique<FakeSource>(spec), info, 6, false);
    };
    ReadAheadConfig ra;
    ra.workers = 2;
    auto chain = std::make_unique<ReadAheadSource>(replica, ra);
    const auto* chain_ptr = chain.get();
    fs::PacedSource paced(std::move(chain), fs::PaceMode::Realtime, 1.0, clock);
    CHECK(paced.open().ok);
    const auto period = std::chrono::duration_cast<fs::TimePoint::duration>(milliseconds(250));
    for (std::uint64_t n = 0; n < 24; ++n)   // 4 vueltas
    {
        const fs::ReadResult r = paced.read(milliseconds(0));
        CHECK(r.status == fs::ReadStatus::Ok && r.index == n);
        CHECK(*r.frame->time.utc == t0() + period * static_cast<std::int64_t>(n));
        CHECK(r.frame->image.px[0] == n % 6 + 1);
        CHECK(chain_ptr->info()->workers == 2);          // la lectura anticipada no se reabre ni cambia de K
        clock->advance(milliseconds(250));                // el consumidor tarda justo un periodo
        CHECK(paced.stats().dropped == 0);
    }
    // Lo único que se reabre es la fuente interior de cada réplica (sin decodificar), una vez por vuelta y réplica como mucho.
    // 24 fotogramas entregados y hasta K + depth anticipados: como mucho 5 vueltas tocadas (4 cruces por réplica).
    CHECK(spec.counters->opened.load() <= 2 + 2 * 5);
    paced.close();
    CHECK(spec.counters->alive.load() == 0);
}

// Saltos que cruzan varias vueltas de golpe se traducen a i mod N con una sola reapertura.
void test_skip_across_laps()
{
    FakeSpec spec;
    spec.frames = 5;
    auto info = std::make_shared<LapInfo>();
    LoopSource loop(std::make_unique<FakeSource>(spec), info, 5, true);
    CHECK(loop.open().ok);
    CHECK(info->length == 5);
    CHECK(loop.skip_to(3));
    CHECK(loop.skip_to(23));   // vuelta 4, posición 3, sin haber leído la primera
    const fs::ReadResult r = loop.read(milliseconds(0));
    CHECK(r.index == 23 && r.frame->image.px[0] == 4 && info->laps == 4);
    CHECK(*r.frame->time.utc == t0() + std::chrono::duration_cast<fs::TimePoint::duration>(milliseconds(250) * 23));
    CHECK(spec.counters->opened.load() == 2);   // la apertura y una sola reapertura
    CHECK(!loop.skip_to(21));
}

}   // namespace

int main()
{
    test_laps();
    test_edge_cases();
    test_stop();
    test_skip();
    test_incidents_by_lap_position_with_read_ahead();
    test_no_gap_at_lap_boundary();
    test_skip_across_laps();
    std::printf("UT_LoopSource: OK\n");
    return 0;
}
