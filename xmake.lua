-- StarPhone Squad Link: squad status and commands for StarPhone Pro Max (Starfield), as an SFSE plugin built on CommonLibSF
includes("lib/commonlibsf")

set_project("StarPhoneSquadLink")
set_version("0.1.0")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")

add_requires("stb")            -- stb_truetype: text on the canvas page; stb_image: avatars
add_requires("nlohmann_json")  -- saved state and answers from the phone

-- the Squad Link core: members, commands, drawing, the app (no game or Windows headers; also used by the test)
local core_files = { "src/core/util.cpp", "src/core/canvas.cpp", "src/core/image.cpp", "src/core/squad.cpp",
                     "src/core/draw.cpp", "src/core/app.cpp" }

target("StarPhoneSquadLink")
    add_rules("commonlibsf.plugin", {
        name = "StarPhoneSquadLink",
        author = "The-Commander-J",
        description = "Squad status and commands for StarPhone Pro Max"
    })
    add_files("src/plugin.cpp", "src/win/lang.cpp", "src/win/input.cpp", core_files)
    add_syslinks("user32")
    add_includedirs("src", "include")
    add_packages("stb", "nlohmann_json")
    add_cxflags("/utf-8")

-- SquadTest: drives the app through a fake phone and game and writes pictures of every view
--   xmake run SquadTest <scratch folder> [font file]
target("SquadTest")
    set_kind("binary")
    set_default(false)
    add_files("test/squad_test.cpp", core_files)
    add_includedirs("src")
    add_packages("stb", "nlohmann_json")
    add_cxflags("/utf-8")
