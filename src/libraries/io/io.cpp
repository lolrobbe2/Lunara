
#include <libraries/io/io.hpp>
#include <libraries/library_internal.hpp>

#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <utility>

namespace lunara::libraries::internal {
namespace detail = ::lunara::libraries::detail;

namespace {
using runtime::Value;

struct FileResource final
{
    std::fstream          stream;
    std::filesystem::path path;
    bool                  readable = false;
    bool                  writable = false;
    bool                  closed   = false;

    void close() noexcept
    {
        if (!closed) {
            stream.close();
            closed = true;
        }
    }
};

[[nodiscard]] FileResource& fileResource(const Value& value, std::string_view function)
{
    const runtime::UserdataPtr userdata = value.asUserdata();

    if (!userdata || userdata->typeName() != "lunara.file*" || userdata->data() == nullptr) {
        throw std::runtime_error(std::string(function) + ": file handle expected");
    }

    FileResource& file = *static_cast<FileResource*>(userdata->data());

    if (file.closed) {
        throw std::runtime_error(std::string(function) + ": attempt to use a closed file");
    }

    return file;
}

[[nodiscard]] bool pathWithin(const std::filesystem::path& root,
                              const std::filesystem::path& candidate)
{
    auto rootIterator      = root.begin();
    auto candidateIterator = candidate.begin();

    for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator) {
        if (candidateIterator == candidate.end() || *rootIterator != *candidateIterator) {
            return false;
        }
    }

    return true;
}

[[nodiscard]] std::filesystem::path sandboxPath(const StandardLibraryOptions& options,
                                                std::string_view              requested)
{
    std::error_code error;

    const std::filesystem::path root = std::filesystem::weakly_canonical(options.fileRoot, error);

    if (error) {
        throw std::runtime_error("I/O: cannot resolve configured file root");
    }

    std::filesystem::path candidate(requested);

    if (candidate.is_relative()) {
        candidate = root / candidate;
    }

    candidate = candidate.lexically_normal();

    const std::filesystem::path canonicalCandidate =
        std::filesystem::weakly_canonical(candidate, error);

    if (error || !pathWithin(root, canonicalCandidate)) {
        throw std::runtime_error("I/O: path escapes the configured file root");
    }

    return canonicalCandidate;
}

[[nodiscard]] std::ios::openmode fileMode(std::string_view mode, bool& readable, bool& writable)
{
    std::ios::openmode result = std::ios::openmode{};

    std::string base(mode);

    const std::size_t binaryPosition = base.find('b');

    if (binaryPosition != std::string::npos) {
        result |= std::ios::binary;
        base.erase(binaryPosition, 1U);
    }

    if (base == "r") {
        readable = true;
        writable = false;
        result |= std::ios::in;
    } else if (base == "r+") {
        readable = true;
        writable = true;
        result |= std::ios::in | std::ios::out;
    } else if (base == "w") {
        readable = false;
        writable = true;
        result |= std::ios::out | std::ios::trunc;
    } else if (base == "w+") {
        readable = true;
        writable = true;
        result |= std::ios::in | std::ios::out | std::ios::trunc;
    } else if (base == "a") {
        readable = false;
        writable = true;
        result |= std::ios::out | std::ios::app;
    } else if (base == "a+") {
        readable = true;
        writable = true;
        result |= std::ios::in | std::ios::out | std::ios::app;
    } else {
        throw std::runtime_error("io.open: invalid mode");
    }

    return result;
}
} // namespace

// -------------------------------------------------------------------------
// Iterator state
// -------------------------------------------------------------------------

struct IoLibrary::InputState final
{
    decltype(std::declval<StandardLibraryOptions>().input) input;
};

struct IoLibrary::FileLinesState final
{
    runtime::Value fileValue;
    bool           finished   = false;
    bool           closeOnEnd = false;
};

// -------------------------------------------------------------------------
// Installation
// -------------------------------------------------------------------------

