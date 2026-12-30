// ReadAheadSource: orden, paralelismo, memoria acotada, parada y cadencia (simulador.md §4).

// C++ INCLUDES
#include <thread>

// PROJECT INCLUDES
#include "degoras/simulator/read_ahead_source.hpp"
#include "support.hpp"

using namespace st;
using degoras::simulator::ReadAheadConfig;
using degoras::simulator::ReadAheadSource;

namespace
{

std::vector<Seen> sequential(const FakeSpec& spec)
{
    FakeSource src(spec);
    CHECK(src.open().ok);
    return drain(src);
}

ReadAheadConfig forced(std::size_t k)
{
    ReadAheadConfig c;
    c.workers = k;
    return c;
}

// Mismo orden y contenido que la lectura secuencial con K = 1..4, con Corrupt intercalados y retardos que invierten los
// tiempos de término (los índices pares tardan más).
void test_order_matches_sequential()
{
    FakeSpec spec;
    spec.frames = 23;
    spec.corrupt = {3, 4, 11};
    spec.on_read = [](std::uint64_t i) { std::this_thread::sleep_for(milliseconds(i % 2 == 0 ? 6 : 1)); };
    const std::vector<Seen> expected = sequential(spec);
    CHECK(expected.size() == 23);
    for (std::size_t k = 1; k <= 4; ++k)
    {
        ReadAheadSource ra(factory_of(spec), forced(k));
        CHECK(ra.open().ok);
        CHECK(ra.info()->workers == k);
        CHECK(drain(ra) == expected);
        // El fin es idempotente.
        CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
        CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
        const fs::SourceStats s = ra.stats();
        CHECK(s.delivered == 20);
        CHECK(s.corrupt == 3);
        CHECK(s.dropped == 0);
        ra.close();
    }
}

// K lecturas a la vez de verdad: una compuerta retiene las K primeras hasta que todas están dentro, y la última
// (índice 0) termina la última: la entrega sigue siendo en orden.
void test_parallel_and_in_order()
{
    constexpr std::size_t K = 3;
    FakeSpec spec;
    spec.frames = 6;
    auto in = std::make_shared<std::atomic<int>>(0);
    spec.on_read = [in](std::uint64_t i) {
        if (i < K)
        {
            ++*in;
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (in->load() < static_cast<int>(K) && std::chrono::steady_clock::now() < end)
                std::this_thread::sleep_for(milliseconds(1));
            if (i == 0)
                std::this_thread::sleep_for(milliseconds(30));   // el 0 termina el último
        }
    };
    ReadAheadSource ra(factory_of(spec), forced(K));
    CHECK(ra.open().ok);
    CHECK(in->load() == static_cast<int>(K));
    const std::vector<Seen> got = drain(ra);
    CHECK(got.size() == 6);
    for (std::size_t i = 0; i < got.size(); ++i)
        CHECK(got[i].index == i && got[i].first_px == i + 1);
}

// Memoria acotada: sin consumir, no se anticipa más de K + depth fotogramas.
void test_bounded_memory()
{
    FakeSpec spec;
    spec.frames = 200;
    ReadAheadConfig cfg = forced(2);
    cfg.depth = 3;
    ReadAheadSource ra(factory_of(spec), cfg);
    CHECK(ra.open().ok);
    std::this_thread::sleep_for(milliseconds(150));
    CHECK(spec.counters->reads.load() <= 2 + 3);
    CHECK(spec.counters->reads.load() >= 2);
    CHECK(ra.read(milliseconds(0)).index == 0);   // al consumir, avanza
    CHECK(wait_until([&] { return spec.counters->reads.load() >= 6; }, milliseconds(2000)));
    CHECK(spec.counters->reads.load() <= 7);
}

void test_skip_to()
{
    FakeSpec spec;
    spec.frames = 30;
    ReadAheadSource ra(factory_of(spec), forced(3));
    CHECK(!ra.skipper());   // sin abrir
    CHECK(ra.open().ok);
    CHECK(ra.skipper() == &ra);
    CHECK(ra.read(milliseconds(0)).index == 0);
    CHECK(ra.skip_to(10));
    for (std::uint64_t i = 10; i < 30; ++i)
    {
        const fs::ReadResult r = ra.read(milliseconds(0));
        CHECK(r.status == fs::ReadStatus::Ok && r.index == i && r.frame->image.px[0] == i + 1);
    }
    CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
    CHECK(!ra.skip_to(2));   // hacia atrás, no
}

// request_stop despierta un read() bloqueado (la fuente interior tarda mucho).
void test_request_stop_wakes_read()
{
    FakeSpec spec;
    spec.frames = 10;
    auto release = std::make_shared<std::atomic<bool>>(false);
    spec.on_read = [release](std::uint64_t i) {
        if (i >= 1)   // el primero sale pronto: open() termina; los demás se quedan retenidos
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!release->load() && std::chrono::steady_clock::now() < end)
                std::this_thread::sleep_for(milliseconds(1));
        }
    };
    ReadAheadConfig cfg = forced(1);
    cfg.depth = 0;
    ReadAheadSource ra(factory_of(spec), cfg);
    CHECK(ra.open().ok);
    CHECK(ra.read(milliseconds(0)).index == 0);
    std::atomic<int> status{-1};
    std::thread t([&] { status = static_cast<int>(ra.read(milliseconds(0)).status); });
    std::this_thread::sleep_for(milliseconds(50));
    CHECK(status.load() == -1);   // sigue bloqueado
    ra.request_stop();
    release->store(true);
    t.join();
    CHECK(status.load() == static_cast<int>(fs::ReadStatus::EndOfSource));
    ra.close();
}

