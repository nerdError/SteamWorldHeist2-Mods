-- ==== SWH2 Co-op (auto-appended) ====
do
	local coopScript = "{SCRIPT}"
	local C = Coop
	local function run(fn, ...) if C and C.safe then return C.safe(coopScript, fn, ...) end end
	local showIn = nil      -- frames until the owner labels of the whole crew are shown (counts once the camera is free)
	local lastSelected = nil

	local function busy() return IsCameraSequenceActive() or IsActionsOngoing() end
	local function playerTurn() return GetCurrentFaction() == GetPlayerFaction() end

	local function crew()
		local list, names = {}, {}
		local friends = GetFriendlyActors()
		if friends then
			for _, a in ipairs(friends) do
				local p = C.persona(GetEntityName(a), GetEntityDefinition(a))
				if p then
					list[#list + 1] = { actor = a, persona = p }
					names[#names + 1] = p
				end
			end
		end
		C.assign(names)
		return list
	end

	-- Owner modifier (its name shows the player in the bot's info) + assignment of new crewmates.
	local function refresh()
		local list = crew()
		for _, c in ipairs(list) do
			local owner = C.owner(c.persona)
			for i = 1, C.players do
				local mod = "coop_owner_" .. i
				local has = HasModifier(c.actor, mod)
				if i == owner and not has then AddModifier(c.actor, mod) elseif i ~= owner and has then RemoveModifier(c.actor, mod) end
			end
		end
		return list
	end

	local function label(actor, persona)
		if C.labelAlways then return end   -- the name tags are there all the time
		local owner = C.owner(persona)
		if owner then SpawnWorldText(actor, "worldtext_speak_important", "coop_owner_" .. owner) end
	end

	local function showAll()
		local list = refresh()
		if C.labelTurn then for _, c in ipairs(list) do label(c.actor, c.persona) end end
		lastSelected = GetSelectedActor()
	end

	local function selection()
		local sel = GetSelectedActor()
		if sel == lastSelected then return end
		lastSelected = sel
		if not sel then return end
		local p = C.persona(GetEntityName(sel), GetEntityDefinition(sel))
		if not p then return end
		if not C.owner(p) then refresh() end
		label(sel, p)
	end

	run(function() C.Enter(coopScript) end)

	-- Tests (the dll's control line "aicrew", Coop setting testAi): the game's own AI plays the crew as the AI ally
	-- faction townsfolk (friendly to the player, hostile to the enemies), like the AI allies of the rebel campaign.
	-- At the landing (OnCrewDeployed, before the first player turn's list is made) the crew goes to townsfolk, and a
	-- dummy (entity coop_ai_dummy, a crewmate added by the test install; modifier coop_ai_dummy: invulnerable, harmless,
	-- ignored by everyone, can't move) takes its place in the player's faction; the player's turn — only the dummy in it —
	-- is ended at once each time. The dll adds townsfolk to the turn order (it only gets the factions at a round's begin).
	-- Found on 2026-11-29 (west_caribbea_23): an empty player faction = mission lost; a non-crew dummy is left out of the
	-- player's turn (0 actors: stuck); SetActorFaction gives no turn by itself; SetCurrentFactionDone before a begun player
	-- turn closed the game; crew moved after its turn began lost its points with that turn's end.
	local aiDone, aiTick, aiEndedAt, aiDummy, aiTurn, aiOff = false, 0, -1000, nil, false, false
	local function aiSpawnDummy()
		if not C.netAiCrew or aiDummy then return end
		aiDummy = FindEntityWithName("coop_ai_dummy")
		if aiDummy then return end
		local crew = (GetActorsWithFaction(GetPlayerFaction()) or {})[1]
		if not crew then C.netWrite("# ai crew: no dummy (no crew)"); return end
		SpawnEntity("coop_ai_dummy", GetEntityPosition(crew), Vector.Left, "coop_ai_dummy")
		aiDummy = FindEntityWithName("coop_ai_dummy")
		if not aiDummy then C.netWrite("# ai crew: the dummy did not spawn"); return end
		AddModifier(aiDummy, "coop_ai_dummy")
	end
	local function aiHand()
		if aiDone or not C.netAiCrew then return end
		aiDone = true
		if not aiDummy then aiSpawnDummy() end
		local n = 0
		for _, a in ipairs(GetActorsWithFaction(GetPlayerFaction()) or {}) do
			if a ~= aiDummy then SetActorFaction(a, "townsfolk"); SetActorAlert(a, true); n = n + 1 end
		end
		if aiDummy then SetActorFaction(aiDummy, GetPlayerFaction()) end
		C.netWrite("# ai crew: " .. n .. " crewmate(s) moved to townsfolk (the game's AI plays them), dummy "
			.. (aiDummy and "in the player's faction" or "missing"))
	end
	local function aiCrew()
		if not C.netAiCrew or aiOff then return end
		aiTick = aiTick + 1
		if aiTick % 300 == 0 then
			C.netWrite("# ai crew: faction " .. tostring(GetCurrentFaction()) .. (aiTurn and "" or " (no player turn begun yet)")
				.. (IsActionsOngoing() and ", actions" or "") .. (IsCameraSequenceActive() and ", camera" or "")
				.. ", player " .. #(GetActorsWithFaction(GetPlayerFaction()) or {}) .. ", townsfolk " .. #(GetActorsWithFaction("townsfolk") or {}))
		end
		-- Only alerted actors get a turn (the turn manager 0x4845d0 reads the alert flag): the guest's crewmates lost it
		-- (2026-11-29, network test: the allies' turn there had no one, its rounds went apart from the host's).
		if aiDone and aiTick % 30 == 0 then
			for _, a in ipairs(GetActorsWithFaction("townsfolk") or {}) do SetActorAlert(a, true) end   -- a no-op when already alerted (0x393660)
		end
		-- The whole crew down: the dummy goes too, so the game ends the mission as lost (it kept the faction alive).
		if aiDone and aiDummy and #(GetActorsWithFaction("townsfolk") or {}) == 0 and not IsActionsOngoing() then
			C.netWrite("# ai crew: the crew is down: the dummy removed (mission lost)")
			local d = aiDummy
			aiDummy, aiOff = nil, true   -- C is read-only here
			DestroyEntity(d)
			return
		end
		if aiTurn and GetCurrentFaction() == GetPlayerFaction() and not IsActionsOngoing() and not IsCameraSequenceActive() then
			local left = 0
			for _, a in ipairs(GetActorsWithFaction(GetPlayerFaction()) or {}) do if a ~= aiDummy then left = left + 1 end end
			if left == 0 and aiTick - aiEndedAt > 60 then
				aiEndedAt = aiTick
				C.netWrite("# ai crew: the player's turn has only the dummy: ended")
				SetCurrentFactionDone()
			end
		end
	end

	local origCrewDeployed = OnCrewDeployed
	function OnCrewDeployed(...)
		showIn = 30
		run(aiHand)
		if origCrewDeployed then return origCrewDeployed(...) end
	end

	local origResume = OnMissionResume
	function OnMissionResume(...)
		run(C.Resume)
		showIn = 30
		if origResume then return origResume(...) end
	end

	local origTurnBegin = OnFactionTurnBegin
	function OnFactionTurnBegin(faction, ...)
		if faction == GetPlayerFaction() then showIn = 20; aiTurn = true; run(aiHand) end   -- aiHand: resumed inside a mission
		run(function() C.netWrite("turn " .. tostring(faction) .. (faction == GetPlayerFaction() and " player" or "")) end)
		if origTurnBegin then return origTurnBegin(faction, ...) end
	end

	-- Input lock: only the device of the selected bot's owner may play (everyone during cutscenes/dialogue and
	-- enemy turns). A muted press shows whose bot it is.
	local frame, blockedShown, over = 0, -1000, false
	local function lockInput()
		local owner, sel = nil, nil
		if not over and playerTurn() and not IsCameraSequenceActive() then
			sel = GetSelectedActor()
			local p = sel and C.persona(GetEntityName(sel), GetEntityDefinition(sel))
			if p and not C.owner(p) then refresh() end
			owner = p and C.owner(p)
		end
		C.input(owner)
		frame = frame + 1
		if frame % 15 == 0 and C.blockedPress() and owner and frame - blockedShown > 90 then
			blockedShown = frame
			SpawnWorldText(sel, "worldtext_speak_important", "coop_owner_" .. owner)
		end
	end

	-- Netplay test: the state of every actor whenever the actions in progress are over.
	local netBusy = false
	local function netWatch()
		if not C.netLog then return end
		if IsActionsOngoing() then netBusy = true; return end
		if not netBusy then return end
		netBusy = false
		local list = {}
		for _, a in ipairs(GetAllActors() or {}) do list[#list + 1] = { a, GetEntityPosition(a), GetActorHealth(a), GetEntityDirection(a) } end
		C.netState(list)
	end

	local function actorById(id)
		if not id then return nil end
		for _, a in ipairs(GetAllActors() or {}) do if tonumber(tostring(a)) == id then return a end end
		return nil
	end

	local netApi = { IsActionsOngoing = IsActionsOngoing, GetAllActors = GetAllActors, GetEntityPosition = GetEntityPosition,
		GetEntityDirection = GetEntityDirection, SetEntityDirection = SetEntityDirection,
		SetEntityPosition = SetEntityPosition, GetActorHealth = GetActorHealth, SetActorHealth = SetActorHealth,
		KillObject = KillObject, Vector = Vector, CameraPanToEntity = CameraPanToEntity,
		SetCameraTargetEntity = SetCameraTargetEntity, ClearCameraTarget = ClearCameraTarget, actorById = actorById }

	-- Netplay test: dialogue for the autopilot (it clicks through while this says so).
	local convoAt, frameNo = nil, 0
	if C and C.netTest and StartConversation then
		local origConversation = StartConversation
		function StartConversation(name, ...)
			convoAt = frameNo
			return origConversation(name, ...)
		end
	end
	local netOver, crewSeen = false, false
	local function netOverCheck()   -- crew seen alive, now none left: the mission is lost (no Lua callback for that)
		if netOver then return end
		local crew = GetFriendlyActors()
		if crew and #crew > 0 then crewSeen = true; return end
		if not crewSeen then return end
		netOver = true
		C.netWrite("# mission over: crew lost")
	end

	-- A dialogue lasts from StartConversation while its camera sequence runs (at least 120 frames): told apart from a
	-- mere camera move, which no longer holds a live guest's replay (netplay.c CutsceneHold).
	local talking = false
	local function netCutscene()
		frameNo = frameNo + 1
		-- A pan of our own to the other player's action is no mission cutscene (the replay would wait for it).
		local ourPan = C.netFocus(frameNo, netApi)
		local active = IsCameraSequenceActive()
		local camera = active and not ourPan
		if convoAt ~= nil and frameNo - convoAt < 120 then talking = true
		elseif talking and not active then talking = false end
		C.netCutscene(camera or talking, talking and "conversation" or (camera and "camera" or nil))
	end

	-- Netplay: the crew for the owner split and the HUD status, twice a second.
	local function netCrew()
		if frameNo % 30 ~= 0 then return end
		local list, all = {}, crew()
		for _, c in ipairs(all) do list[#list + 1] = { id = tonumber(tostring(c.actor)), persona = c.persona } end
		C.netCrew(list)
		C.netStatus({ AddManualCounter = AddManualCounter, RemoveCounter = RemoveCounter, player = playerTurn(),
			SpawnWorldText = SpawnWorldText, TutorialPopup = TutorialPopup, actorById = actorById })
		if C.labelAlways and C.netRole and not over then C.netTags(all, frameNo, { SpawnWorldText = SpawnWorldText }) end
	end


	local origVictory = OnMissionVictory
	function OnMissionVictory(...)
		over = true
		run(C.input, nil)
		if C.netLog and not netOver then netOver = true; run(C.netWrite, "# mission over: victory") end
		if C.netLog then run(C.netWrite, "won") end   -- host: the guest's game ends its battle too (netplay.c FollowVictory)
		if C.netRole == "guest" then run(C.netMapWaitMark) end   -- the world map then says it waits for the host
		if origVictory then return origVictory(...) end
	end

	local origUpdate = OnUpdate
	function OnUpdate(...)
		run(lockInput)
		run(netWatch)
		if C.netLog then
			run(C.netFix, netApi); run(netCutscene); run(aiCrew); run(netOverCheck); run(netCrew)
			if not over then run(C.netWon, frameNo, { EndMissionInVictory = EndMissionInVictory }) end
			run(C.netMove, frameNo, { SpawnEntity = SpawnEntity, DestroyEntity = DestroyEntity, SpawnWorldText = SpawnWorldText,
				FindEntityWithName = FindEntityWithName, Vector = Vector })
		else run(C.netClearStatus, RemoveCounter) end   -- a save from a network game keeps its status lines
		run(function()
			if busy() or not playerTurn() then return end
			if showIn then
				showIn = showIn - 1
				if showIn <= 0 then
					showIn = nil
					showAll()
				end
			elseif C.labelSelect then
				selection()
			end
		end)
		if origUpdate then return origUpdate(...) end
	end
end
