local strikeDuration = 0

function onUpdate(elapsed)
	if strikeDuration > 0 then
		strikeDuration = strikeDuration - elapsed
		if strikeDuration <= 0 then
			objectPlayAnimation('bg', 'idle', true)
		end
	end
end

function bgLight()
	objectPlayAnimation('bg', 'light', true)
	playAnim('gf', 'scared', true)
	playAnim('boyfriend', 'scared', true)
	strikeDuration = 1.0
end

function onStepHit()
	if songName == 'spookeez' then
		if curStep == 16 then
			bgLight()
		end
		if curStep == 576 then
			bgLight()
		end
		if curStep == 640 then
			bgLight()
		end
		if curStep == 704 then
			bgLight()
		end
		if curStep == 768 then
			bgLight()
		end
		if curStep == 832 then
			bgLight()
		end
		if curStep == 896 then
			bgLight()
		end
	end
end
