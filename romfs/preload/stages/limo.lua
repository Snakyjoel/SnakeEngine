function onCreate()
	makeLuaSprite('car', 'stages/mom/fastCarLol', -2000, 0)
	scaleObject('car', 1.2, 1.2)
	addLuaSprite('car', true)

	precacheSound('carPass')

	set3dDepth('camGame', -7.0)
	set3dDepth('gf', -2.0)
	set3dDepth('camHUD', 5.0)

	set3dDepth('healthBar', 3.0)
	set3dDepth('healthBarBG', 3.0)
	set3dDepth('timeBar', 3.0)
	set3dDepth('timeBarBG', 3.0)
	set3dDepth('timeTxt', 3.0)

	set3dDepth('iconP1', 5.0)
	set3dDepth('iconP2', 5.0)
end

local nextCar = math.random(8, 12)
local danced = false

function onBeatHit()
	if curBeat >= nextCar then
		setProperty('car.x', -2000)
		playSound('carPass', 0.5)
		doTweenX('car', 'car', 2000, 0.5, 'linear')
		nextCar = curBeat + 40
	end

	danced = not danced
	local anim = danced and 'bg dancer sketch PINKR' or 'bg dancer sketch PINKL'
	for i = 0, 3 do
		playAnim('limoDancer' .. i, anim, true)
	end
end
