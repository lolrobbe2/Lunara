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

    vpaths
    {
        ["Include"] = {
            "../**.h",
            "../**.hpp"
        },

        ["Source"] = {
            "../**.cpp"
        }
    }

    files
    {
        "../../include/**.h",
        "../../include/**.hpp",
        "**.h",
        "**.hpp",
        "**.cpp"
    }

    targetdir "../../bin/%{cfg.buildcfg}"
    objdir    "../../obj/%{prj.name}/%{cfg.buildcfg}"
    location  "."