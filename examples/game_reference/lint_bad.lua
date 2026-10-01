-- Expected diagnostics: missing capability, discarded Await, domain arithmetic, Host type mismatch.
function invalid(playerId)
    local balance, version = profile.load(playerId)
    profile.load(playerId)
    local invalidId = playerId + 1
    reward.stage("not-a-PlayerId", version, balance)
    return invalidId
end
return true
