-- Lista de los colores originales de Philly
local phillyLightsColors = { '31A2FD', '31FD8C', 'FB33F5', 'FD4531', 'FBA633' }

function onBeatHit()
	-- Cambia de color cada 4 beats (1 compás)
	if curBeat % 4 == 0 and curBeat > 4 then
		-- Guarda el color random en una variable
		local windowColor = phillyLightsColors[getRandomInt(1, 5)]
		-- Hace que la ventana sea visible
		setProperty('window.alpha', 1)
		-- Cambia el color de la ventana
		setProperty('window.color', windowColor)
		-- Hace que la ventana sea semi-transparente
		doTweenAlpha('windowAlphaTween', 'window', 0, 1.75, 'linear')
	end
end