void IoLibrary::install(LibraryContext& context)
{
    runtime::TablePtr library     = context.createTable();
    runtime::TablePtr fileMethods = context.createTable();

    const runtime::NativeCallback close = &IoLibrary::fileClose;

    context.addFunction(fileMethods, "close", close);

    context.addFunction(fileMethods, "flush", &IoLibrary::fileFlush);

    context.addFunction(fileMethods, "write", std::bind_front(&IoLibrary::fileWrite, context));

    context.addFunction(fileMethods, "read", std::bind_front(&IoLibrary::fileRead, context));

    context.addFunction(fileMethods, "seek", &IoLibrary::fileSeek);

    context.addFunction(fileMethods, "lines", std::bind_front(&IoLibrary::fileLines, context));

    runtime::TablePtr fileMetatable = context.createTable();

    (void)fileMetatable->rawSet(runtime::Value("__index"), runtime::Value(fileMethods));

    const runtime::Value closeFunction = context.makeFunction("file.__gc", close);

    (void)fileMetatable->rawSet(runtime::Value("__gc"), closeFunction);

    (void)fileMetatable->rawSet(runtime::Value("__close"), closeFunction);

    context.addFunction(library, "open", std::bind_front(&IoLibrary::open, context, fileMetatable),
                        runtime::LuaVersion::Lua50);

    context.addFunction(library, "lines",
                        std::bind_front(&IoLibrary::lines, context, fileMetatable));

    context.addFunction(library, "type", &IoLibrary::type);

    context.addFunction(library, "write", std::bind_front(&IoLibrary::write, context));

    context.addFunction(library, "read", std::bind_front(&IoLibrary::read, context));

    context.installModule("io", library);
}

// -------------------------------------------------------------------------
// Userdata destruction
// -------------------------------------------------------------------------

void IoLibrary::destroyFileResource(void* data)
{
    if (data != nullptr) {
        static_cast<FileResource*>(data)->~FileResource();
    }
}

// -------------------------------------------------------------------------
// File close
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileClose(std::span<const runtime::Value> args)
{
    const runtime::UserdataPtr userdata = detail::argument(args, 0, "file.close").asUserdata();

    if (!userdata || userdata->typeName() != "lunara.file*") {
        return {runtime::Value::nil(), runtime::Value("file handle expected")};
    }

    auto* file = static_cast<FileResource*>(userdata->data());

    if (file == nullptr || file->closed) {
        return {runtime::Value::nil(), runtime::Value("file is already closed")};
    }

    file->close();

    return {runtime::Value(true)};
}

// -------------------------------------------------------------------------
// File flush
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileFlush(std::span<const runtime::Value> args)
{
    FileResource& file = fileResource(detail::argument(args, 0, "file.flush"), "file.flush");

    if (!file.writable) {
        throw std::runtime_error("file.flush: file is not writable");
    }

    file.stream.flush();

    if (!file.stream) {
        return {runtime::Value::nil(), runtime::Value("write failed")};
    }

    return {runtime::Value(true)};
}

// -------------------------------------------------------------------------
// File write
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileWrite(const LibraryContext&           context,
                                                 std::span<const runtime::Value> args)
{
    FileResource& file = fileResource(detail::argument(args, 0, "file.write"), "file.write");

    if (!file.writable) {
        throw std::runtime_error("file.write: file is not writable");
    }

    for (std::size_t index = 1U; index < args.size(); ++index) {
        if (!args[index].isString() && !args[index].isNumber()) {
            throw std::runtime_error("file.write: string or number expected");
        }

        file.stream << detail::valueString(args[index], context.version());
    }

    if (!file.stream) {
        return {runtime::Value::nil(), runtime::Value("write failed")};
    }

    return {args[0]};
}

// -------------------------------------------------------------------------
// File read
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileRead(const LibraryContext&           context,
                                                std::span<const runtime::Value> args)
{
    FileResource& file = fileResource(detail::argument(args, 0, "file.read"), "file.read");

    if (!file.readable) {
        throw std::runtime_error("file.read: file is not readable");
    }

    std::vector<runtime::Value> results;

    const std::size_t formatStart = 1U;

    const std::size_t formatCount = args.size() > formatStart ? args.size() - formatStart : 1U;

    for (std::size_t formatIndex = 0; formatIndex < formatCount; ++formatIndex) {
        const runtime::Value formatValue = args.size() > formatStart + formatIndex
                                               ? args[formatStart + formatIndex]
                                               : runtime::Value("*l");

        std::string format;

        if (formatValue.isNumber()) {
            const std::int64_t count =
                detail::requireInteger(std::span<const runtime::Value>(&formatValue, 1U), 0,
                                       context.version(), "file.read");

            if (count < 0 || count > 16'777'216) {
                throw std::runtime_error("file.read: invalid byte count");
            }

            std::string bytes(static_cast<std::size_t>(count), '\0');

            file.stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));

            bytes.resize(static_cast<std::size_t>(file.stream.gcount()));

            if (bytes.empty() && file.stream.eof()) {
                results.emplace_back(runtime::Value::nil());
            } else {
                results.emplace_back(std::move(bytes));
            }
        } else {
            format = detail::requireString(std::span<const runtime::Value>(&formatValue, 1U), 0,
                                           "file.read");

            if (format == "*a") {
                std::ostringstream stream;
                stream << file.stream.rdbuf();

                std::string contents = stream.str();

                detail::checkResultSize(contents.size(), context.options(), "file.read");

                results.emplace_back(std::move(contents));
            } else if (format == "*l" || format == "*L") {
                std::string line;

                if (std::getline(file.stream, line)) {
                    if (format == "*L") {
                        line.push_back('\n');
                    }

                    results.emplace_back(std::move(line));
                } else {
                    results.emplace_back(runtime::Value::nil());
                }
            } else if (format == "*n") {
                double number = 0.0;

                if (file.stream >> number) {
                    results.emplace_back(runtime::Value(number));
                } else {
                    results.emplace_back(runtime::Value::nil());
                }
            } else {
                throw std::runtime_error("file.read: unsupported read format");
            }
        }

        if (!results.empty() && results.back().isNil()) {
            break;
        }
    }

    return results;
}

