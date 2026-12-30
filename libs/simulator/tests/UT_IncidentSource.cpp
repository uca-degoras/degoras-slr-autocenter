// IncidentSource: cada incidencia por índice, precedencia, paradas, salto, vueltas e inyección manual.

// C++ INCLUDES
#include <thread>

// PROJECT INCLUDES
#include "degoras/simulator/incident_source.hpp"
#include "support.hpp"

using namespace st;
using namespace degoras::simulator;

namespace
{

Incident inc(IncidentKind kind, std::uint64_t at, std::uint64_t frames = 1)
{
    Incident i;
    i.kind = kind;
    i.at = at;
    i.frames = frames;
    return i;
}

std::unique_ptr<IncidentSource> make(const FakeSpec& spec, IncidentConfig cfg)
{
    auto s = std::make_unique<IncidentSource>(std::make_unique<FakeSource>(spec), std::move(cfg));
    CHECK(s->open().ok);
    return s;
}

bool has_warning(const fs::ReadResult& r, const char* text)
{
    for (const auto& w : r.warnings)
        if (w.find(text) != std::string::npos) return true;
    return false;
}

void test_each_kind()
{
    FakeSpec spec;
    spec.frames = 12;
    IncidentConfig cfg;
    cfg.incidents = {inc(IncidentKind::Black, 1, 2), inc(IncidentKind::Corrupt, 4), inc(IncidentKind::Gap, 6, 2),
                     inc(IncidentKind::TargetLost, 9)};
    cfg.incidents.back().segment = "nubes";
    cfg.segments["nubes"] = [](std::uint64_t i) {
        auto f = std::make_shared<fs::Frame>();
        f->image.width = f->image.height = 8;
        f->image.bitDepth = 8;
        f->image.px.assign(64, 7);
        f->image.px[0] = static_cast<std::uint16_t>(500 + i);
        return std::shared_ptr<const fs::Frame>(f);
    };
    auto src = make(spec, cfg);
    std::vector<fs::ReadResult> r;
    for (int i = 0; i < 12; ++i) r.push_back(src->read(milliseconds(0)));
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::EndOfSource);
    for (std::uint64_t i = 0; i < 12; ++i) CHECK(r[i].index == i);
    // Normales: píxeles de la fuente.
    for (std::uint64_t i : {0u, 3u, 5u, 8u, 10u, 11u})
        CHECK(r[i].status == fs::ReadStatus::Ok && r[i].frame->image.px[0] == i + 1 && r[i].warnings.empty());
    // Negros: ceros, con los metadatos del fotograma real.
    for (std::uint64_t i : {1u, 2u})
    {
        CHECK(r[i].status == fs::ReadStatus::Ok);
        for (auto v : r[i].frame->image.px) CHECK(v == 0);
        CHECK(r[i].frame->time.utc == make_frame(i, nullptr)->time.utc);
        CHECK(r[i].frame->series != nullptr);
        CHECK(has_warning(r[i], "negra"));
    }
    CHECK(r[4].status == fs::ReadStatus::Corrupt && !r[4].frame);
    CHECK(r[6].status == fs::ReadStatus::Corrupt && r[7].status == fs::ReadStatus::Corrupt);
    // Blanco perdido: los píxeles del segmento.
    CHECK(r[9].status == fs::ReadStatus::Ok && r[9].frame->image.px[0] == 509 && r[9].frame->image.px[5] == 7);
    CHECK(has_warning(r[9], "blanco perdido"));
    const IncidentStats s = src->control()->stats();
    CHECK(s.black == 2 && s.corrupt == 1 && s.gap == 2 && s.target_lost == 1 && s.stall == 0);
    CHECK(src->stats().corrupt == 3);   // lo simulado se cuenta
}

// Segmento desconocido o de otro tamaño → Corrupt, sin romper nada.
void test_target_lost_failures()
{
    FakeSpec spec;
    spec.frames = 4;
    IncidentConfig cfg;
    cfg.incidents = {inc(IncidentKind::TargetLost, 0), inc(IncidentKind::TargetLost, 1)};
    cfg.incidents[0].segment = "no_hay";
    cfg.incidents[1].segment = "grande";
    cfg.segments["grande"] = [](std::uint64_t) {
        auto f = std::make_shared<fs::Frame>();
        f->image.width = f->image.height = 16;
        f->image.px.assign(256, 1);
        return std::shared_ptr<const fs::Frame>(f);
    };
    auto src = make(spec, cfg);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Corrupt);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Corrupt);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Ok);
}

