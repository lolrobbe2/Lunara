project "asmjit"
    language    "C++"
    kind        "StaticLib"

    warnings    "Off"

    defines
    {
        "ASMJIT_STATIC"
    }

    includedirs
    {
        "../../external/asmjit"
    }

    files
    {
        "../../external/asmjit/asmjit/**.h",
        "../../external/asmjit/asmjit/**.cpp"
    }

    removefiles
    {
        "../../external/asmjit/asmjit/**_test.cpp"
    }

    targetdir "../../bin/%{cfg.buildcfg}"
    objdir    "../../obj/%{prj.name}/%{cfg.buildcfg}"