_OPTIONS["cc"] = "gcc"
workspace "Lazarus"
    toolset "gcc"
    configurations { "Debug", "Release" }
    architecture "x86_64"
    startproject "Game"
    location "Build"

    language "C++"
    cppdialect "C++17"
    -- defines { "SOKOL_GLCORE" } --already defined
    includedirs { "Dependencies/include", "Shaders" }
    libdirs { "Dependencies/lib" }

    targetdir "Build/bin/%{cfg.buildcfg}"
    objdir "Build/obj/%{cfg.buildcfg}/%{prj.name}"

    filter "configurations:Debug"
        symbols "On"
        defines { "DEBUG" }
    filter "configurations:Release"
        optimize "On"
        defines { "NDEBUG" }
    filter {}

project "Engine"
    kind "StaticLib"
    files {
        "Engine/include/**.h",
        "Engine/src/**.cpp",
    }
    includedirs { "Engine/include" }

project "Game"
    kind "ConsoleApp"
    files {
        "Game/include/**.h",
        "Game/include/**.hpp",
        "Game/src/**.cpp",
        "Dependencies/src/**.cpp",
        "Shaders/**.glsl",   -- all subfolders: Environment, UI, VFX...
    }
    includedirs { "Game/include", "Engine/include" }
    links { "glfw3dll", "Engine", "gdi32", "opengl32", "user32", "shell32" }
    linkoptions { "-static" }

    -- run sokol-shdc on every .glsl file
    filter "files:Shaders/**.glsl"
        buildmessage "sokol-shdc: %{file.name}"
        buildcommands {
            '"%{wks.location}/../Dependencies/tools/sokol-shdc.exe" -i "%{file.abspath}" -o "%{file.directory}/%{file.basename}.glsl.h" -l glsl410'
        }
        buildoutputs { "%{file.directory}/%{file.basename}.glsl.h" }
    filter {}
