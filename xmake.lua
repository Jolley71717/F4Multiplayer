-- the C/C++ runtime is linked statically (/MT, /MTd in debug) into every target and every package (enet, spdlog,
-- CommonLibF4): a player's PC then needs no Visual C++ Redistributable. The game itself only needs the 2015 one, and
-- with the runtime linked dynamically our DLL needed a newer one (VCRUNTIME140_1, MSVCP140_2), so F4SE could not load
-- it on PCs without it. Set before the includes so CommonLibF4's targets get it too; xmake passes the same default to
-- the packages. tools/package.ps1 refuses a binary that imports the runtime DLLs.
set_policy("build.c++.msvc.runtime", "MT")

-- include subprojects. Only the plugin needs CommonLibF4 (and MSVC); on Linux (.oss-scanner/Dockerfile)
-- the game-free targets below are built with gcc and the plugin is skipped.
if is_plat("windows") then
    includes("lib/commonlibf4")
end

-- the plugin built for Windows on a Mac (tools/xwin.lua)
if is_host("macosx") then
    includes("tools/xwin.lua")
end

-- set project constants
set_project("F4Multiplayer")
set_version("0.49.2")
add_defines('F4MP_VERSION="0.49.2"')  -- the same number: the join hello carries it, the same major.minor joins (common/VersionCheck.h); a test fails if the two differ
set_license("GPL-3.0")
set_languages("c++23")
set_warnings("allextra")
local clang_cl = get_config("toolchain") == "xwin" or get_config("toolchain") == "clang-cl"  -- on a Mac, or on Windows
if not is_plat("windows") or clang_cl then
    -- gcc's and clang's -Wextra warn on every aggregate init that leaves fields to their defaults, which the
    -- code does on purpose everywhere (MSVC, the plugin's compiler, says nothing)
    add_cxxflags("-Wno-missing-field-initializers")
end
if clang_cl then
    -- clang-cl: the same for designated initializers; and CommonLibF4's F4SE/RegistrationMap*.cpp have a bare
    -- "return;" in templates that are never instantiated, which MSVC never looks inside and clang refuses at parse.
    -- Set here rather than in the toolchain so they come after set_warnings' -W4, which would turn them back on.
    add_cxxflags("-Wno-missing-designated-field-initializers", "-Wno-return-mismatch")
end

-- add common rules
add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

add_requires("enet v1.3.18")  -- pinned: a new enet release must not slip into a release build unnoticed
-- the encryption of connections over UDP and the password's key (common/LinkCrypto.h, common/JoinProof.h). Pinned to
-- one release, whose source tarball xmake-repo's package checks by SHA-256 (1.0.22's is
-- adbdd8f16149e81ac6078a03aca6fc03b592b89ef7b5ed83841c086191be3349, as on the release's GitHub page). Always built here
-- from that source: build = true takes no prebuilt binary from xmake's mirror, system = false no copy installed on the
-- machine. On Linux its configure script runs (autoconf, automake, libtool and pkg-config: from the
-- system where the program is found, on Ubuntu with libtool-bin too; else xmake downloads them from GNU's servers).
add_requires("libsodium 1.0.22", { build = true, system = false })

-- keep the build machine's paths (and so the user name) out of the binaries: __FILE__ loses the
-- project directory, and the .pdb is referred to by name only
if is_plat("windows") then
    -- Give each target its own argument group so xmake keeps the path intact, including spaces.
    rule("f4mp.trimfile")
        on_load(function (target)
            target:add("cxxflags", { "/d1trimfile:" .. os.projectdir():gsub("/", "\\") .. "\\" }, { force = true, expand = false })
        end)
    rule_end()
    add_rules("f4mp.trimfile")
    add_ldflags("/PDBALTPATH:%_PDB%", { force = true })
    add_shflags("/PDBALTPATH:%_PDB%", { force = true })
end

-- static analysis: xmake f --analyze=y runs the MSVC analyser on our targets
option("analyze")
    set_default(false)
    set_showmenu(true)
    set_description("Run the MSVC code analyser (/analyze) on our own sources")
option_end()

-- only our own sources are analysed and reported; <...> headers (lib/, enet, the SDK) are external
local function analyze()
    if has_config("analyze") and is_plat("windows") then
        add_cxxflags("/analyze", "/analyze:external-", "/external:anglebrackets", "/external:W0", { force = true })
    end
end

-- CI: a warning in our own sources fails the build (xmake f --werror=y; build.yml sets it). Called from our targets only, so
-- a warning in lib/ or the SDK never does, and a local build is unchanged.
option("werror")
    set_default(false)
    set_showmenu(true)
    set_description("Treat MSVC warnings in our own sources as errors (CI)")
option_end()

local function werror()
    if has_config("werror") and is_plat("windows") and get_config("toolchain") ~= "xwin" then
        -- lib/ headers (CommonLibF4, the SDK, enet) are external: their warnings are not ours, so a submodule bump or a new MSVC can
        -- not fail every branch (<...> includes and everything under lib/)
        add_cxxflags("/WX", "/external:anglebrackets", "/external:W0", { force = true })
        add_cxxflags({ "/external:I", path.join(os.projectdir(), "lib") }, { force = true, expand = false })
    end
end

-- which of our code runs, test builds only (common/RunMap.h): xmake f --runmap=y, with clang-cl. The rig plans a change needs
-- are picked from what it writes. tools/package.ps1 always configures without it, and refuses a DLL holding it.
option("runmap")
    set_default(false)
    set_showmenu(true)
    set_description("Note which of our own code runs (clang only; for picking rig plans, never a release)")
option_end()

local function runmap()
    if has_config("runmap") then
        add_defines("F4MP_RUN_MAP")
        add_cxxflags("-fsanitize-coverage=inline-bool-flag,pc-table", { force = true })
        if is_plat("windows") then
            add_cxxflags("-fno-rtlib-defaultlib", { force = true })  -- else clang asks the linker for its sanitizer library, which none of this needs
        end
    end
end

-- A read of an address that may be bad stands in __try, and its __except gives a plain answer. MSVC keeps that for any
-- instruction in there; clang only for calls, and drops the guard round a plain read altogether, unless the file is compiled
-- with /EHa. So with clang-cl every file with a __try in it is (not the others: /EHa lets their catch (...) catch crashes
-- too). tests/GuardedReadTests.cpp makes such a read.
rule("guarded_reads")
    on_config(function (target)
        for _, batch in pairs(target:sourcebatches()) do
            for _, file in ipairs(batch.sourcefiles) do
                if file:endswith(".cpp") and io.readfile(file):find("__try", 1, true) then
                    target:fileconfig_add(file, { cxxflags = { "/EHa", "/Y-" } })  -- /Y-: the precompiled header is made without /EHa
                end
            end
        end
    end)
rule_end()

local function guarded_reads()
    if clang_cl then
        add_rules("guarded_reads")
    end
end

-- profiling, developer builds only: xmake f --tracy=<a Tracy source folder> builds the plugin with Tracy's client
-- (the folder's version must be the profiler's). It listens on this machine only and sends only while a capture is
-- connected; tools/package.ps1 always configures without it, and refuses a DLL holding it.
option("tracy")
    set_default("")
    set_showmenu(true)
    set_description("Tracy source folder, to build the plugin with Tracy's client (profiling; never a release)")
option_end()

local tracy = get_config("tracy")
if tracy == "" then
    tracy = nil
end

-- Tracy's client: no sampling, system tracing, call stacks or crash handler (the crash logger keeps those), and
-- started by the plugin's load rather than in DllMain
if tracy and is_plat("windows") then
    target("TracyClient")
        set_kind("static")
        set_warnings("none")
        add_files(path.join(tracy, "public", "TracyClient.cpp"))
        add_includedirs(path.join(tracy, "public"), { public = true })
        add_defines("TRACY_ENABLE", "TRACY_ON_DEMAND", "TRACY_ONLY_LOCALHOST", "TRACY_NO_BROADCAST", "TRACY_NO_SAMPLING",
            "TRACY_NO_SYSTEM_TRACING", "TRACY_NO_CONTEXT_SWITCH", "TRACY_NO_CALLSTACK", "TRACY_NO_CRASH_HANDLER",
            "TRACY_NO_CODE_TRANSFER", "TRACY_NO_FRAME_IMAGE", "TRACY_NO_VSYNC_CAPTURE", "TRACY_DELAYED_INIT",
            "TRACY_MANUAL_LIFETIME", { public = true })
        add_cxxflags({ "/d1trimfile:" .. path.absolute(tracy):gsub("/", "\\") .. "\\" }, { force = true, expand = false })
        add_syslinks("ws2_32", "dbghelp", "advapi32", "user32", { public = true })
    target_end()
end

-- protocol, networking helpers and the relay server, shared by every target
target("F4MPCommon")
    set_kind("static")
    add_files("common/**.cpp|RunMap.cpp")
    add_files("common/RunMap.cpp", { cxxflags = has_config("runmap") and "-fno-sanitize-coverage=inline-bool-flag,pc-table" or nil })  -- it holds the ends of the flags itself
    add_headerfiles("common/**.h")
    add_includedirs("common", { public = true })
    add_includedirs("src")  -- for headers with no game dependency, e.g. game/SharedRoll.h
    runmap()
    guarded_reads()
    analyze()
    werror()
    add_packages("enet", "libsodium", { public = true })
    if is_plat("windows") then
        add_syslinks("ws2_32", "winmm", "bcrypt", { public = true })
        if get_config("toolchain") ~= "xwin" then
            add_cxflags("/bigobj")  -- Server.cpp with the four hardening PRs merged passes the object file's section limit
        end
        -- the call guard's thunk (common/CallGuard.h), assembled by MSVC's ml64; a build without it (xwin) has no guard
        if get_config("toolchain") ~= "xwin" then
            add_files("common/CallGuardThunk.asm")
            add_defines("F4MP_CALL_GUARD", { public = true })
        end
    end

-- the engine trace (src/trace, docs/ENGINE-TRACE.md): a library of its own that knows the game only through CommonLibF4,
-- so it can one day be linked into a plugin of its own; today the plugin links it, through src/game/EngineTrace.cpp
if is_plat("windows") then
target("F4MPTrace")
    set_kind("static")
    add_deps("commonlibf4")
    runmap()
    guarded_reads()
    analyze()
    add_files("src/trace/**.cpp")
    add_headerfiles("src/trace/**.h")
    add_includedirs("src")  -- its own headers as trace/X.h, as the plugin and the tests include them
target_end()
end

-- client plugin, loaded into the game by F4SE (Windows and MSVC only: it needs CommonLibF4 and the game)
if is_plat("windows") then
target("F4Multiplayer")
	add_defines('F4MP_BUILD_LABEL="' .. (os.getenv("F4MP_LABEL") or "") .. '"')  -- tools/package.ps1 sets it to the label and commit ("rc3 1a2b3c4"), shown in the log
    add_rules("commonlibf4.plugin", {
        name = "F4Multiplayer",
        author = "Jolley71717",
        description = "Multiplayer for Fallout 4"
    })

    add_deps("F4MPCommon", "F4MPTrace")
    runmap()
    guarded_reads()
    analyze()
    werror()

    -- add src files (the trace's are its own library's)
    add_files("src/**.cpp|trace/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
    -- The settings file's defaults, compiled in as F4Multiplayer.ini.h (src/Config.cpp writes a missing
    -- F4Multiplayer.ini from them and adds the keys a player's file lacks): the zip ships no live ini, so an update
    -- never replaces a player's settings.
    add_rules("utils.bin2c", { extensions = { ".ini" } })
    add_files("dist/F4Multiplayer.ini")
    add_syslinks("ws2_32", "bcrypt", "shell32", "ole32", "user32", "advapi32")  -- advapi32: GetUserNameW (BugReport.cpp)
    -- Windows version resource: ours (src/F4Multiplayer.rc.in) in place of the one CommonLib's plugin rule adds, which
    -- writes the version with ".0" added to set_version's. The rule's on_config has run by now: drop its .rc, add ours.
    on_config(function (target)
        local function without(name, values)
            local kept = {}
            for _, value in ipairs(table.wrap(values)) do
                if path.filename(value) ~= name then table.insert(kept, value) end
            end
            return kept
        end
        target:set("configfiles", table.unpack(without("commonlib-plugin.rc.in", target:get("configfiles"))))
        target:set("files", table.unpack(without("commonlib-plugin.rc", target:get("files"))))
        -- The same for what F4SE reads of the plugin (src/commonlibf4-plugin.cpp.in). It is written under the same name, so
        -- the source file the rule added stays.
        target:set("configfiles", table.unpack(without("commonlibf4-plugin.cpp.in", target:get("configfiles"))))
        target:add("configfiles", path.join(os.projectdir(), "src/F4Multiplayer.rc.in"))
        target:add("configfiles", path.join(os.projectdir(), "src/commonlibf4-plugin.cpp.in"))
        target:add("files", path.join(target:configdir(), "F4Multiplayer.rc"))
    end)
    if tracy then
        add_deps("TracyClient")
        add_defines("F4MP_TRACY")
    end
end

-- standalone dedicated server
target("F4MPServer")
    set_kind("binary")
    add_deps("F4MPCommon")
    runmap()
    guarded_reads()
    analyze()
    werror()
    add_files("server/**.cpp")
    -- Windows version resource (server/F4MPServer.rc.in): the same product name and version as the plugin's
    if is_plat("windows") then
        add_rules("win.sdk.resource")
        set_configdir("$(builddir)/config/F4MPServer")
        add_configfiles("server/F4MPServer.rc.in")
        add_files("$(builddir)/config/F4MPServer/F4MPServer.rc")
    end

-- fake player for testing without a second copy of the game
target("F4MPBot")
    set_kind("binary")
    add_deps("F4MPCommon")
    runmap()
    guarded_reads()
    analyze()
    werror()
    add_files("bot/**.cpp")
    add_includedirs("src")  -- for headers with no game dependency, e.g. game/VehicleRide.h

-- unit tests for the protocol, the server and the game-free client logic (no game needed). Built by a
-- plain `xmake build`, so whatever runs the tests after a build never runs an old binary.
target("F4MPTests")
    set_kind("binary")
    add_deps("F4MPCommon")
    runmap()
    guarded_reads()
    analyze()
    werror()
    add_files("tests/**.cpp")
    if is_plat("windows") and get_config("toolchain") ~= "xwin" then
        add_files("tests/CallGuardTestHelpers.asm")  -- functions that break the calling convention, for CallGuardTests
    end
    -- The test files (over 230) took three quarters of a clean build (17 of 23 minutes on a hosted runner), most of it
    -- optimising test bodies that run once. Unoptimised, and with the standard headers every file re-read
    -- precompiled, they build in under a quarter of the time and the run takes as long as before (it waits on
    -- timers). F4MPCommon (the server and the protocol) is still built as it ships; the header-only client logic
    -- the tests include is compiled here, unoptimised.
    set_optimize("none")
    if is_plat("windows") and get_config("toolchain") ~= "xwin" then
        add_cxflags("/bigobj")  -- unoptimised, a test file with the simulated session in it passes the section limit (SimCrossTests.cpp)
    end
    set_pcxxheader("tests/pch.h")
    add_includedirs("src")  -- for headers with no game dependency, e.g. game/ShotLoops.h
    add_headerfiles("tests/**.h")
