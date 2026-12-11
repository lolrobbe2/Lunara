project "lunara-vm"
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
        ".."
    }

    vpaths
    {
        ["Include"] = {
            "**.h",
            "**.hpp"
        },

        ["Source"] = {
            "**.cpp"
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
