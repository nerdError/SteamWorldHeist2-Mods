-- ==== SWH2 Co-op (auto-appended) ====
-- Bar / shop of a network game: the other player's captain walks here too (coop.lua C.ghost; positions relayed by the
-- Coop dll, netplay/32_ghost.c).
do
	local coopScript = "{SCRIPT}"
	local C = Coop
	local E
	local origUpdate = OnUpdate
	function OnUpdate(...)
		E = E or { FindEntityWithName = FindEntityWithName, GetEntityPosition = GetEntityPosition, SetEntityPosition = SetEntityPosition,
			SetEntityDirection = SetEntityDirection, SpawnEntity = SpawnEntity, DestroyEntity = DestroyEntity,
			SpawnWorldText = SpawnWorldText, AnimationInput = AnimationInput, Vector = Vector }
		if C and C.safe and C.ghost then C.safe(coopScript, C.ghost, coopScript, E) end
		if origUpdate then return origUpdate(...) end
	end
end
