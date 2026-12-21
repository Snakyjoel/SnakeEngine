local bgpath = 'stages/school/school'
hasCreeps = false

function onCreate()
    if dadName == 'senpai-angry' then
        hasCreeps = true
    else
        hasCreeps = false
    end

    local girlsframerate = 8
    local pixelScale = 6
    local girlsspacing = 500
    local girlsY = 10
    local girlsXoffset = -265
    local pxOffset = math.floor(girlsXoffset + 0.5) * pixelScale
    local pyOffset = math.floor(girlsY + 0.5) * pixelScale
    for i = 1, 3 do
        makeAnimatedLuaSprite('girl1-' .. i, bgpath, 430 + pxOffset + girlsspacing * i, pyOffset)
        addAnimationByPrefix('girl1-' .. i, 'danceLeft', 'girl1idleleft', girlsframerate, false)
        addAnimationByPrefix('girl1-' .. i, 'danceRight', 'girl1idleright', girlsframerate, false)
        addAnimationByPrefix('girl1-' .. i, 'idle', 'girl1loveidle', girlsframerate - 1, false)
        setScrollFactor('girl1-' .. i, 1.0, 1.0)
        setProperty('girl1-' .. i .. '.antialiasing', false)
        scaleObject('girl1-' .. i, pixelScale, pixelScale)
        addLuaSprite('girl1-' .. i, false)

        makeAnimatedLuaSprite('girl2-' .. i, bgpath, 680 + pxOffset + girlsspacing * i, pyOffset)
        addAnimationByPrefix('girl2-' .. i, 'danceLeft', 'girl2idleleft', girlsframerate, false)
        addAnimationByPrefix('girl2-' .. i, 'danceRight', 'girl2idleright', girlsframerate, false)
        addAnimationByPrefix('girl2-' .. i, 'idle', 'girl2loveidle', girlsframerate - 1, false)
        setScrollFactor('girl2-' .. i, 1.0, 1.0)
        setProperty('girl2-' .. i .. '.antialiasing', false)
        scaleObject('girl2-' .. i, pixelScale, pixelScale)
        addLuaSprite('girl2-' .. i, false)

        if hasCreeps then
            playAnim('girl1-' .. i, 'danceLeft', true)
            playAnim('girl2-' .. i, 'danceLeft', true)
        else
            playAnim('girl1-' .. i, 'idle', true)
            playAnim('girl2-' .. i, 'idle', true)
        end
    end

    set3dDepth('camGame', -7.0)
    for i = 1, 3 do
        set3dDepth('girl1-' .. i, -3.0)
        set3dDepth('girl2-' .. i, -3.0)
    end

    set3dDepth('camHUD', 5.0)

    set3dDepth('healthBar', 3.0)
    set3dDepth('healthBarBG', 3.0)
    set3dDepth('timeBar', 3.0)
    set3dDepth('timeBarBG', 3.0)
    set3dDepth('timeTxt', 3.0)

    set3dDepth('iconP1', 5.0)
    set3dDepth('iconP2', 5.0)
end

function onBeatHit()
    if hasCreeps then
        creepsDance()
    else
        loveDance()
    end
end

danceDir = true
function creepsDance()
    danceDir = not danceDir;
    if danceDir then
        for i = 1, 3 do
            playAnim('girl1-' .. i, 'danceRight', true);
            playAnim('girl2-' .. i, 'danceRight', true);
        end
    else
        for i = 1, 3 do
            playAnim('girl1-' .. i, 'danceLeft', true);
            playAnim('girl2-' .. i, 'danceLeft', true);
        end
    end
end

function loveDance()
    danceDir = not danceDir
    if danceDir then
        for i = 1, 3 do
            playAnim('girl1-' .. i, 'idle', true);
        end
    else
        for i = 1, 3 do
            playAnim('girl2-' .. i, 'idle', true);
        end
    end
end
