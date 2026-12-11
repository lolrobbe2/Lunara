#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <runtime/language_features.hpp>
#include <runtime/value.hpp>
#include <vm/interpreter.hpp>

namespace lunara::libraries
{
    /** @brief Host capabilities that may be granted to a standard-library installation. */
    enum class HostCapability : std::uint32_t
    {
        None = 0,
        FileRead = 1U << 0U,
        FileWrite = 1U << 1U,
        ProcessExecution = 1U << 2U,
        EnvironmentRead = 1U << 3U,
        EnvironmentWrite = 1U << 4U,
        DebugInspection = 1U << 5U,
        DynamicLibraries = 1U << 6U,
        LocaleChange = 1U << 7U,
        HostExit = 1U << 8U,
        ChunkCompilation = 1U << 9U,
        BytecodeDump = 1U << 10U
    };

    /** @brief Bitwise OR for host capability flags. */
    [[nodiscard]] constexpr HostCapability operator|(HostCapability left,
        HostCapability right) noexcept
    {
        return static_cast<HostCapability>(static_cast<std::uint32_t>(left)
            | static_cast<std::uint32_t>(right));
    }

    /** @brief Bitwise AND for host capability flags. */
    [[nodiscard]] constexpr HostCapability operator&(HostCapability left,
        HostCapability right) noexcept
    {
        return static_cast<HostCapability>(static_cast<std::uint32_t>(left)
            & static_cast<std::uint32_t>(right));
    }

    /** @brief Host integrations and capability boundaries for standard libraries. */
    struct StandardLibraryOptions final
    {
        /** @brief Capabilities are opt-in; dangerous host access is disabled by default. */
        HostCapability capabilities = HostCapability::None;
        /** @brief Root directory used to constrain file operations. */
        std::filesystem::path fileRoot = std::filesystem::current_path();
        /** @brief Optional output sink used by print and warnings. */
        std::function<void(std::string_view)> output;
        /** @brief Optional input line provider. */
        std::function<std::optional<std::string>()> input;
        /** @brief Optional host module resolver used by require after package.preload. */
        std::function<std::optional<runtime::Value>(std::string_view)> moduleResolver;
        /** @brief Optional dynamic-library loader used by package.loadlib. */
        std::function<std::optional<runtime::Value>(std::string_view, std::string_view)> dynamicLibraryLoader;
        /** @brief Optional process executor; no shell is invoked by Lunara itself. */
        std::function<std::optional<int>(std::string_view)> processExecutor;
        /** @brief Optional host exit request; the runtime never calls std::exit itself. */
        std::function<void(int)> exitHandler;
        /** @brief Optional source compiler used by load/loadstring/loadfile/dofile. */
        std::function<std::optional<runtime::Value>(std::string_view, std::string_view)> chunkCompiler;
        /** @brief Optional sandbox-aware source reader used by loadfile and dofile. */
        std::function<std::optional<std::string>(std::string_view)> sourceReader;
        /** @brief Optional bytecode serializer used by string.dump. */
        std::function<std::optional<std::string>(const runtime::ClosurePtr&, bool)> bytecodeDumper;
        /** @brief Optional host locale adapter; avoids changing process locale implicitly. */
        std::function<std::optional<std::string>(std::string_view, std::string_view)> localeHandler;
        /** @brief Maximum byte length accepted from string-producing library operations. */
        std::size_t maximumStringBytes = 16U * 1024U * 1024U;
    };

    /** @brief Describes one Lua standard-library API entry and its version range. */
    struct ApiEntry final
    {
        std::string_view library;
        std::string_view name;
        runtime::LuaVersion introduced;
        runtime::LuaVersion removedAfter;
        HostCapability capability = HostCapability::None;
    };

    /** @brief Report describing which standard-library modules were installed. */
    struct LibraryInstallReport final
    {
        runtime::LuaVersion version = runtime::LuaVersion::Lua55;
        std::vector<std::string> installed;
        std::vector<std::string> unavailable;
    };

    /**
     * @brief Context shared by all standard-library modules.
     *
     * It binds one interpreter to one Lua language version and one host capability
     * set. All function registration passes through this object so API availability
     * and host permissions are consistent across modules.
     */
    class LibraryContext final
    {
    public:
        /** @brief Creates a registration context for one interpreter/version pair. */
        LibraryContext(vm::BytecodeInterpreter& interpreter,
            runtime::LuaVersion version, StandardLibraryOptions options = {});