// -------------------------------------------------------------------------
// File seek
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileSeek(std::span<const runtime::Value> args)
{
    FileResource& file = fileResource(detail::argument(args, 0, "file.seek"), "file.seek");

    const std::string whence =
        args.size() > 1U ? detail::requireString(args, 1, "file.seek") : "cur";

    const std::int64_t offset =
        args.size() > 2U ? detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "file.seek")
                         : 0;

    std::ios::seekdir direction = std::ios::cur;

    if (whence == "set") {
        direction = std::ios::beg;
    } else if (whence == "end") {
        direction = std::ios::end;
    } else if (whence != "cur") {
        throw std::runtime_error("file.seek: invalid option");
    }

    file.stream.clear();

    file.stream.seekg(static_cast<std::streamoff>(offset), direction);

    if (file.writable) {
        file.stream.seekp(static_cast<std::streamoff>(offset), direction);
    }

    if (!file.stream) {
        return {runtime::Value::nil(), runtime::Value("seek failed")};
    }

    const std::streampos position = file.stream.tellg();

    return {runtime::Value(static_cast<std::int64_t>(position))};
}

// -------------------------------------------------------------------------
// File lines
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::fileLines(const LibraryContext&           context,
                                                 std::span<const runtime::Value> args)
{
    const runtime::Value fileValue = detail::argument(args, 0, "file.lines");

    (void)fileResource(fileValue, "file.lines");

    auto state = std::make_shared<FileLinesState>();

    state->fileValue = fileValue;

    runtime::Value iterator = context.makeFunction(
        "file.lines iterator", std::bind_front(&IoLibrary::fileLinesIterator, state));

    return {std::move(iterator)};
}

std::vector<runtime::Value>
IoLibrary::fileLinesIterator(const std::shared_ptr<FileLinesState>& state,
                             std::span<const runtime::Value>)
{
    if (state->finished) {
        return {runtime::Value::nil()};
    }

    FileResource& file = fileResource(state->fileValue, "file.lines");

    std::string line;

    if (std::getline(file.stream, line)) {
        return {runtime::Value(std::move(line))};
    }

    if (state->closeOnEnd) {
        file.close();
        state->finished = true;
    }

    return {runtime::Value::nil()};
}

// -------------------------------------------------------------------------
// io.open
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::open(const LibraryContext&           context,
                                            const runtime::TablePtr&        fileMetatable,
                                            std::span<const runtime::Value> args)
{
    const std::string& requested = detail::requireString(args, 0, "io.open");

    const std::string mode =
        args.size() > 1U && !args[1].isNil() ? detail::requireString(args, 1, "io.open") : "r";

    bool readable = false;
    bool writable = false;

    const std::ios::openmode openMode = fileMode(mode, readable, writable);

    if (readable && !context.has(HostCapability::FileRead)) {
        throw std::runtime_error("io.open: host capability FileRead was not granted");
    }

    if (writable && !context.has(HostCapability::FileWrite)) {
        throw std::runtime_error("io.open: host capability FileWrite was not granted");
    }

    const std::filesystem::path path = sandboxPath(context.options(), requested);

    runtime::UserdataPtr userdata =
        context.interpreter().createUserdata(sizeof(FileResource), "lunara.file*");

    auto* resource = new (userdata->data()) FileResource();

    resource->path     = path;
    resource->readable = readable;
    resource->writable = writable;

    resource->stream.open(path, openMode);

    if (!resource->stream) {
        resource->~FileResource();

        return {runtime::Value::nil(), runtime::Value("cannot open file")};
    }

    userdata->setDestructor(&IoLibrary::destroyFileResource);
    userdata->setMetatable(fileMetatable, context.version());

    return {runtime::Value(std::move(userdata))};
}