void test_precedence()
{
    FakeSpec spec;
    spec.frames = 3;
    IncidentConfig cfg;
    // En el 0 coinciden negro, blanco perdido y corrupto; en el 1, negro y blanco perdido.
    cfg.incidents = {inc(IncidentKind::Black, 0, 2), inc(IncidentKind::TargetLost, 0, 2), inc(IncidentKind::Corrupt, 0)};
    cfg.incidents[1].segment = "s";
    cfg.segments["s"] = [](std::uint64_t) {
        auto f = std::make_shared<fs::Frame>();
        f->image.width = f->image.height = 8;
        f->image.bitDepth = 8;
        f->image.px.assign(64, 9);
        return std::shared_ptr<const fs::Frame>(f);
    };
    auto src = make(spec, cfg);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Corrupt);
    const fs::ReadResult r1 = src->read(milliseconds(0));
    CHECK(r1.status == fs::ReadStatus::Ok && r1.frame->image.px[3] == 9);   // blanco perdido gana a negro
}

// Determinismo: la lista, no el reloj ni el orden de declaración, decide qué se entrega.
void test_deterministic_and_skip()
{
    FakeSpec spec;
    spec.frames = 20;
    IncidentConfig cfg;
    cfg.incidents = {inc(IncidentKind::Corrupt, 12), inc(IncidentKind::Black, 5), inc(IncidentKind::Corrupt, 2)};
    std::vector<Seen> full;
    {
        auto a = make(spec, cfg);
        full = drain(*a);
    }
    auto b = make(spec, cfg);
    CHECK(drain(*b) == full);
    // Con skip_to (lo que hace PacedSource al descartar): el resto coincide con la secuencia completa.
    auto c = make(spec, cfg);
    CHECK(c->skipper() == c.get());
    CHECK(c->read(milliseconds(0)).index == 0);
    CHECK(c->skip_to(11));
    CHECK(!c->skip_to(3));
    const std::vector<Seen> rest = drain(*c);
    CHECK(rest.size() == 9);
    for (std::size_t i = 0; i < rest.size(); ++i) CHECK(rest[i] == full[11 + i]);
    // Salto sobre una fuente interior que no salta: se lee y se descarta.
    FakeSpec ns = spec;
    ns.skippable = false;
    auto d = make(ns, cfg);
    CHECK(d->skip_to(11));
    CHECK(drain(*d) == std::vector<Seen>(full.begin() + 11, full.end()));
}

// Con bucle: posición en vuelta = índice mod N; Stall una vez por vuelta.
void test_lap_position()
{
    FakeSpec spec;
    spec.frames = 12;   // «índices crecientes» desde el interior, como los da LoopSource
    IncidentConfig cfg;
    cfg.lap_length = std::make_shared<std::atomic<std::uint64_t>>(4);
    cfg.incidents = {inc(IncidentKind::Corrupt, 1)};
    auto src = make(spec, cfg);
    const std::vector<Seen> got = drain(*src);
    for (std::size_t i = 0; i < got.size(); ++i)
        CHECK((got[i].status == fs::ReadStatus::Corrupt) == (i % 4 == 1));
    // Longitud aún desconocida (0) → índice tal cual.
    IncidentConfig c2;
    c2.lap_length = std::make_shared<std::atomic<std::uint64_t>>(0);
    c2.incidents = {inc(IncidentKind::Corrupt, 1)};
    auto s2 = make(spec, c2);
    const std::vector<Seen> g2 = drain(*s2);
    std::size_t corrupt = 0;
    for (const Seen& s : g2) corrupt += s.status == fs::ReadStatus::Corrupt;
    CHECK(corrupt == 1);
}

void test_stall_with_manual_clock()
{
    auto clock = std::make_shared<ManualClock>();
    FakeSpec spec;
    spec.frames = 8;
    IncidentConfig cfg;
    cfg.clock = clock;
    cfg.lap_length = std::make_shared<std::atomic<std::uint64_t>>(4);
    Incident st_inc = inc(IncidentKind::Stall, 2);
    st_inc.stall = milliseconds(700);
    cfg.incidents = {st_inc};
    auto src = make(spec, cfg);
    CHECK(src->read(milliseconds(0)).index == 0);
    CHECK(src->read(milliseconds(0)).index == 1);
    CHECK(clock->elapsed_ms() == 0.0);
    const fs::ReadResult r = src->read(milliseconds(0));   // el 2: la cámara tarda 700 ms
    CHECK(r.index == 2 && r.status == fs::ReadStatus::Ok);
    CHECK(clock->elapsed_ms() >= 700.0 && clock->elapsed_ms() < 720.0);
    CHECK(has_warning(r, "parada"));
    for (int i = 3; i < 6; ++i) src->read(milliseconds(0));   // 3, 4, 5 (el 6 es la posición 2 de la vuelta siguiente)
    const double before = clock->elapsed_ms();
    CHECK(src->read(milliseconds(0)).index == 6);
    CHECK(clock->elapsed_ms() >= before + 700.0);               // otra vuelta, otra parada
    CHECK(src->control()->stats().stall == 2);
}