// Regresión: un close() desde otro hilo despierta un read() que espera sin fotograma listo (antes volvía a dormirse para
// siempre). Por contrato close() es del consumidor, pero se tolera.
void test_close_from_other_thread_wakes_read()
{
    FakeSpec spec;
    spec.frames = 10;
    auto release = std::make_shared<std::atomic<bool>>(false);
    spec.on_read = [release](std::uint64_t i) {
        if (i >= 1)   // el primero sale pronto: open() termina; los demás se quedan retenidos hasta `release`
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!release->load() && std::chrono::steady_clock::now() < end)
                std::this_thread::sleep_for(milliseconds(1));
        }
    };
    ReadAheadConfig cfg = forced(1);
    cfg.depth = 0;
    {
        ReadAheadSource ra(factory_of(spec), cfg);
        CHECK(ra.open().ok);
        CHECK(ra.read(milliseconds(0)).index == 0);
        std::atomic<int> status{-1};
        std::string message;
        std::thread reader([&] {
            const fs::ReadResult r = ra.read(milliseconds(0));
            message = r.message;
            status = static_cast<int>(r.status);
        });
        std::this_thread::sleep_for(milliseconds(50));
        CHECK(status.load() == -1);   // bloqueado, sin fotogramas listos
        std::thread closer([&] { ra.close(); });   // close() espera a la réplica retenida: no termina hasta `release`
        // read() tiene que volver antes de que la réplica se libere: con close() en curso ya no hay nada que esperar.
        CHECK(wait_until([&] { return status.load() != -1; }, milliseconds(2000)));
        CHECK(status.load() == static_cast<int>(fs::ReadStatus::EndOfSource) && message == "parada solicitada");
        release->store(true);
        closer.join();
        reader.join();
        // Después del cierre, read() sigue dando EndOfSource (no se duerme).
        CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
    }
    CHECK(spec.counters->alive.load() == 0);   // sin réplicas ni hilos colgados
}

