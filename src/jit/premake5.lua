project "lunara-jit"
    language    "C++"
    kind        "StaticLib"

    links
    {
        "asmjit",
        "lunara-runtime",
        "lunara-compiler"
    }

    defines
    {
        "ASMJIT_STATIC"
    }

    includedirs
    {
        "../../include",
        "../../external/asmjit",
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