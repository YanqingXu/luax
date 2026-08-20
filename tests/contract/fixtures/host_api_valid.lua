local requestId = 7
local result = rpc.await(requestId)
game.effect.emit("level-advanced")
return result
