function grant(playerId, requestId, amount, failAfterStage, seed)
    local balance, version = profile.load(playerId)
    local stream = random.new(seed)
    local bonus = random.integer(stream, 0, 2)
    local nextBalance = integer.add(balance, integer.add(amount, bonus))
    reward.stage(playerId, version, nextBalance)
    if failAfterStage then error("requested failure after staging") end
    return playerId, requestId, nextBalance, time.now_ms(), bonus
end
return true
