
#pragma once

#include <runtime/closure.hpp>

#include <memory>
#include <random>
#include <span>
#include <vector>

namespace lunara::libraries {
class LibraryContext;

namespace internal {
class MathLibrary final
{
public:
    static void install(LibraryContext& context);

private:
    using UnaryOperation = double (*)(double);

    static void addUnary(LibraryContext& context, const runtime::TablePtr& library,
                         std::string name, UnaryOperation operation);

    [[nodiscard]] static std::int64_t absoluteInteger(std::int64_t value);

    [[nodiscard]] static double degrees(double value);
    [[nodiscard]] static double radians(double value);

    [[nodiscard]] static std::vector<runtime::Value> unary(const LibraryContext& context,
                                                           UnaryOperation        operation,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> abs(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> atan(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> atan2(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> ceil(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> floor(const LibraryContext&           context,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> fmod(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> modf(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> log(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> max(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> min(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    random(const std::shared_ptr<std::mt19937_64>& rng, const LibraryContext& context,
           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    randomseed(const std::shared_ptr<std::mt19937_64>& rng, const LibraryContext& context,
               std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> mod(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> pow(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> frexp(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> ldexp(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    toInteger(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> type(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> ult(const LibraryContext&           context,
                                                         std::span<const runtime::Value> args);
};
} // namespace internal

void installMathLibrary(LibraryContext& context);
} // namespace lunara::libraries
