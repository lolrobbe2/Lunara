project "lunara-debugger"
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
        "**.h",
        "**.hpp",
        "**.cpp"
    }

    targetdir "../../bin/%{cfg.buildcfg}"
    objdir    "../../obj/%{prj.name}/%{cfg.buildcfg}"
    location  "."