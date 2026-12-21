local ghostPoolSize = 4
local ghostInterval = 24 / 60
local ghostTimer = 0
local isSpirit = false
local trailAlphas = { 0.093, 0.162, 0.231, 0.3 }
local trailData = {}

function onCreate()
    setCameraShader("camGame", "wave", 2.0, 2.0, 2.0)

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

function onCreatePost()
    if getProperty('dad.curCharacter') == 'spirit' then
        isSpirit = true
        local img = getProperty('dad.imageFile')
        local dadOrder = getObjectOrder('dadGroup')
        local sx = getProperty('dad.scale.x')
        local sy = getProperty('dad.scale.y')
        local flip = getProperty('dad.flipX')
        for i = 1, ghostPoolSize do
            local tag = 'spiritGhost' .. i
            makeAnimatedLuaSprite(tag, img, 0, 0)
            setProperty(tag .. '.antialiasing', false)
            setProperty(tag .. '.scale.x', sx)
            setProperty(tag .. '.scale.y', sy)
            setProperty(tag .. '.flipX', flip)
            setProperty(tag .. '.alpha', trailAlphas[i])
            setProperty(tag .. '.visible', false)
            addLuaSprite(tag, false)
            setObjectOrder(tag, dadOrder - (ghostPoolSize + 1 - i))
            trailData[i] = { active = false, x = 0, y = 0, flipX = flip, frame = '', offX = 0, offY = 0 }
        end
    end
end

local function stepSpiritTrail()
    for i = 1, ghostPoolSize - 1 do
        local src = trailData[i + 1]
        local dst = trailData[i]
        dst.active = src.active
        dst.x = src.x
        dst.y = src.y
        dst.flipX = src.flipX
        dst.frame = src.frame
        dst.offX = src.offX
        dst.offY = src.offY
    end

    local newest = trailData[ghostPoolSize]
    newest.active = true
    newest.x = getProperty('dad.x')
    newest.y = getProperty('dad.y')
    newest.flipX = getProperty('dad.flipX')
    newest.frame = getProperty('dad.animation.frameName')
    newest.offX = getProperty('dad.offset.x')
    newest.offY = getProperty('dad.offset.y')

    for i = 1, ghostPoolSize do
        local d = trailData[i]
        local tag = 'spiritGhost' .. i
        if d.active and d.frame ~= '' then
            setProperty(tag .. '.x', d.x)
            setProperty(tag .. '.y', d.y)
            setProperty(tag .. '.flipX', d.flipX)
            setProperty(tag .. '.animation.frameName', d.frame)
            setProperty(tag .. '.offset.x', d.offX)
            setProperty(tag .. '.offset.y', d.offY)
            setProperty(tag .. '.visible', true)
        end
    end
end

function onUpdate(elapsed)
    if not isSpirit then return end

    ghostTimer = ghostTimer + elapsed
    if ghostTimer >= ghostInterval then
        ghostTimer = ghostTimer - ghostInterval
        stepSpiritTrail()
    end
end
