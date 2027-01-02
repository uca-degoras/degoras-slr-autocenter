/// @file result_sink.cpp
/// Sumideros de resultados (arquitectura.md §6.2).

// PROJECT INCLUDES
#include "degoras/core/result_sink.hpp"

// NAMESPACES
namespace degoras::core
{

void LatestSink::push(std::shared_ptr<const FrameOutput> output)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (fresh_) overwritten_.fetch_add(1);   // el consumidor no llegó a tomar el anterior
        slot_ = std::move(output);
        fresh_ = true;
        pushed_.fetch_add(1);
    }
    cv_.notify_one();
    if (notify_)
    {
        try { notify_(); } catch (...) {}   // el aviso nunca puede romper el procesado
    }
}

std::shared_ptr<const FrameOutput> LatestSink::take()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!fresh_) return nullptr;
    fresh_ = false;
    return slot_;
}

std::shared_ptr<const FrameOutput> LatestSink::latest() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return slot_;
}

std::shared_ptr<const FrameOutput> LatestSink::wait_take(std::chrono::milliseconds timeout)
{
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_for(lock, timeout, [this] { return fresh_; })) return nullptr;
    fresh_ = false;
    return slot_;
}

void CollectingSink::push(std::shared_ptr<const FrameOutput> output)
{
    std::lock_guard<std::mutex> lock(mutex_);
    items_.push_back(std::move(output));
}

std::size_t CollectingSink::size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return items_.size();
}

std::vector<std::shared_ptr<const FrameOutput>> CollectingSink::snapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return items_;
}

}   // namespace degoras::core