        /** @brief Gets the selected Lua language version. */
        [[nodiscard]] runtime::LuaVersion version() const noexcept;
        /** @brief Gets the configured host services and capabilities. */
        [[nodiscard]] const StandardLibraryOptions& options() const noexcept;
        /** @brief Gets the interpreter associated with this installation. */
        [[nodiscard]] vm::BytecodeInterpreter& interpreter() const noexcept;
        /** @brief Checks whether all requested host capabilities are granted. */
        [[nodiscard]] bool has(HostCapability capability) const noexcept;
        /** @brief Allocates a managed table in the interpreter's heap. */
        [[nodiscard]] runtime::TablePtr createTable() const;
        /** @brief Creates a managed native function owned by this interpreter. */
        [[nodiscard]] runtime::Value makeFunction(std::string name,
            runtime::NativeCallback callback) const;

        /**
         * @brief Adds a function to a library table when its version/capability permits it.
         * @return True when the function was installed; false when unavailable.
         */
        bool addFunction(runtime::TablePtr table, std::string name,
            runtime::NativeCallback callback,
            runtime::LuaVersion introduced = runtime::LuaVersion::Lua50,
            runtime::LuaVersion removedAfter = runtime::LuaVersion::Lua55,
            HostCapability capability = HostCapability::None) const;

        /** @brief Adds a versioned function directly to the global environment. */
        bool addGlobalFunction(std::string name,
            runtime::NativeCallback callback,
            runtime::LuaVersion introduced = runtime::LuaVersion::Lua50,
            runtime::LuaVersion removedAfter = runtime::LuaVersion::Lua55,
            HostCapability capability = HostCapability::None) const;

        /** @brief Installs a library table as a named global. */
        void installModule(std::string name, runtime::TablePtr table) const;

        /** @brief Tests whether a version lies inside an inclusive API range. */
        [[nodiscard]] bool supports(runtime::LuaVersion introduced,
            runtime::LuaVersion removedAfter = runtime::LuaVersion::Lua55) const noexcept;

    private:
        vm::BytecodeInterpreter* interpreter_;
        runtime::LuaVersion version_;
        StandardLibraryOptions options_;
    };

    /**
     * @brief A queryable view of the standard API for one Lua version and host policy.
     *
     * Version availability and host permission are separate questions. An API can
     * exist in a Lua version but be disabled by the embedding host's capabilities.
     */
    class LuaApiProfile final
    {
    public:
        /** @brief Creates a profile for a language version and granted capabilities. */
        explicit LuaApiProfile(runtime::LuaVersion version,
            HostCapability capabilities = HostCapability::None) noexcept;

        /** @brief Gets the selected Lua language version. */
        [[nodiscard]] runtime::LuaVersion version() const noexcept;
        /** @brief Gets the granted host capabilities. */
        [[nodiscard]] HostCapability capabilities() const noexcept;
        /** @brief Checks whether an API field exists in this Lua language version. */
        [[nodiscard]] bool has(std::string_view library, std::string_view name) const noexcept;
        /** @brief Checks both version availability and host capability requirements. */
        [[nodiscard]] bool enabled(std::string_view library, std::string_view name) const noexcept;
        /** @brief Returns all version-available API entries, including host-disabled entries. */
        [[nodiscard]] std::vector<ApiEntry> available() const;
        /** @brief Returns all entries that are available and permitted by this host policy. */
        [[nodiscard]] std::vector<ApiEntry> enabledEntries() const;

    private:
        runtime::LuaVersion version_;
        HostCapability capabilities_;
    };

    /** @brief Returns the canonical catalogue of versioned standard-library API entries. */
    [[nodiscard]] const std::vector<ApiEntry>& apiCatalog();

    /** @brief Checks whether a library field exists in the selected Lua API version. */
    [[nodiscard]] bool isApiAvailable(std::string_view library,
        std::string_view name, runtime::LuaVersion version) noexcept;

    /** @brief Checks whether a field is version-available and permitted by host capabilities. */
    [[nodiscard]] bool isApiEnabled(std::string_view library, std::string_view name,
        runtime::LuaVersion version, HostCapability capabilities) noexcept;

    /**
     * @brief Installs the standard libraries selected for one Lua compatibility version.
     *
     * The coroutine library is intentionally deferred to Stage 15 because the VM
     * does not yet support suspended execution frames. Host-sensitive libraries
     * are installed with safe defaults and check capabilities at each host boundary.
     */
    [[nodiscard]] LibraryInstallReport installStandardLibraries(
        vm::BytecodeInterpreter& interpreter,
        runtime::LuaVersion version,
        StandardLibraryOptions options = {});
}
