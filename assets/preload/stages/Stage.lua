function onCreate()
	set3dDepth('camGame', -7.0)
	set3dDepth('camHUD', 5.0)

	set3dDepth('healthBar', 3.0)
	set3dDepth('healthBarBG', 3.0)
	set3dDepth('timeBar', 3.0)
	set3dDepth('timeBarBG', 3.0)
	set3dDepth('timeTxt', 3.0)

	set3dDepth('iconP1', 5.0)
	set3dDepth('iconP2', 5.0)
end

local heySteps = {
	28, 60, 92, 124, 156, 188, 190, 220, 252,
	284, 348, 380, 412, 444, 446, 476, 508
}

function onStepHit()
	if songName == 'bopeebo' then
		for _, step in ipairs(heySteps) do
			if curStep == step then
				triggerEvent('Play Animation', 'hey', 'bf')
				break
			end
		end
	end
end
