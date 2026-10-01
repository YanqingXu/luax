local function calculateBalance(balance, amount, bonus)
    return integer.add(integer.add(balance, amount), bonus)
end
function grant(playerId, requestId, amount, failAfterStage, seed)
    local balance, version = profile.load(playerId)
    local stream = random.new(seed)
    local bonus = random.integer(stream, 0, 2)
    local nextBalance = calculateBalance(balance, amount, bonus)
    reward.stage(playerId, version, nextBalance)
    if failAfterStage then error("requested failure after staging") end
    return playerId, requestId, nextBalance, time.now_ms(), bonus
end

function probe_sync(playerId, requestId, amount, failAfterStage, seed, balance, version)
    if amount < 0 then error("synchronous business rejection") end
    if failAfterStage then error("synchronous requested failure") end
    return playerId, requestId, balance, time.now_ms(), 0
end
function probe_bad_response(playerId, requestId)
    return playerId, requestId
end
function grant_multi(playerId, requestId, amount, failAfterStage, seed)
    local balance, version = profile.load(playerId)
    local stream = random.new(seed)
    local bonus = random.integer(stream, 0, 2)
    local nextBalance = integer.add(balance, integer.add(amount, bonus))
    reward.stage(playerId, version, nextBalance)
    local repeatedBalance, repeatedVersion = profile.load(playerId)
    if repeatedBalance ~= balance or repeatedVersion ~= version then error("second Await profile divergence") end
    if failAfterStage then error("requested failure after second Await") end
    timer.wait_ms(40)
    return playerId, requestId, nextBalance, time.now_ms(), bonus
end
return true
