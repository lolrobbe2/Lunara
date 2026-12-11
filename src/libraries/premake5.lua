project "lunara-libraries"
    language    "C++"
    kind        "StaticLib"

    links
    {
        "lunara-vm",
        "lunara-runtime"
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
