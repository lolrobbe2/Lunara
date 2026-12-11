workspace "Lunara"
    location        "src"
    architecture    "x86_64"

    configurations
    {
        "Debug",
        "Release"
    }

    startproject "lunara-cli"

    language        "C++"
    cppdialect      "C++20"

    multiprocessorcompile "On"

    filter "configurations:Debug"
        defines
        {
            "LUNARA_DEBUG"
        }

        symbols "On"
        optimize "Off"

    filter "configurations:Release"
        defines
        {
            "NDEBUG"
        }

        symbols "On"
        optimize "Speed"

    filter "system:windows"
        systemversion "latest"

    filter {}

group "Dependencies"

include "Catch2"
include "cxxopts"
include "third_party/asmjit"

-- =========================================================
-- Runtime
-- =========================================================

group "Runtime"

include "src/vm"
include "src/runtime"
include "src/libraries"


-- =========================================================
-- Compiler
-- =========================================================

group "Compiler"

include "src/compiler"

-- =========================================================
-- Execution Engines
-- =========================================================

group "Execution Engines"

include "src/jit"
include "src/aot"


-- =========================================================
-- Development Tools
-- =========================================================

group "Development Tools"

include "src/debugger"
include "src/bundler"


-- =========================================================
-- Applications
-- =========================================================

group "Applications"

include "src/cli"


-- =========================================================
-- Tests
-- =========================================================

group "Tests"

include "tests"
