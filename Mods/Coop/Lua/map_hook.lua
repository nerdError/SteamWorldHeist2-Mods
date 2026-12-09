-- ==== SWH2 Co-op (auto-appended) ====
-- World map: a network guest back from a won battle is told it waits for the host's next mission (coop.lua
-- C.netMapWait; it joins that one by itself). Own work first, then the original: another mod's hook (CheatMenu) may loop forever inside it.
do
	local origEnterMap = OnEnterMap
	function OnEnterMap(...)
		if Coop and Coop.safe and Coop.netMapWait then Coop.safe("worldmap", Coop.netMapWait, TutorialPopup) end
		if origEnterMap then return origEnterMap(...) end
	end
end
