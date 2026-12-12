
#pragma once

#include <runtime/closure.hpp>

#include <memory>
#include <span>
#include <vector>

namespace lunara::libraries {
class LibraryContext;

namespace internal {
class IoLibrary final
{
public:
    static void install(LibraryContext& context);

private:
    struct InputState;
    struct FileLinesState;

    static void destroyFileResource(void* data);

    [[nodiscard]] static std::vector<runtime::Value>
    fileClose(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    fileFlush(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    fileWrite(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> fileRead(const LibraryContext& context,
                                                              std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> fileSeek(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    fileLines(const LibraryContext& context, std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> open(const LibraryContext&    context,
                                                          const runtime::TablePtr& fileMetatable,
                                                          std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> lines(const LibraryContext&    context,
                                                           const runtime::TablePtr& fileMetatable,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value>
    inputLinesIterator(const std::shared_ptr<InputState>& state,
                       std::span<const runtime::Value>    args);

    [[nodiscard]] static std::vector<runtime::Value>
    fileLinesIterator(const std::shared_ptr<FileLinesState>& state,
                      std::span<const runtime::Value>        args);

    [[nodiscard]] static std::vector<runtime::Value> type(std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> write(const LibraryContext&           context,
                                                           std::span<const runtime::Value> args);

    [[nodiscard]] static std::vector<runtime::Value> read(const LibraryContext&           context,
                                                          std::span<const runtime::Value> args);
};
} // namespace internal

void installIoLibrary(LibraryContext& context);
} // namespace lunara::libraries
