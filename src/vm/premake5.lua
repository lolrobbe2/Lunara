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
        "../../include",
        ".."
    }

    vpaths
    {
        ["Include"] = {
            "../../include/vm/**.h",
            "../../include/vm/**.hpp"
        },

        ["Source"] = {
            "**.cpp"
        }
    }

    files
    {
        "../../include/vm/**.h",
        "../../include/vm/**.hpp",
        "**.h",
        "**.hpp",
        "**.cpp"
    }

    targetdir "../../bin/%{cfg.buildcfg}"
    objdir    "../../obj/%{prj.name}/%{cfg.buildcfg}"
    location  "."