// request_stop corta una parada larga (reloj real).
void test_stall_stop()
{
    FakeSpec spec;
    spec.frames = 3;
    IncidentConfig cfg;
    Incident s = inc(IncidentKind::Stall, 0);
    s.stall = milliseconds(60000);
    cfg.incidents = {s};
    auto src = make(spec, cfg);
    std::atomic<int> status{-1};
    std::thread t([&] { status = static_cast<int>(src->read(milliseconds(0)).status); });
    std::this_thread::sleep_for(milliseconds(60));
    CHECK(status.load() == -1);
    src->request_stop();
    t.join();
    CHECK(status.load() == static_cast<int>(fs::ReadStatus::EndOfSource));
}

void test_manual_injection()
{
    FakeSpec spec;
    spec.frames = 10;
    auto control = std::make_shared<IncidentControl>();
    IncidentConfig cfg;
    cfg.control = control;
    auto src = make(spec, cfg);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Ok);
    control->inject(inc(IncidentKind::Black, 0, 2));       // `at` se ignora
    control->inject(inc(IncidentKind::Corrupt, 0, 1));
    CHECK(src->read(milliseconds(0)).frame->image.px[0] == 0);
    CHECK(src->read(milliseconds(0)).frame->image.px[0] == 0);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Corrupt);
    CHECK(src->read(milliseconds(0)).status == fs::ReadStatus::Ok);
    // Inyección desde otro hilo mientras se lee.
    std::thread t([&] { for (int i = 0; i < 100; ++i) control->inject(inc(IncidentKind::Corrupt, 0)); });
    t.join();
    std::size_t corrupt = 0;
    for (const Seen& s : drain(*src)) corrupt += s.status == fs::ReadStatus::Corrupt;
    CHECK(corrupt > 0);
}

void test_misc()
{
    IncidentSource none(nullptr, {});
    CHECK(!none.open().ok);
    FakeSpec spec;
    spec.frames = 2;
    IncidentSource closed(std::make_unique<FakeSource>(spec), {});
    CHECK(closed.read(milliseconds(0)).status == fs::ReadStatus::Fatal);
    CHECK(!closed.skip_to(1));
    CHECK(incident_kind_from_string("gap") == IncidentKind::Gap);
    CHECK(!incident_kind_from_string("x"));
    for (IncidentKind k : {IncidentKind::TargetLost, IncidentKind::Black, IncidentKind::Corrupt, IncidentKind::Gap, IncidentKind::Stall})
        CHECK(incident_kind_from_string(to_string(k)) == k);
}

}   // namespace

/// Fuente interior desincronizada: no ofrece skip_to y su primer fotograma es el 1 (no el 0).
class SkewedSource final : public fs::FrameSource
{
public:
    fs::OpenResult open() noexcept override
    {
        spec_.frames = 10;
        series_ = make_series(spec_);
        cursor_ = 1;
        opened_ = true;
        return fs::OpenResult{true, "", {}};
    }
    void close() noexcept override { opened_ = false; }
    std::shared_ptr<const fs::SeriesInfo> series_info() const noexcept override { return opened_ ? series_ : nullptr; }
    fs::ReadResult read(milliseconds) noexcept override
    {
        fs::ReadResult r;
        if (!opened_) return r;
        r.status = fs::ReadStatus::Ok;
        r.index = cursor_;
        r.frame = make_frame(cursor_, series_);
        ++cursor_;
        return r;
    }
    void request_stop() noexcept override {}
    bool is_live() const noexcept override { return false; }
    fs::SourceStats stats() const noexcept override { return {}; }

private:
    FakeSpec spec_;
    std::shared_ptr<fs::SeriesInfo> series_;
    std::uint64_t cursor_ = 0;
    bool opened_ = false;
};

// Tras sync_inner(n), el fotograma leído tiene que ser el n; si no, Fatal con el motivo.
void test_inner_desync_is_fatal()
{
    IncidentSource src(std::make_unique<SkewedSource>(), IncidentConfig{});
    CHECK(src.open().ok);
    const fs::ReadResult r = src.read(milliseconds(0));
    CHECK(r.status == fs::ReadStatus::Fatal && r.index == 0);
    CHECK(r.message.find("desincronizada") != std::string::npos && r.message.find("esperaba el fotograma 0") != std::string::npos);
}

int main()
{
    test_inner_desync_is_fatal();
    test_each_kind();
    test_target_lost_failures();
    test_precedence();
    test_deterministic_and_skip();
    test_lap_position();
    test_stall_with_manual_clock();
    test_stall_stop();
    test_manual_injection();
    test_misc();
    std::printf("UT_IncidentSource: OK\n");
    return 0;
}
