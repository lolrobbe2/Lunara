project "lunara-aot"
    language    "C++"
    kind        "StaticLib"

    links
    {
        "lunara-runtime",
        "lunara-compiler"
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