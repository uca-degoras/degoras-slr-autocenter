// Utilidades de las pruebas del pipeline: una fuente guionizada (con Corrupt, Timeout, saltos de índice, EndOfSource y
// Fatal, que MemoryFrameSource no puede dar), fotogramas sintéticos y la calibración real de config/calibration.json.

#pragma once

// C++ INCLUDES
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

// PROJECT INCLUDES
#include "check.h"
#include "degoras/calibration/bind.hpp"
#include "degoras/core/pipeline.hpp"
#include "degoras/core/scripted_detector.hpp"
#include "degoras/mount_signal/mount_signal.hpp"
#include "degoras/result/serialize.hpp"

namespace pt
{

using namespace degoras;
using frame_source::ReadStatus;
using tracking::TrackState;
namespace fs = frame_source;

constexpr std::uint8_t kSignal = static_cast<std::uint8_t>(tracking::UnstableCause::MountSignal);
constexpr std::uint8_t kSettling = static_cast<std::uint8_t>(tracking::UnstableCause::Settling);
constexpr std::uint8_t kJump = static_cast<std::uint8_t>(tracking::UnstableCause::Jump);

/// 2026-10-28T19:18:00Z; el fotograma k llega 250 ms después del k − 1 (contexto §3: 0,24–0,285 s).
inline fs::TimePoint t0() { return fs::TimePoint(std::chrono::seconds(1793215080)); }
inline fs::FrameTime time_of(std::uint64_t k)
{
    fs::FrameTime t;
    t.utc = t0() + std::chrono::duration_cast<fs::TimePoint::duration>(std::chrono::milliseconds(250 * k));
    t.quality = fs::TimeQuality::Measured;
    return t;
}

inline std::shared_ptr<fs::SeriesInfo> make_series(const std::string& camera, int w, int h,
                                                   fs::PixelFormat pattern = fs::PixelFormat::Mono)
{
    auto s = std::make_shared<fs::SeriesInfo>();
    s->source_name = "memoria";
    s->camera_id = camera;
    s->width = w;
    s->height = h;
    s->sensor_pattern = pattern;
    s->colour_format = "RAW8";
    s->frame_period = std::chrono::duration_cast<fs::Nanos>(std::chrono::milliseconds(250));
    return s;
}

inline std::shared_ptr<fs::SeriesInfo> series_585() { return make_series("ASI585MC", 3840, 2160, fs::PixelFormat::BayerRGGB); }
inline std::shared_ptr<fs::SeriesInfo> series_unknown() { return make_series("CAMARA_SIN_CALIBRAR", 1000, 800); }

inline std::shared_ptr<const fs::Frame> make_frame(std::uint64_t k, const std::shared_ptr<const fs::SeriesInfo>& series)
{
    auto f = std::make_shared<fs::Frame>();
    f->index = k;
    f->series = series;
    f->time = time_of(k);
    return f;
}

/// Fuente guionizada: devuelve, en orden, lo que se le diga. Cuando se acaba el guion, EndOfSource (idempotente).
class ScriptedSource final : public fs::FrameSource
{
public:
    explicit ScriptedSource(std::shared_ptr<const fs::SeriesInfo> series) : series_(std::move(series)) {}

    ScriptedSource& ok(std::uint64_t k) { return add(ReadStatus::Ok, k, make_frame(k, series_)); }
    ScriptedSource& ok_with(std::uint64_t k, std::shared_ptr<const fs::SeriesInfo> other)
    {
        return add(ReadStatus::Ok, k, make_frame(k, std::move(other)));
    }
    ScriptedSource& corrupt(std::uint64_t k) { return add(ReadStatus::Corrupt, k, nullptr); }
    ScriptedSource& timeout() { return add(ReadStatus::Timeout, 0, nullptr); }
    ScriptedSource& fatal() { return add(ReadStatus::Fatal, 0, nullptr); }
    ScriptedSource& warn_last(const std::string& w) { items_.back().warnings.push_back(w); return *this; }

