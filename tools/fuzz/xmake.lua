-- Fuzzers for what a stranger can send (tools/fuzz/README.md): a project of its own, so the mod's build never sees it.
-- It needs clang with libFuzzer (not Apple's own clang): xmake f -P tools/fuzz --toolchain=llvm --sdk=<llvm>
set_project("F4MPFuzz")
set_languages("c++23")
set_symbols("debug")
set_optimize("faster")
add_requires("enet v1.3.18")  -- the mod's (xmake.lua)
-- the same; its libtool can't use the ar of Homebrew's llvm
add_requires("libsodium 1.0.22", { build = true, system = false, configs = is_host("macosx") and { toolchains = "xcode" } or nil })

-- float-cast-overflow is not part of "undefined", and a float off the wire turned into an integer is what it is for
local sanitizers = "address,undefined,float-cast-overflow"

local function fuzzer(a_name)
    target(a_name)
        set_kind("binary")
        add_files(a_name .. ".cpp", "../../common/**.cpp")
        add_includedirs("../../common", "../../src", "../../tests")
        add_packages("enet", "libsodium")
        add_cxxflags("-fsanitize=fuzzer," .. sanitizers, "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", { force = true })
        add_ldflags("-fsanitize=fuzzer," .. sanitizers, { force = true })
        on_load(function (target)  -- the mod's version, which its hello carries
            local mod = io.readfile(path.join(os.scriptdir(), "../../xmake.lua"))
            target:add("defines", 'F4MP_VERSION="' .. mod:match('set_version%("([^"]+)"%)') .. '"')
        end)
    target_end()
end

fuzzer("DecodeFuzz")
fuzzer("ServerFuzz")
fuzzer("LinkFuzz")
