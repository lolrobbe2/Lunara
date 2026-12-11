#include <libraries/package/package.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        [[nodiscard]] std::string replaceAll(std::string text,
            std::string_view needle, std::string_view replacement)
        {
            std::size_t position = 0;
            while ((position = text.find(needle, position)) != std::string::npos)
            {
                text.replace(position, needle.size(), replacement);
                position += replacement.size();
            }
            return text;
        }

        [[nodiscard]] std::vector<std::string> splitPath(std::string_view path)
        {
            std::vector<std::string> parts;
            std::size_t start = 0;
            while (start <= path.size())
            {
                const std::size_t separator = path.find(';', start);
                const std::size_t end = separator == std::string_view::npos ? path.size() : separator;
                parts.emplace_back(path.substr(start, end - start));
                if (separator == std::string_view::npos) break;
                start = separator + 1U;
            }
            return parts;
        }

        [[nodiscard]] std::filesystem::path sandboxPath(
            const StandardLibraryOptions& options, std::string_view requested)
        {
            std::error_code error;
            const std::filesystem::path root = std::filesystem::weakly_canonical(options.fileRoot, error);
            if (error) throw std::runtime_error("package.searchpath: cannot resolve file root");
            std::filesystem::path candidate(requested);
            if (candidate.is_relative()) candidate = root / candidate;
            candidate = std::filesystem::weakly_canonical(candidate, error);
            if (error) throw std::runtime_error("package.searchpath: cannot resolve path");
            auto rootIterator = root.begin();
            auto candidateIterator = candidate.begin();
            for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator)
            {
                if (candidateIterator == candidate.end() || *candidateIterator != *rootIterator)
                {
                    throw std::runtime_error("package.searchpath: path escapes configured file root");
                }
            }
            return candidate;
        }

        [[nodiscard]] std::optional<std::string> readModuleSource(
            const LibraryContext& context, std::string_view requested)
        {
            if (!context.has(HostCapability::FileRead)) return std::nullopt;
            if (context.options().sourceReader)
            {
                return context.options().sourceReader(requested);
            }
            try
            {
                const std::filesystem::path path = sandboxPath(context.options(), requested);
                std::ifstream input(path, std::ios::binary);
                if (!input) return std::nullopt;
                std::string source((std::istreambuf_iterator<char>(input)),
                    std::istreambuf_iterator<char>());
                if (source.size() > context.options().maximumStringBytes) return std::nullopt;
                return source;
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        }
    }

    void installPackageLibrary(LibraryContext& context)
    {
        const runtime::LuaVersion version = context.version();
        const bool legacy50 = version == runtime::LuaVersion::Lua50;
        runtime::TablePtr loaded = context.createTable();
        runtime::TablePtr preload = context.createTable();
        runtime::TablePtr package;
        if (legacy50)
        {
            (void)context.interpreter().setGlobal("_LOADED", Value(loaded));
        }
        else
        {
            package = context.createTable();
            runtime::TablePtr searchers = context.createTable();
            (void)package->rawSet(Value("loaded"), Value(loaded));
            (void)package->rawSet(Value("preload"), Value(preload));
            (void)package->rawSet(Value("path"), Value("./?.lua;./?/init.lua"));
            (void)package->rawSet(Value("cpath"), Value(""));
            (void)package->rawSet(Value("config"), Value("/\n;\n?\n!\n-\n"));
            (void)package->rawSet(Value("searchers"), Value(searchers));
            if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua52))
            {
                (void)package->rawSet(Value("loaders"), Value(searchers));
            }

            // Searcher 1 resolves package.preload entries, matching the standard loader order.
            Value preloadSearcher = context.makeFunction("package.preload searcher",
                [preload](std::span<const Value> searcherArgs)
                {
                    const std::string& moduleName = detail::requireString(searcherArgs, 0,
                        "package.preload searcher");
                    const Value loader = preload->rawGet(Value(moduleName));
                    if (loader.isNil())
                    {
                        return std::vector<Value>{ Value("\n\tno field package.preload['" + moduleName + "']") };
                    }
                    return std::vector<Value>{ loader, Value("preload") };
                });
            (void)searchers->rawSet(Value(std::int64_t{1}), std::move(preloadSearcher));

            // Searcher 2 delegates source or host module resolution to the embedding host.
            Value hostSearcher = context.makeFunction("package host searcher",
                [context](std::span<const Value> searcherArgs)
                {
                    const std::string& moduleName = detail::requireString(searcherArgs, 0,
                        "package host searcher");
                    if (!context.has(HostCapability::FileRead) || !context.options().moduleResolver)
                    {
                        return std::vector<Value>{ Value("\n\tno host module resolver is enabled") };
                    }
                    const std::optional<Value> resolved = context.options().moduleResolver(moduleName);
                    if (!resolved.has_value())
                    {
                        return std::vector<Value>{ Value("\n\tno host module named '" + moduleName + "'") };
                    }
                    Value loader = context.makeFunction("host module loader",
                        [module = *resolved](std::span<const Value>)
                        {
                            return std::vector<Value>{ module };
                        });
                    return std::vector<Value>{ std::move(loader), Value("host resolver") };
                });
            (void)searchers->rawSet(Value(std::int64_t{2}), std::move(hostSearcher));

            // Searcher 3 resolves Lua source modules through package.path and the sandboxed reader.
            Value sourceSearcher = context.makeFunction("package Lua source searcher",
                [context, package](std::span<const Value> searcherArgs)
                {
                    const std::string& moduleName = detail::requireString(searcherArgs, 0,
                        "package Lua source searcher");
                    if (!context.has(HostCapability::FileRead)
                        || !context.has(HostCapability::ChunkCompilation)
                        || !context.options().chunkCompiler)
                    {
                        return std::vector<Value>{ Value("\n\tLua source loading is disabled by the host") };
                    }
                    const Value pathValue = package->rawGet(Value("path"));
                    const std::string path = pathValue.isString()
                        ? std::get<std::string>(pathValue.storage()) : std::string{};
                    const std::string modulePath = replaceAll(moduleName, ".", "/");
                    std::ostringstream errors;
                    for (const std::string& pathTemplate : splitPath(path))
                    {
                        const std::string candidate = replaceAll(pathTemplate, "?", modulePath);
                        if (candidate.empty()) continue;
                        const std::optional<std::string> source = readModuleSource(context, candidate);
                        if (!source.has_value())
                        {
                            errors << "\n\tno file '" << candidate << "'";
                            continue;
                        }
                        try
                        {
                            const std::optional<Value> compiled = context.options().chunkCompiler(
                                *source, "@" + candidate);
                            if (compiled.has_value() && (compiled->isClosure() || compiled->isNativeFunction()))
                            {
                                return std::vector<Value>{ *compiled, Value(candidate) };
                            }
                            errors << "\n\tfailed to compile '" << candidate << "'";
                        }
                        catch (const std::exception& exception)
                        {
                            errors << "\n\tcompile error in '" << candidate << "': " << exception.what();
                        }
                    }
                    return std::vector<Value>{ Value(errors.str()) };
                });
            (void)searchers->rawSet(Value(std::int64_t{3}), std::move(sourceSearcher));
        }

        context.addGlobalFunction("require", [context, loaded, legacy50](std::span<const Value> args)
        {
            const std::string& name = detail::requireString(args, 0, "require");
            Value cached = loaded->rawGet(Value(name));
            if (runtime::isTruthy(cached))
            {
                return std::vector<Value>{ cached };
            }

            if (legacy50)
            {
                if (context.options().moduleResolver && context.has(HostCapability::FileRead))
                {
                    const std::optional<Value> resolved = context.options().moduleResolver(name);
                    if (resolved.has_value())
                    {
                        (void)loaded->rawSet(Value(name), *resolved);
                        return std::vector<Value>{ *resolved };
                    }
                }
                throw std::runtime_error("module '" + name + "' not found in the configured module sources");
            }

            const runtime::TablePtr packageTable = context.interpreter().getGlobal("package").asTable();
            const runtime::TablePtr searchers = packageTable
                ? packageTable->rawGet(Value("searchers")).asTable() : runtime::TablePtr{};
            std::string searchErrors;
            if (searchers)
            {
                for (std::size_t index = 1U; index <= searchers->rawLength(); ++index)
                {
                    const Value searcher = searchers->rawGet(Value(static_cast<std::int64_t>(index)));
                    if (searcher.isNil()) continue;
                    const std::vector<Value> searcherArguments{ Value(name) };
                    const vm::NativeCallResult searchResult = context.interpreter().call(searcher, searcherArguments);
                    if (!searchResult.succeeded())
                    {
                        searchErrors += "\n\tsearcher error: " + searchResult.error->message;
                        continue;
                    }
                    if (searchResult.values.empty()) continue;
                    const Value loader = searchResult.values.front();
                    if (!loader.isClosure() && !loader.isNativeFunction())
                    {
                        if (loader.isString()) searchErrors += std::get<std::string>(loader.storage());
                        continue;
                    }
                    const Value extra = searchResult.values.size() > 1U
                        ? searchResult.values[1] : Value::nil();
                    const std::vector<Value> loaderArguments{ Value(name), extra };
                    const vm::NativeCallResult loadResult = context.interpreter().call(loader, loaderArguments);
                    if (!loadResult.succeeded())
                    {
                        throw std::runtime_error("error loading module '" + name + "': " + loadResult.error->message);
                    }
                    Value module = loadResult.values.empty() ? Value::nil() : loadResult.values.front();
                    if (module.isNil())
                    {
                        module = loaded->rawGet(Value(name));
                        if (module.isNil()) module = Value(true);
                    }
                    (void)loaded->rawSet(Value(name), module);
                    return std::vector<Value>{ module };
                }
            }
            throw std::runtime_error("module '" + name + "' not found:" + searchErrors);
        }, runtime::LuaVersion::Lua50);

        if (legacy50)
        {
            return;
        }

        context.addFunction(package, "searchpath", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::FileRead))
            {
                throw std::runtime_error("package.searchpath: host capability FileRead was not granted");
            }
            const std::string& moduleName = detail::requireString(args, 0, "package.searchpath");
            const std::string& path = detail::requireString(args, 1, "package.searchpath");
            const std::string separator = args.size() > 2U && !args[2].isNil()
                ? detail::requireString(args, 2, "package.searchpath") : ".";
            const std::string replacement = args.size() > 3U && !args[3].isNil()
                ? detail::requireString(args, 3, "package.searchpath") : "/";
            const std::string transformed = replaceAll(moduleName, separator, replacement);
            std::ostringstream errors;
            for (const std::string& templatePath : splitPath(path))
            {
                const std::string candidate = replaceAll(templatePath, "?", transformed);
                if (candidate.empty()) continue;
                std::error_code error;
                const std::filesystem::path full = sandboxPath(context.options(), candidate);
                if (std::filesystem::is_regular_file(full, error) && !error)
                {
                    return std::vector<Value>{ Value(full.lexically_relative(context.options().fileRoot).generic_string()) };
                }
                errors << "\n\tno file '" << candidate << "'";
            }
            return std::vector<Value>{ Value::nil(), Value(errors.str()) };
        }, runtime::LuaVersion::Lua52);

        context.addFunction(package, "loadlib", [context](std::span<const Value> args)
        {
            const std::string& libraryName = detail::requireString(args, 0, "package.loadlib");
            const std::string& functionName = detail::requireString(args, 1, "package.loadlib");
            if (!context.has(HostCapability::DynamicLibraries)
                || !context.options().dynamicLibraryLoader)
            {
                return std::vector<Value>{ Value::nil(), Value("dynamic library loading is disabled") };
            }
            const std::optional<Value> loader = context.options().dynamicLibraryLoader(
                libraryName, functionName);
            if (!loader.has_value())
            {
                return std::vector<Value>{ Value::nil(), Value("unable to load requested symbol") };
            }
            if (!loader->isClosure() && !loader->isNativeFunction())
            {
                return std::vector<Value>{ Value::nil(), Value("host loader did not return a function") };
            }
            return std::vector<Value>{ *loader };
        }, runtime::LuaVersion::Lua51, runtime::LuaVersion::Lua55);

        context.installModule("package", package);
    }
}