// Si la fuente interior devuelve Timeout (una fuente de fichero no debería), la réplica lo entrega como Fatal con un
// mensaje claro y la serie acaba ahí.
void test_inner_timeout_is_fatal()
{
    FakeSpec spec;
    spec.frames = 10;
    spec.timeout = {3};
    ReadAheadSource ra(factory_of(spec), forced(2));
    CHECK(ra.open().ok);
    std::vector<fs::ReadResult> got;
    for (int i = 0; i < 4; ++i) got.push_back(ra.read(milliseconds(0)));
    for (int i = 0; i < 3; ++i) CHECK(got[i].status == fs::ReadStatus::Ok && got[i].index == static_cast<std::uint64_t>(i));
    CHECK(got[3].status == fs::ReadStatus::Fatal && got[3].index == 3);
    CHECK(got[3].message.find("Timeout") != std::string::npos);   // el mensaje del error no se sobrescribe
    CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);   // tras el error, fin de serie
}

// close() y el destructor no dejan réplicas vivas, ni siquiera con lecturas en vuelo, y se pueden repetir.
void test_no_orphans()
{
    FakeSpec spec;
    spec.frames = 100;
    spec.on_read = [](std::uint64_t) { std::this_thread::sleep_for(milliseconds(5)); };
    {
        ReadAheadSource ra(factory_of(spec), forced(4));
        CHECK(ra.open().ok);
        CHECK(ra.read(milliseconds(0)).index == 0);
        ra.close();
        ra.close();
        CHECK(spec.counters->alive.load() <= 1);   // solo la de prueba, si se conservara; nunca las réplicas
        CHECK(ra.open().ok);                        // reabrir tras cerrar
        CHECK(ra.read(milliseconds(0)).index == 0);
    }
    CHECK(spec.counters->alive.load() == 0);
    {
        ReadAheadSource ra(factory_of(spec), forced(3));   // destructor sin close ni open
    }
    {
        ReadAheadSource ra(factory_of(spec), forced(3));
        CHECK(ra.open().ok);   // destructor con lecturas en vuelo
    }
    CHECK(spec.counters->alive.load() == 0);
}

void test_open_failures_and_fatal()
{
    FakeSpec bad;
    bad.refuse_open = true;
    ReadAheadSource ra(factory_of(bad), forced(2));
    CHECK(!ra.open().ok);
    CHECK(ra.read(milliseconds(0)).status == fs::ReadStatus::Fatal);   // sin open
    FakeSpec spec;
    spec.frames = 10;
    spec.fatal = {4};
    ReadAheadSource rb(factory_of(spec), forced(3));
    CHECK(rb.open().ok);
    std::vector<Seen> got = drain(rb);
    CHECK(got.size() == 5);
    CHECK(got.back().status == fs::ReadStatus::Fatal && got.back().index == 4);
    ReadAheadSource none(nullptr, forced(1));
    CHECK(!none.open().ok);
}

// Fuente sin skip_to → una réplica, y skip_to no está disponible.
void test_not_skippable()
{
    FakeSpec spec;
    spec.frames = 8;
    spec.skippable = false;
    ReadAheadSource ra(factory_of(spec), forced(4));
    CHECK(ra.open().ok);
    CHECK(ra.info()->workers == 1);
    CHECK(ra.skipper() == nullptr);
    CHECK(drain(ra) == sequential(spec));
}

