-- 预期诊断：缺少能力、丢弃 Await、领域算术以及 Host 类型不匹配。
function invalid(playerId)
    local balance, version = profile.load(playerId)
    profile.load(playerId)
    local invalidId = playerId + 1
    reward.stage("not-a-PlayerId", version, balance)
    return invalidId
end
return true