// -------------------------------------------------------------------------
// io.lines
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::lines(const LibraryContext&           context,
                                             const runtime::TablePtr&        fileMetatable,
                                             std::span<const runtime::Value> args)
{
    if (args.empty() || args[0].isNil()) {
        if (!context.options().input) {
            throw std::runtime_error("io.lines: no input provider was configured");
        }

        auto state = std::make_shared<InputState>();

        state->input = context.options().input;

        runtime::Value iterator = context.makeFunction(
            "io.lines iterator", std::bind_front(&IoLibrary::inputLinesIterator, state));

        return {std::move(iterator)};
    }

    if (!context.has(HostCapability::FileRead)) {
        throw std::runtime_error("io.lines: host capability FileRead was not granted");
    }

    const std::string& requested = detail::requireString(args, 0, "io.lines");

    const std::filesystem::path path = sandboxPath(context.options(), requested);

    runtime::UserdataPtr userdata =
        context.interpreter().createUserdata(sizeof(FileResource), "lunara.file*");

    auto* resource = new (userdata->data()) FileResource();

    resource->path     = path;
    resource->readable = true;

    resource->stream.open(path, std::ios::in);

    if (!resource->stream) {
        resource->~FileResource();

        throw std::runtime_error("io.lines: cannot open file '" + requested + "'");
    }

    userdata->setDestructor(&IoLibrary::destroyFileResource);
    userdata->setMetatable(fileMetatable, context.version());

    auto state = std::make_shared<FileLinesState>();

    state->fileValue  = runtime::Value(userdata);
    state->closeOnEnd = true;

    runtime::Value iterator = context.makeFunction(
        "io.lines iterator", std::bind_front(&IoLibrary::fileLinesIterator, state));

    return {std::move(iterator)};
}

// -------------------------------------------------------------------------
// Input lines iterator
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::inputLinesIterator(const std::shared_ptr<InputState>& state,
                                                          std::span<const runtime::Value>)
{
    const std::optional<std::string> line = state->input();

    return line.has_value() ? std::vector<runtime::Value>{runtime::Value(*line)}
                            : std::vector<runtime::Value>{runtime::Value::nil()};
}

// -------------------------------------------------------------------------
// io.type
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::type(std::span<const runtime::Value> args)
{
    const runtime::UserdataPtr userdata = detail::argument(args, 0, "io.type").asUserdata();

    if (!userdata || userdata->typeName() != "lunara.file*") {
        return {runtime::Value::nil()};
    }

    const auto* file = static_cast<const FileResource*>(userdata->data());

    return {runtime::Value(file == nullptr || file->closed ? "closed file" : "file")};
}

// -------------------------------------------------------------------------
// io.write
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::write(const LibraryContext&           context,
                                             std::span<const runtime::Value> args)
{
    if (!context.has(HostCapability::FileWrite)) {
        throw std::runtime_error("io.write: host capability FileWrite was not granted");
    }

    if (!context.options().output) {
        throw std::runtime_error("io.write: no host output sink configured");
    }

    std::string output;

    for (const runtime::Value& value : args) {
        if (!value.isString() && !value.isNumber()) {
            throw std::runtime_error("io.write: string or number expected");
        }

        output += detail::valueString(value, context.version());
    }

    context.options().output(output);

    return {runtime::Value(true)};
}

// -------------------------------------------------------------------------
// io.read
// -------------------------------------------------------------------------

std::vector<runtime::Value> IoLibrary::read(const LibraryContext& context,
                                            std::span<const runtime::Value>)
{
    if (!context.has(HostCapability::FileRead)) {
        throw std::runtime_error("io.read: host capability FileRead was not granted");
    }

    if (!context.options().input) {
        throw std::runtime_error("io.read: no host input provider configured");
    }

    const std::optional<std::string> line = context.options().input();

    if (!line.has_value()) {
        return {runtime::Value::nil()};
    }

    return {runtime::Value(*line)};
}
} // namespace lunara::libraries::internal

namespace lunara::libraries {
void installIoLibrary(LibraryContext& context)
{
    internal::IoLibrary::install(context);
}
} // namespace lunara::libraries
