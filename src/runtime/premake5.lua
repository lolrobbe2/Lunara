project "lunara-runtime"
    language    "C++"
    kind        "StaticLib"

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