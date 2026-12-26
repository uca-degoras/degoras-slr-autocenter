// Barrera de excepciones y fallos fatales (arquitectura.md §7): ninguna excepción sale del hilo de procesado; la sesión
// acaba Failed con aviso, sin cerrar el proceso. Si el proceso se cerrara, este ejecutable no llegaría al final.

// C++ INCLUDES
#include <cstdio>
#include <stdexcept>

// PROJECT INCLUDES
#include "session_support.hpp"

using namespace pt;

namespace
{

/// Sumidero que lanza a partir del resultado `throw_from` (simula una GUI o una CLI con un fallo propio).
class ThrowingSink final : public core::ResultSink
{
public:
    explicit ThrowingSink(std::size_t throw_from, bool throw_unknown = false) : throw_from_(throw_from), unknown_(throw_unknown) {}
    void push(std::shared_ptr<const core::FrameOutput> o) override
    {
        if (throw_from_ != ~std::size_t{0} && count_ >= throw_from_ && o->result.session_state == tracking::SessionState::Running)
        {
            ++count_;
            if (unknown_) throw 42;
            throw std::runtime_error("sumidero de prueba: fallo forzado");
        }
        ++count_;
        last = o;
    }
    std::size_t count_ = 0;
    std::shared_ptr<const core::FrameOutput> last;

private:
    std::size_t throw_from_;
    bool unknown_;
};

/// Un detector que lanza no tumba la sesión: el pipeline lo trata como «sin candidata» y sigue (arquitectura.md §5.2).
void test_throwing_detector()
{
    constexpr std::uint64_t kFrames = 50;
    MemConfig m = memory_config(kFrames, series_585());
    m.detector->throw_at = 10;
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(session.state() == tracking::SessionState::Finished && session.failure().empty());
    const auto out = sink->snapshot();
    CHECK(out.size() == kFrames + 1);
    CHECK(has_warning(out[10]->result, "excepción"));
    CHECK(out[11]->result.frame_index == 11 && out[11]->result.session_state == tracking::SessionState::Running);
}

/// Fallo fatal de la fuente: la sesión acaba Failed, con el último resultado entregado y sin excepción.
void test_fatal_source()
{
    auto series = series_585();
    auto src = std::make_unique<ScriptedSource>(series);
    src->ok(0).ok(1).ok(2).fatal();
    MemConfig m = memory_config(1, series);
    m.config.source = std::move(src);
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(session.finished() && session.state() == tracking::SessionState::Failed);
    const auto out = sink->snapshot();
    CHECK(out.size() == 4);
    CHECK(out.back()->result.session_state == tracking::SessionState::Failed && out.back()->result.input_status == tracking::InputStatus::Failed);
    for (std::size_t i = 0; i + 1 < out.size(); ++i) CHECK(out[i]->result.session_state == tracking::SessionState::Running);
}

/// Fuente que no abre: Failed con el motivo en los avisos, sin colgarse.
void test_open_failure()
{
    auto series = series_585();
    auto src = std::make_unique<ScriptedSource>(series);
    src->refuse_open_ = true;
    const ScriptedSource* raw = src.get();
    MemConfig m = memory_config(1, series);
    m.config.source = std::move(src);
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(m.config), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(session.state() == tracking::SessionState::Failed);
    CHECK(!sink->snapshot().empty() && has_warning(sink->snapshot().back()->result, "apertura"));
    CHECK(raw->opens == 1);   // `run()` abre; el primer `step()` publica el Fatal sin volver a abrir
}

/// Un sumidero que lanza es una excepción que escapa del paso: la barrera la recoge, la sesión queda Failed con aviso y
/// se avisa por el propio sumidero si aún acepta resultados.
void test_throwing_sink()
{
    for (const bool unknown : {false, true})
    {
        MemConfig m = memory_config(100, series_585());
        auto sink = std::make_shared<ThrowingSink>(5, unknown);
        core::Session session(std::move(m.config), sink);
        CHECK(session.start() && session.wait_finished(milliseconds(10000)));
        session.join();
        CHECK(session.state() == tracking::SessionState::Failed);
        CHECK(!session.failure().empty());
        CHECK(session.failure().find(unknown ? "desconocida" : "sumidero de prueba") != std::string::npos);
        // El procesado no siguió tras el fallo: los fotogramas 0..5 y el aviso final.
        CHECK(sink->count_ <= 8);
        CHECK(sink->last && sink->last->result.session_state == tracking::SessionState::Failed);
        CHECK(has_warning(sink->last->result, "excepción"));
    }
}

/// Un sumidero que lanza siempre (incluido el aviso final) tampoco cierra el proceso.
void test_always_throwing_sink()
{
    MemConfig m = memory_config(10, series_585());
    auto sink = std::make_shared<core::CallbackSink>([](std::shared_ptr<const core::FrameOutput>) { throw std::runtime_error("siempre"); });
    core::Session session(std::move(m.config), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(session.state() == tracking::SessionState::Failed && session.failure().find("siempre") != std::string::npos);
}

/// Configuración incompleta: sin fuente ni detector la sesión no se cae.
void test_incomplete_config()
{
    core::PipelineConfig cfg;   // sin fuente, sin detector, sin calibración
    auto sink = std::make_shared<core::CollectingSink>();
    core::Session session(std::move(cfg), sink);
    CHECK(session.start() && session.wait_finished(milliseconds(10000)));
    session.join();
    CHECK(session.state() == tracking::SessionState::Failed);
}

}   // namespace

int main()
{
    test_throwing_detector();
    test_fatal_source();
    test_open_failure();
    test_throwing_sink();
    test_always_throwing_sink();
    test_incomplete_config();
    std::puts("IT_SessionFaults: OK");
    return 0;
}