// K automático = ceil(t / periodo) + 1 con un reloj controlado: cada lectura de la prueba «cuesta» lo que se avanza.
void test_automatic_k()
{
    const struct { int decode_ms; std::size_t max; std::size_t expect; } cases[] = {
        {100, 4, 2},    // ceil(100/250)+1
        {250, 4, 2},    // exactamente un periodo: ceil(1)+1
        {300, 4, 3},
        {700, 4, 4},    // ceil(2.8)+1 = 4
        {1200, 4, 4},   // 6 → tope 4
        {1200, 8, 6},   // el tope configurable
        {0, 4, 2}};
    for (const auto& c : cases)
    {
        auto clock = std::make_shared<ManualClock>();
        FakeSpec spec;
        spec.frames = 20;
        spec.period = milliseconds(250);
        // Solo las lecturas de la prueba avanzan el reloj: las réplicas ya trabajan después.
        auto probing = std::make_shared<std::atomic<bool>>(true);
        spec.on_read = [clock, probing, d = c.decode_ms](std::uint64_t) { if (probing->load()) clock->advance(milliseconds(d)); };
        ReadAheadConfig cfg;
        cfg.max_workers = c.max;
        cfg.clock = clock;
        ReadAheadSource ra(factory_of(spec), cfg);
        // La prueba lee probe_frames fotogramas (el primero se descarta): se deja de avanzar el reloj al terminar.
        const fs::OpenResult o = [&] {
            std::thread stopper([&] { wait_until([&] { return spec.counters->reads.load() >= cfg.probe_frames; }, milliseconds(3000)); probing->store(false); });
            const fs::OpenResult r = ra.open();
            stopper.join();
            return r;
        }();
        CHECK(o.ok);
        CHECK(ra.info()->automatic.load());
        CHECK(ra.info()->workers == c.expect);
        CHECK_NEAR(ra.info()->probe_ms.load(), c.decode_ms, 1e-6);
        // Reabrir reutiliza K sin medir otra vez.
        ra.close();
        probing->store(true);
        CHECK(ra.open().ok);
        CHECK(ra.info()->workers == c.expect);
    }
}

// Forzar K no mide nada.
void test_forced_k_ignores_max()
{
    FakeSpec spec;
    spec.frames = 3;
    ReadAheadConfig cfg = forced(6);
    cfg.max_workers = 2;
    ReadAheadSource ra(factory_of(spec), cfg);
    CHECK(ra.open().ok);
    CHECK(ra.info()->workers == 6);
    CHECK(!ra.info()->automatic.load());
    CHECK(ra.info()->probe_ms.load() == 0.0);
}

// Cadencia: con PacedSource en Realtime y un reloj manual, si el consumidor avanza un periodo por fotograma no hay
// descartados; si el consumidor tarda 3,5 periodos, PacedSource salta fotogramas (y los índices siguen siendo los reales).
void test_cadence_with_paced_source()
{
    for (const double step_ms : {250.0, 875.0})
    {
        auto clock = std::make_shared<ManualClock>();
        FakeSpec spec;
        spec.frames = 40;
        auto ra = std::make_unique<ReadAheadSource>(factory_of(spec), forced(2));
        fs::PacedSource paced(std::move(ra), fs::PaceMode::Realtime, 1.0, clock);
        CHECK(paced.open().ok);
        std::uint64_t last = 0, count = 0;
        for (;;)
        {
            const fs::ReadResult r = paced.read(milliseconds(0));
            if (r.status == fs::ReadStatus::EndOfSource) break;
            CHECK(r.status == fs::ReadStatus::Ok);
            CHECK(count == 0 || r.index > last);
            last = r.index;
            ++count;
            clock->advance(milliseconds(static_cast<int>(step_ms)));
        }
        const fs::SourceStats s = paced.stats();
        if (step_ms == 250.0)
            CHECK(s.dropped == 0 && count == 40);
        else
            CHECK(s.dropped > 0 && count < 40);
        paced.close();
    }
}

}   // namespace

int main()
{
    test_order_matches_sequential();
    test_parallel_and_in_order();
    test_bounded_memory();
    test_skip_to();
    test_request_stop_wakes_read();
    test_close_from_other_thread_wakes_read();
    test_inner_timeout_is_fatal();
    test_no_orphans();
    test_open_failures_and_fatal();
    test_not_skippable();
    test_automatic_k();
    test_forced_k_ignores_max();
    test_cadence_with_paced_source();
    std::printf("UT_ReadAheadSource: OK\n");
    return 0;
}
