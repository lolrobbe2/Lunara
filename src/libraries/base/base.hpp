
#pragma once

#include <runtime/closure.hpp>

#include <span>
#include <vector>

namespace lunara::libraries {
class LibraryContext;

namespace internal {
class BaseLibrary final
{
public:
    static void install(LibraryContext& context);

private:
    [[nodiscard]] static std::vector<runtime::Value> getType(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> toString(const LibraryContext& context,
                                                              std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> toNumber(const LibraryContext& context,
                                                              std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    assertValue(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    raiseError(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    loadFromString(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> loadFile(const LibraryContext& context,
                                                              std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> doFile(const LibraryContext&           context,
                                                            std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> select(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> rawEqual(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> rawGet(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> rawSet(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    rawLength(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    getMetatable(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    setMetatable(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> next(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> pairs(const LibraryContext& context,
                                                           const runtime::Value& nextFunction,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> ipairs(const LibraryContext&           context,
                                                            std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    ipairsIterator(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    protectedCall(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    protectedCallWithHandler(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> print(const LibraryContext&           context,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    collectGarbage(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> warn(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> unpack(const LibraryContext&           context,
                                                            std::span<const runtime::Value> args);
};
} // namespace internal

void installBaseLibrary(LibraryContext& context);
} // namespace lunara::libraries
