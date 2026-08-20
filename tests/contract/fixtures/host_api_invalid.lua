playerId = 7
local handle = io.open("state.txt")
local roll = math.random()
rpc.await(playerId)
local nextId = playerId + 1
game.effect.emit("unauthorized")
return handle, roll, nextId
