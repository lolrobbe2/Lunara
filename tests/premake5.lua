project "lunara-tests"
    language    "C++"
    kind        "ConsoleApp"

    uses
    {
        "catch2_static"
    }

    links
    {
        "lunara-vm",
        "lunara-runtime",
        "lunara-compiler",
        "lunara-libraries",
        "lunara-jit",
        "lunara-aot",
        "lunara-debugger",
        "lunara-bundler",
        "catch2" 
    }

    warnings    "Off"

    includedirs
    {
        "../include",
        "../src"
    }

    files
    {
        "**.h",
        "**.hpp",
        "**.cpp"
    }

    targetdir "../bin/%{cfg.buildcfg}"
    objdir    "../obj/%{prj.name}/%{cfg.buildcfg}"
    location  "."