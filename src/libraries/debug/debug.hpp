
#pragma once

#include <runtime/closure.hpp>

#include <span>
#include <vector>

namespace lunara::libraries {
class LibraryContext;

namespace internal {
class DebugLibrary final
{
public:
    static void install(LibraryContext& context);

private:
    [[nodiscard]] static runtime::TablePtr getRawMetatable(const LibraryContext& context,
                                                           const runtime::Value& value);

    [[nodiscard]] static bool installRawMetatable(const LibraryContext& context,
                                                  const runtime::Value& value,
                                                  runtime::TablePtr     metatable);

    [[nodiscard]] static std::vector<runtime::Value>
    getMetatable(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    setMetatable(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    traceback(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    getRegistry(const runtime::TablePtr& registry, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> getInfo(const LibraryContext& context,
                                                             std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    getUserValue(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    setUserValue(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    getIUserValue(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    setIUserValue(std::span<const runtime::Value> args);
};
} // namespace internal

void installDebugLibrary(LibraryContext& context);
} // namespace lunara::libraries
