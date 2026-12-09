-- ==== SWH2 CheatMenu world map (auto-appended) ====
-- The map has no OnUpdate. CheatMenu's exe patch queues a call of OnCheatTick on the map's script queue, only
-- when the tool signaled a new command (each queued call makes the map UI flicker). The queue is serial: OnCheatTick must never Wait (a waiting call blocks every later script call, incl. the
-- map load). Cheats is read-only in this sandbox, so state lives in locals here.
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
	}
	local entered = false
	local origEnterMap = OnEnterMap
	function OnEnterMap(...)
		entered = false
		if origEnterMap then return origEnterMap(...) end
	end
	function OnCheatTick()
		if not entered then entered = true; run(C.Enter, "worldmap") end
		local cmds = nil
		run(function() cmds = C.Poll() end)
		if not cmds then return end
		for _, c in ipairs(cmds) do
			local fn = actions[c.cmd]
			if not fn then run(C.report, c.id, c.cmd, "unknown")
			else run(C.report, c.id, c.cmd, run(fn, c.arg) and "ok" or "error") end
		end
	end
end
