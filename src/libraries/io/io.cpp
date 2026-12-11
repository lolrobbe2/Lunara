#include <libraries/io/io.hpp>

#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        struct FileResource final
        {
            std::fstream stream;
            std::filesystem::path path;
            bool readable = false;
            bool writable = false;
            bool closed = false;

            void close() noexcept
            {
                if (!closed)
                {
                    stream.close();
                    closed = true;
                }
            }
        };

        [[nodiscard]] FileResource& fileResource(const Value& value, std::string_view function)
        {
            const runtime::UserdataPtr userdata = value.asUserdata();
            if (!userdata || userdata->typeName() != "lunara.file*" || userdata->data() == nullptr)
            {
                throw std::runtime_error(std::string(function) + ": file handle expected");
            }
            FileResource& file = *static_cast<FileResource*>(userdata->data());
            if (file.closed)
            {
                throw std::runtime_error(std::string(function) + ": attempt to use a closed file");
            }
            return file;
        }

        [[nodiscard]] bool pathWithin(const std::filesystem::path& root,
            const std::filesystem::path& candidate)
        {
            auto rootIterator = root.begin();
            auto candidateIterator = candidate.begin();
            for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator)
            {
                if (candidateIterator == candidate.end() || *rootIterator != *candidateIterator)
                {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] std::filesystem::path sandboxPath(
            const StandardLibraryOptions& options, std::string_view requested)
        {
            std::error_code error;
            const std::filesystem::path root = std::filesystem::weakly_canonical(options.fileRoot, error);
            if (error)
            {
                throw std::runtime_error("I/O: cannot resolve configured file root");
            }
            std::filesystem::path candidate(requested);
            if (candidate.is_relative()) candidate = root / candidate;
            candidate = candidate.lexically_normal();
            const std::filesystem::path canonicalCandidate =
                std::filesystem::weakly_canonical(candidate, error);
            if (error || !pathWithin(root, canonicalCandidate))
            {
                throw std::runtime_error("I/O: path escapes the configured file root");
            }
            return canonicalCandidate;
        }

        [[nodiscard]] std::ios::openmode fileMode(std::string_view mode,
            bool& readable, bool& writable)
        {
            std::ios::openmode result = std::ios::openmode{};
            std::string base(mode);
            const std::size_t binaryPosition = base.find('b');
            if (binaryPosition != std::string::npos)
            {
                result |= std::ios::binary;
                base.erase(binaryPosition, 1U);
            }
            if (base == "r")
            {
                readable = true; writable = false; result |= std::ios::in;
            }
            else if (base == "r+")
            {
                readable = true; writable = true; result |= std::ios::in | std::ios::out;
            }
            else if (base == "w")
            {
                readable = false; writable = true; result |= std::ios::out | std::ios::trunc;
            }
            else if (base == "w+")
            {
                readable = true; writable = true; result |= std::ios::in | std::ios::out | std::ios::trunc;
            }
            else if (base == "a")
            {
                readable = false; writable = true; result |= std::ios::out | std::ios::app;
            }
            else if (base == "a+")
            {
                readable = true; writable = true; result |= std::ios::in | std::ios::out | std::ios::app;
            }
            else
            {
                throw std::runtime_error("io.open: invalid mode");
            }
            return result;
        }

        [[nodiscard]] runtime::NativeCallback closeCallback()
        {
            return [](std::span<const Value> args)
            {
                const runtime::UserdataPtr userdata = detail::argument(args, 0, "file.close").asUserdata();
                if (!userdata || userdata->typeName() != "lunara.file*")
                {
                    return std::vector<Value>{ Value::nil(), Value("file handle expected") };
                }
                auto* file = static_cast<FileResource*>(userdata->data());
                if (file == nullptr || file->closed)
                {
                    return std::vector<Value>{ Value::nil(), Value("file is already closed") };
                }
                file->close();
                return std::vector<Value>{ Value(true) };
            };
        }
    }

    void installIoLibrary(LibraryContext& context)
    {
        runtime::TablePtr library = context.createTable();
        runtime::TablePtr fileMethods = context.createTable();
        const runtime::NativeCallback close = closeCallback();

        context.addFunction(fileMethods, "close", close);
        context.addFunction(fileMethods, "flush", [](std::span<const Value> args)
        {
            FileResource& file = fileResource(detail::argument(args, 0, "file.flush"), "file.flush");
            if (!file.writable) throw std::runtime_error("file.flush: file is not writable");
            file.stream.flush();
            if (!file.stream) return std::vector<Value>{ Value::nil(), Value("write failed") };
            return std::vector<Value>{ Value(true) };
        });
        context.addFunction(fileMethods, "write", [context](std::span<const Value> args)
        {
            FileResource& file = fileResource(detail::argument(args, 0, "file.write"), "file.write");
            if (!file.writable) throw std::runtime_error("file.write: file is not writable");
            for (std::size_t index = 1U; index < args.size(); ++index)
            {
                if (!args[index].isString() && !args[index].isNumber())
                {
                    throw std::runtime_error("file.write: string or number expected");
                }
                file.stream << detail::valueString(args[index], context.version());
            }
            if (!file.stream) return std::vector<Value>{ Value::nil(), Value("write failed") };
            return std::vector<Value>{ args[0] };
        });
        context.addFunction(fileMethods, "read", [context](std::span<const Value> args)
        {
            FileResource& file = fileResource(detail::argument(args, 0, "file.read"), "file.read");
            if (!file.readable) throw std::runtime_error("file.read: file is not readable");
            std::vector<Value> results;
            const std::size_t formatStart = 1U;
            const std::size_t formatCount = args.size() > formatStart ? args.size() - formatStart : 1U;
            for (std::size_t formatIndex = 0; formatIndex < formatCount; ++formatIndex)
            {
                const Value formatValue = args.size() > formatStart + formatIndex
                    ? args[formatStart + formatIndex] : Value("*l");
                std::string format;
                if (formatValue.isNumber())
                {
                    const std::int64_t count = detail::requireInteger(
                        std::span<const Value>(&formatValue, 1U), 0, context.version(), "file.read");
                    if (count < 0 || count > 16'777'216) throw std::runtime_error("file.read: invalid byte count");
                    std::string bytes(static_cast<std::size_t>(count), '\0');
                    file.stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                    bytes.resize(static_cast<std::size_t>(file.stream.gcount()));
                    if (bytes.empty() && file.stream.eof()) results.emplace_back(Value::nil());
                    else results.emplace_back(std::move(bytes));
                }
                else
                {
                    format = detail::requireString(std::span<const Value>(&formatValue, 1U), 0, "file.read");
                    if (format == "*a")
                    {
                        std::ostringstream stream;
                        stream << file.stream.rdbuf();
                        std::string contents = stream.str();
                        detail::checkResultSize(contents.size(), context.options(), "file.read");
                        results.emplace_back(std::move(contents));
                    }
                    else if (format == "*l" || format == "*L")
                    {
                        std::string line;
                        if (std::getline(file.stream, line))
                        {
                            if (format == "*L") line.push_back('\n');
                            results.emplace_back(std::move(line));
                        }
                        else
                        {
                            results.emplace_back(Value::nil());
                        }
                    }
                    else if (format == "*n")
                    {
                        double number = 0.0;
                        if (file.stream >> number) results.emplace_back(Value(number));
                        else results.emplace_back(Value::nil());
                    }
                    else
                    {
                        throw std::runtime_error("file.read: unsupported read format");
                    }
                }
                if (!results.empty() && results.back().isNil()) break;
            }
            return results;
        });
        context.addFunction(fileMethods, "seek", [](std::span<const Value> args)
        {
            FileResource& file = fileResource(detail::argument(args, 0, "file.seek"), "file.seek");
            const std::string whence = args.size() > 1U
                ? detail::requireString(args, 1, "file.seek") : "cur";
            const std::int64_t offset = args.size() > 2U
                ? detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "file.seek") : 0;
            std::ios::seekdir direction = std::ios::cur;
            if (whence == "set") direction = std::ios::beg;
            else if (whence == "end") direction = std::ios::end;
            else if (whence != "cur") throw std::runtime_error("file.seek: invalid option");
            file.stream.clear();
            file.stream.seekg(static_cast<std::streamoff>(offset), direction);
            if (file.writable) file.stream.seekp(static_cast<std::streamoff>(offset), direction);
            if (!file.stream) return std::vector<Value>{ Value::nil(), Value("seek failed") };
            const std::streampos position = file.stream.tellg();
            return std::vector<Value>{ Value(static_cast<std::int64_t>(position)) };
        });
        context.addFunction(fileMethods, "lines", [context](std::span<const Value> args)
        {
            const Value fileValue = detail::argument(args, 0, "file.lines");
            (void)fileResource(fileValue, "file.lines");
            Value iterator = context.makeFunction("file.lines iterator", [fileValue](std::span<const Value>)
            {
                FileResource& file = fileResource(fileValue, "file.lines");
                std::string line;
                if (std::getline(file.stream, line)) return std::vector<Value>{ Value(std::move(line)) };
                return std::vector<Value>{ Value::nil() };
            });
            return std::vector<Value>{ std::move(iterator) };
        });

        runtime::TablePtr fileMetatable = context.createTable();
        (void)fileMetatable->rawSet(Value("__index"), Value(fileMethods));
        const Value closeFunction = context.makeFunction("file.__gc", close);
        (void)fileMetatable->rawSet(Value("__gc"), closeFunction);
        (void)fileMetatable->rawSet(Value("__close"), closeFunction);

        context.addFunction(library, "open", [context, fileMetatable](std::span<const Value> args)
        {
            const std::string& requested = detail::requireString(args, 0, "io.open");
            const std::string mode = args.size() > 1U && !args[1].isNil()
                ? detail::requireString(args, 1, "io.open") : "r";
            bool readable = false;
            bool writable = false;
            const std::ios::openmode openMode = fileMode(mode, readable, writable);
            if (readable && !context.has(HostCapability::FileRead))
            {
                throw std::runtime_error("io.open: host capability FileRead was not granted");
            }
            if (writable && !context.has(HostCapability::FileWrite))
            {
                throw std::runtime_error("io.open: host capability FileWrite was not granted");
            }
            const std::filesystem::path path = sandboxPath(context.options(), requested);
            auto* resource = static_cast<FileResource*>(nullptr);
            runtime::UserdataPtr userdata = context.interpreter().createUserdata(
                sizeof(FileResource), "lunara.file*");
            resource = new (userdata->data()) FileResource();
            resource->path = path;
            resource->readable = readable;
            resource->writable = writable;
            resource->stream.open(path, openMode);
            if (!resource->stream)
            {
                resource->~FileResource();
                return std::vector<Value>{ Value::nil(), Value("cannot open file") };
            }
            userdata->setDestructor([](void* data)
            {
                if (data != nullptr) static_cast<FileResource*>(data)->~FileResource();
            });
            userdata->setMetatable(fileMetatable, context.version());
            return std::vector<Value>{ Value(std::move(userdata)) };
        }, runtime::LuaVersion::Lua50);

        context.addFunction(library, "lines", [context, fileMetatable](std::span<const Value> args)
        {
            if (args.empty() || args[0].isNil())
            {
                if (!context.options().input)
                {
                    throw std::runtime_error("io.lines: no input provider was configured");
                }
                const auto input = context.options().input;
                Value iterator = context.makeFunction("io.lines iterator",
                    [input](std::span<const Value>)
                    {
                        const std::optional<std::string> line = input();
                        return line.has_value() ? std::vector<Value>{ Value(*line) }
                            : std::vector<Value>{ Value::nil() };
                    });
                return std::vector<Value>{ std::move(iterator) };
            }
            if (!context.has(HostCapability::FileRead))
            {
                throw std::runtime_error("io.lines: host capability FileRead was not granted");
            }
            const std::string& requested = detail::requireString(args, 0, "io.lines");
            const std::filesystem::path path = sandboxPath(context.options(), requested);
            runtime::UserdataPtr userdata = context.interpreter().createUserdata(
                sizeof(FileResource), "lunara.file*");
            auto* resource = new (userdata->data()) FileResource();
            resource->path = path;
            resource->readable = true;
            resource->stream.open(path, std::ios::in);
            if (!resource->stream)
            {
                resource->~FileResource();
                throw std::runtime_error("io.lines: cannot open file '" + requested + "'");
            }
            userdata->setDestructor([](void* data)
            {
                if (data != nullptr) static_cast<FileResource*>(data)->~FileResource();
            });
            userdata->setMetatable(fileMetatable, context.version());
            const Value fileValue(userdata);
            const auto finished = std::make_shared<bool>(false);
            Value iterator = context.makeFunction("io.lines iterator",
                [fileValue, finished](std::span<const Value>)
                {
                    if (*finished) return std::vector<Value>{ Value::nil() };
                    FileResource& file = fileResource(fileValue, "io.lines");
                    std::string line;
                    if (std::getline(file.stream, line)) return std::vector<Value>{ Value(std::move(line)) };
                    file.close();
                    *finished = true;
                    return std::vector<Value>{ Value::nil() };
                });
            return std::vector<Value>{ std::move(iterator) };
        });

        context.addFunction(library, "type", [](std::span<const Value> args)
        {
            const runtime::UserdataPtr userdata = detail::argument(args, 0, "io.type").asUserdata();
            if (!userdata || userdata->typeName() != "lunara.file*") return std::vector<Value>{ Value::nil() };
            const auto* file = static_cast<const FileResource*>(userdata->data());
            return std::vector<Value>{ Value(file == nullptr || file->closed ? "closed file" : "file") };
        });

        context.addFunction(library, "write", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::FileWrite))
            {
                throw std::runtime_error("io.write: host capability FileWrite was not granted");
            }
            if (!context.options().output) throw std::runtime_error("io.write: no host output sink configured");
            std::string output;
            for (const Value& value : args)
            {
                if (!value.isString() && !value.isNumber()) throw std::runtime_error("io.write: string or number expected");
                output += detail::valueString(value, context.version());
            }
            context.options().output(output);
            return std::vector<Value>{ Value(true) };
        });

        context.addFunction(library, "read", [context](std::span<const Value>)
        {
            if (!context.has(HostCapability::FileRead))
            {
                throw std::runtime_error("io.read: host capability FileRead was not granted");
            }
            if (!context.options().input) throw std::runtime_error("io.read: no host input provider configured");
            const std::optional<std::string> line = context.options().input();
            if (!line.has_value()) return std::vector<Value>{ Value::nil() };
            return std::vector<Value>{ Value(*line) };
        });

        context.installModule("io", library);
    }
}
