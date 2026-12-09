--[[
  UniversalPSM (by sincerity2103) — Thin UE4SS v3 Lua shim for UniversalPSM.dll.

  Responsibilities:
    1. Load and initialize `UniversalPSM.dll` via ABI-neutral `luaopen_UniversalPSM`
       (zero Lua C ABI coupling).
    2. Register UE4SS console commands:
         universalpsm_reload — reload UniversalPSM.ini immediately (takes effect next tick)
         universalpsm_status — write active hook, mode, and last plane PSM state to UniversalPSM.log
]]

local TAG = "[UniversalPSM] "

local function log(msg)
    print(TAG .. tostring(msg) .. "\n")
end

local function resolve_mod_dir()
    local src = debug and debug.getinfo and debug.getinfo(1, "S").source
    if type(src) ~= "string" then
        return nil
    end
    src = src:gsub("^@", ""):gsub("\\", "/")
    local scripts_dir = src:match("^(.*)/[^/]+$")
    if not scripts_dir then
        return nil
    end
    return scripts_dir:match("^(.*)/[^/]+$")
end

local mod_dir = resolve_mod_dir()
if not mod_dir then
    log("ERROR: Unable to resolve mod directory.")
    return
end

local dll_path = (mod_dir .. "/UniversalPSM.dll"):gsub("/", "\\")

local init_fn, init_err = package.loadlib(dll_path, "luaopen_UniversalPSM")
if not init_fn then
    log("ERROR: Failed loading UniversalPSM.dll: " .. tostring(init_err))
    return
end

local ok_init, run_err = pcall(init_fn)
if not ok_init then
    log("ERROR: luaopen_UniversalPSM failed: " .. tostring(run_err))
    return
end

log("Initialized UniversalPSM v1.1.1 by sincerity2103 — see UniversalPSM.log for status.")

local reload_fn = package.loadlib(dll_path, "lua_UniversalPSM_Reload")
local status_fn = package.loadlib(dll_path, "lua_UniversalPSM_Status")

if type(RegisterConsoleCommandHandler) == "function" then
    if type(reload_fn) == "function" then
        pcall(RegisterConsoleCommandHandler, "universalpsm_reload", function()
            local ok, err = pcall(reload_fn)
            if ok then
                log("Reloaded UniversalPSM.ini (applies immediately on next flight tick) — see UniversalPSM.log.")
            else
                log("ERROR: universalpsm_reload failed: " .. tostring(err))
            end
            return true
        end)
    end

    if type(status_fn) == "function" then
        pcall(RegisterConsoleCommandHandler, "universalpsm_status", function()
            pcall(status_fn)
            log("Wrote current status to UniversalPSM.log.")
            return true
        end)
    end
end
