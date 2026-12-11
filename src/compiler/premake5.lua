project "lunara-compiler"
    language    "C++"
    kind        "StaticLib"

    links
    {
        "lunara-runtime"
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