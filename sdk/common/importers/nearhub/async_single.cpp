#include "async_single.hpp"
#include "nearhub_legacy.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace canvas::sdk::nearhub {
struct AsyncSingle::Shared final {
    enum class Job { none, append, beginSource, appendSource, endSource, finish, once } job = Job::none;
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic_bool cancelled = false;
    std::atomic_size_t processedRows = 0;
    std::atomic<Stage> stage = Stage::scanning;
    bool active = false;
    std::vector<std::uint8_t> input;
    std::string font;
    std::optional<Result> result;
};
AsyncSingle::AsyncSingle(std::string font, std::string temporaryRoot) : shared_(std::make_shared<Shared>()) {
    shared_->font = std::move(font);
    std::thread([state = shared_, root = std::move(temporaryRoot)] {
        const auto publish = [&](Result result) {
            std::unique_lock lock(state->mutex);
            state->cv.wait(lock, [&] { return state->cancelled.load() || !state->result; });
            if (state->cancelled.load()) return false;
            state->result = std::move(result);
            return true;
        };
        std::unique_ptr<PagedInput> collector;
        try { collector = std::make_unique<PagedInput>(4 * 1024 * 1024, 128 * 1024 * 1024, std::move(root)); }
        catch (...) { (void)publish({Result::Kind::failed, 0, 0, "INTERNAL_FAILURE", nullptr}); return; }
        for (;;) {
            Shared::Job job;
            std::vector<std::uint8_t> input;
            {
                std::unique_lock lock(state->mutex);
                state->cv.wait(lock, [&] { return state->cancelled.load() || state->job != Shared::Job::none; });
                if (state->cancelled.load()) return;
                job = std::exchange(state->job, Shared::Job::none);
                input = std::move(state->input);
            }
            Result result;
            try {
                if (job == Shared::Job::append || job == Shared::Job::beginSource ||
                    job == Shared::Job::appendSource || job == Shared::Job::endSource) {
                    state->stage.store(Stage::scanning, std::memory_order_relaxed);
                    if (job == Shared::Job::beginSource) collector->beginSource();
                    else if (job == Shared::Job::endSource) collector->endSource();
                    else if (job == Shared::Job::appendSource)
                        collector->appendSource(std::string_view(reinterpret_cast<const char*>(input.data()), input.size()),
                                                &state->cancelled, &state->processedRows);
                    else collector->append(std::string_view(reinterpret_cast<const char*>(input.data()), input.size()),
                                           &state->cancelled, &state->processedRows);
                    result = {Result::Kind::append, collector->rows(), collector->inputBytes(), {}, nullptr};
                } else {
                    if (job == Shared::Job::once) {
                        state->stage.store(Stage::scanning, std::memory_order_relaxed);
                        collector->append(std::string_view(reinterpret_cast<const char*>(input.data()), input.size()),
                                          &state->cancelled, &state->processedRows);
                    }
                    state->stage.store(Stage::planning, std::memory_order_relaxed);
                    auto report = collector->prepare(&state->cancelled);
                    state->stage.store(Stage::emitting, std::memory_order_relaxed);
                    auto encoded = nlohmann::json::parse(encodeCommands(report, state->font));
                    encoded["report"]["converted"] = collector->converted();
                    encoded["targets"] = collector->targetIds();
                    if (!publish({Result::Kind::report, collector->rows(), collector->inputBytes(), {},
                                  std::move(encoded)})) return;
                    Plan chunk;
                    EmitPhase phase = EmitPhase::all;
                    while (collector->next(chunk, phase, &state->cancelled)) {
                        auto commands = nlohmann::json::parse(encodeCommands(chunk, state->font, phase,
                                                                             &state->cancelled));
                        if (!publish({Result::Kind::chunk, 0, 0, {}, std::move(commands)})) return;
                    }
                    collector->closeStorage();
                    result = {Result::Kind::done, 0, 0, {}, nullptr};
                }
            } catch (const std::invalid_argument& error) {
                result = {Result::Kind::failed, 0, 0, error.what(), nullptr};
            } catch (...) {
                result = {Result::Kind::failed, 0, 0, "INTERNAL_FAILURE", nullptr};
            }
            if (!publish(std::move(result))) return;
        }
    }).detach();
}
AsyncSingle::~AsyncSingle() { cancel(); }
bool AsyncSingle::append(std::vector<std::uint8_t> bytes) {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true;
    shared_->input = std::move(bytes);
    shared_->job = Shared::Job::append;
    shared_->cv.notify_one();
    return true;
}
bool AsyncSingle::beginSource() {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true; shared_->job = Shared::Job::beginSource; shared_->cv.notify_one(); return true;
}
bool AsyncSingle::appendSource(std::vector<std::uint8_t> bytes) {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true; shared_->input = std::move(bytes); shared_->job = Shared::Job::appendSource;
    shared_->cv.notify_one(); return true;
}
bool AsyncSingle::endSource() {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true; shared_->job = Shared::Job::endSource; shared_->cv.notify_one(); return true;
}
bool AsyncSingle::finish() {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true;
    shared_->job = Shared::Job::finish;
    shared_->cv.notify_one();
    return true;
}
bool AsyncSingle::once(std::vector<std::uint8_t> bytes) {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    if (shared_->cancelled.load() || shared_->active || shared_->result || shared_->job != Shared::Job::none) return false;
    shared_->active = true;
    shared_->input = std::move(bytes);
    shared_->job = Shared::Job::once;
    shared_->cv.notify_one();
    return true;
}
std::optional<AsyncSingle::Result> AsyncSingle::take() {
    if (!shared_) return {};
    std::lock_guard lock(shared_->mutex);
    if (!shared_->result) return {};
    auto result = std::move(shared_->result);
    shared_->result.reset();
    if (result->kind == Result::Kind::append || result->kind == Result::Kind::plan ||
        result->kind == Result::Kind::done || result->kind == Result::Kind::failed)
        shared_->active = false;
    shared_->cv.notify_one();
    return result;
}
bool AsyncSingle::busy() const {
    if (!shared_) return false;
    std::lock_guard lock(shared_->mutex);
    return shared_->active;
}
std::size_t AsyncSingle::processedRows() const noexcept {
    return shared_ ? shared_->processedRows.load(std::memory_order_relaxed) : 0;
}
AsyncSingle::Stage AsyncSingle::stage() const noexcept {
    return shared_ ? shared_->stage.load(std::memory_order_relaxed) : Stage::scanning;
}
void AsyncSingle::cancel() noexcept {
    if (!shared_) return;
    shared_->cancelled.store(true);
    shared_->cv.notify_all();
    shared_.reset();
}
}