    fs::OpenResult open() noexcept override
    {
        cursor_ = 0;
        opened_ = !refuse_open_;
        ++opens;
        return opened_ ? fs::OpenResult{true, "", {}} : fs::OpenResult{false, "apertura rechazada (prueba)", {}};
    }
    void close() noexcept override { opened_ = false; }
    std::shared_ptr<const fs::SeriesInfo> series_info() const noexcept override { return opened_ ? series_ : nullptr; }
    fs::ReadResult read(std::chrono::milliseconds) noexcept override
    {
        fs::ReadResult r;
        if (!opened_) return r;   // Fatal por defecto
        if (stop_) { r.status = ReadStatus::EndOfSource; return r; }
        if (cursor_ >= items_.size()) { r.status = ReadStatus::EndOfSource; return r; }
        const Item& it = items_[cursor_++];
        r.status = it.status;
        r.index = it.index;
        r.frame = it.frame;
        r.warnings = it.warnings;
        if (it.status == ReadStatus::Corrupt) r.message = "PNG corrupto (prueba)";
        return r;
    }
    void request_stop() noexcept override { stop_ = true; }
    bool is_live() const noexcept override { return false; }
    fs::SourceStats stats() const noexcept override { return {}; }

    bool refuse_open_ = false;
    int opens = 0;

private:
    struct Item
    {
        ReadStatus status;
        std::uint64_t index;
        std::shared_ptr<const fs::Frame> frame;
        std::vector<std::string> warnings;
    };
    ScriptedSource& add(ReadStatus s, std::uint64_t k, std::shared_ptr<const fs::Frame> f)
    {
        items_.push_back(Item{s, k, std::move(f), {}});
        return *this;
    }
    std::shared_ptr<const fs::SeriesInfo> series_;
    std::vector<Item> items_;
    std::size_t cursor_ = 0;
    bool opened_ = false;
    bool stop_ = false;
};

inline calibration::CalibrationSet load_calibration()
{
    calibration::LoadResult lr = calibration::CalibrationSet::load_file(CALIBRATION_JSON_PATH);
    CHECK(lr.set.has_value());
    return *lr.set;
}

/// Parámetros de las pruebas: M = 3, N = 4, S = 3, holdoff = 2, timeout de inestabilidad = 12, G = 2, J = 5″.
inline tracking::Params test_params()
{
    tracking::Params p = tracking::Params::defaults(tracking::Mode::Stars);
    p.confirm_frames = 3;
    p.lose_frames = 4;
    p.settle_frames = 3;
    p.post_signal_holdoff_frames = 2;
    p.unstable_timeout_frames = 12;
    return p;
}

/// Banco: la fuente y el detector se conservan como punteros no propietarios para que la prueba los manipule.
struct Bench
{
    core::PipelineConfig config;
    ScriptedSource* source = nullptr;
    core::ScriptedDetector* detector = nullptr;
    std::unique_ptr<core::Pipeline> pipeline;

    explicit Bench(std::shared_ptr<const fs::SeriesInfo> series, bool with_calibration = true)
    {
        auto src = std::make_unique<ScriptedSource>(std::move(series));
        auto det = std::make_unique<core::ScriptedDetector>();
        source = src.get();
        detector = det.get();
        config.source = std::move(src);
        config.detector = std::move(det);
        if (with_calibration) config.calibration = load_calibration();
        config.params = test_params();
    }
    core::Pipeline& start()
    {
        pipeline = std::make_unique<core::Pipeline>(std::move(config));
        return *pipeline;
    }
};

/// Comprueba lo que debe cumplir CUALQUIER resultado (invariantes de contrato_salida.md y de estados.md §7.3): vector
/// ausente solo sin valor previo, Fresh solo en Tracking con edad 0, nada de no finitos, JSON serializable.
struct ResultChecker
{
    bool had_vector = false;
    void check(const result::FrameResult& r)
    {
        if (r.vector)
        {
            had_vector = true;
            const auto& v = *r.vector;
            if (v.freshness == tracking::Freshness::Fresh) CHECK(r.track_state == TrackState::Tracking && v.age_frames == 0);
            CHECK(std::isfinite(v.dx_px) && std::isfinite(v.dy_px) && std::isfinite(v.centroid_x_px));
            for (const auto& o : {v.dAzCosEl_arcsec, v.dEl_arcsec, v.dAz_arcsec})
                if (o) CHECK(std::isfinite(*o));
        }
        else CHECK(!had_vector);
        if (r.track_state == TrackState::Searching && !had_vector) CHECK(!r.vector);
        if (r.jump_check == tracking::JumpCheck::Disabled) CHECK(!r.warnings.empty());
        const std::string j = result::to_json(r);
        CHECK(!j.empty() && j.front() == '{' && j.back() == '}' && j.find("serialization_failed") == std::string::npos);
        CHECK(j.find(":nan") == std::string::npos && j.find(":inf") == std::string::npos && j.find(":-inf") == std::string::npos);
    }
};

inline bool has_warning(const result::FrameResult& r, const std::string& part)
{
    for (const auto& w : r.warnings)
        if (w.find(part) != std::string::npos) return true;
    return false;
}

}   // namespace pt
