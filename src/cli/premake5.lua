project "lunara-cli"
    language    "C++"
    kind        "ConsoleApp"

    toolset     "clang"

    links
    {
        "lunara-runtime",
        "lunara-compiler",
        "lunara-jit",
        "lunara-aot",
        "lunara-debugger",
        "lunara-bundler"
    }

    warnings    "Off"

    includedirs
    {
        "../../include",
        ".."
    }

    files
    {
        "**.h",
        "**.hpp",
        "**.cpp"
    }

    targetdir "../../bin/%{cfg.buildcfg}"
    objdir    "../../obj/%{prj.name}/%{cfg.buildcfg}"
    location  "."