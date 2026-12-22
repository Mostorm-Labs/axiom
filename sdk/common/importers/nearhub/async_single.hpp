#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <cstdint>
#include <vector>
#include <nlohmann/json.hpp>

namespace canvas::sdk::nearhub {
// Native-only single-slot worker. Its detached state never points to a Runtime
// or Session. Cancellation invalidates the result and releases it on exit.
class AsyncSingle final {
  public:
    enum class Stage { scanning, planning, emitting };
    struct Result final {
      enum class Kind { append, plan, report, chunk, done, failed } kind = Kind::failed;
      std::size_t rows = 0, bytes = 0;
      std::string payload;
      nlohmann::json plan = nullptr;
    };
    explicit AsyncSingle(std::string font, std::string temporaryRoot = {});
    ~AsyncSingle();
    AsyncSingle(const AsyncSingle&) = delete;
    AsyncSingle& operator=(const AsyncSingle&) = delete;
    bool append(std::vector<std::uint8_t> bytes);
    bool beginSource();
    bool appendSource(std::vector<std::uint8_t> bytes);
    bool endSource();
    bool finish();
    bool once(std::vector<std::uint8_t> bytes);
    std::optional<Result> take();
    bool busy() const;
    std::size_t processedRows() const noexcept;
    Stage stage() const noexcept;
    void cancel() noexcept;
  private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};
}
