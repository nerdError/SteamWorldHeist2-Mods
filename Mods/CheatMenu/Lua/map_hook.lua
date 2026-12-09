-- ==== SWH2 CheatMenu world map (auto-appended) ====
-- The map has no OnUpdate: a loop started from OnEnterMap polls the command file (Cheats.Poll). It runs after the
-- original handler (and any other mod's hook) has returned, and ends when the next OnEnterMap starts a new loop.
do
	local C = Cheats
	local function run(fn, ...) if C and C.safe then return C.safe("worldmap", fn, ...) end end
	local function missionEntity(id) return FindEntityWithDefinition("wm_mission_" .. id) end
	local actions = {
		give = function(item) GiveItem(item, true) end,
		-- Puts the mission icon next to the ship (sail into it to start it) unless it is already on the map.
		mission = function(id)
			local p = GetPlayer()
			if not missionEntity(id) then SpawnMission(id, GetEntityPosition(p) + Vector(350, 0), GetEntityWorldMapDepth(p)) end
		end,
		-- Teleports the ship next to the mission icon (same offset worldmap.lua uses for its scripted jumps).
		teleport = function(id)
			local m = missionEntity(id)
			if not m then C.log("teleport: mission " .. id .. " is not on the map"); return end
			SetEntityPosition(GetPlayer(), GetEntityPosition(m) + Vector(500, 700))
		end,
	}
	local loopId = 0 -- Cheats is a read-only table in this sandbox, so the loop counter lives here
	local origEnterMap = OnEnterMap
	function OnEnterMap(...)
		local r = nil
		if origEnterMap then r = origEnterMap(...) end
		loopId = loopId + 1
		local token = loopId
		run(C.Enter, "worldmap")
		while loopId == token do
			Wait(0.3)
			local cmds = nil
			run(function() cmds = C.Poll() end)
			if cmds then
				for _, c in ipairs(cmds) do
					local fn = actions[c.cmd]
					if not fn then run(C.report, c.id, c.cmd, "unknown")
					else run(C.report, c.id, c.cmd, run(fn, c.arg) and "ok" or "error") end
				end
			end
		end
		return r
	end
end
