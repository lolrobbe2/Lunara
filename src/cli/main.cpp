

#include <filesystem>
#include <iostream>
#include <string>
#include "../../libraries/cxxopts/include/cxxopts.hpp"

namespace
{
    constexpr const char* LunaraVersion = "v5.0.0-beta8";

    void printError(const std::string& message)
    {
        std::cerr << "Error: " << message << '\n';
    }

    int runScript(const std::string& script, bool useJit)
    {
        if (!std::filesystem::is_regular_file(script))
        {
            printError("Script not found: " + script);
            return 1;
        }

        // TODO: Connect to Lunara runtime.
        // TODO: Select interpreter or JIT execution.

        std::cout << "Lunara " << LunaraVersion << '\n';
        std::cout << "Script: " << script << '\n';
        std::cout << "Execution engine: "
            << (useJit ? "JIT" : "Interpreter") << '\n';

        printError("Runtime execution is not implemented yet.");
        return 1;
    }
}

int main(int argc, char* argv[])
{
    try
    {
        cxxopts::Options options(
            "lunara",
            "Lunara - Lua Development Platform"
        );

        options.positional_help("<command> [script]");

        options.add_options()
            ("h,help", "Show help")
            ("V,version", "Show version")
            ("jit", "Enable JIT compilation")
            ("command", "Command to execute",
                cxxopts::value<std::string>())
            ("script", "Input Lua script",
                cxxopts::value<std::string>());

        options.parse_positional({ "command", "script" });

        const cxxopts::ParseResult result = options.parse(argc, argv);

        if (result.count("help"))
        {
            std::cout << options.help() << '\n';
            return 0;
        }

        if (result.count("version"))
        {
            std::cout << "Lunara " << LunaraVersion << '\n';
            return 0;
        }

        if (!result.count("command"))
        {
            std::cout << options.help() << '\n';
            return 0;
        }

        const std::string command = result["command"].as<std::string>();

        if (command == "run")
        {
            if (!result.count("script"))
            {
                printError("Missing input script.");
                return 1;
            }

            return runScript(
                result["script"].as<std::string>(),
                result.count("jit") > 0
            );
        }

        printError("Unknown command: " + command);
        std::cout << options.help() << '\n';

        return 1;
    }
    catch (const cxxopts::exceptions::exception& exception)
    {
        printError(exception.what());
        return 1;
    }
    catch (const std::exception& exception)
    {
        printError(exception.what());
        return 1;
    }
}
