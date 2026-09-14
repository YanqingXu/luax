-- Run with: luax examples/standard_libraries.lua
local packet = json.decode('{"id":9007199254740993,"values":[10,20,30]}')
local text = utf8.char(20013, 25991)
assert(utf8.validate(text) and utf8.len(text) == 2)

local stream = random.new(42)
local replay = random.clone(stream)
local sum = 0
for _, value in ipairs(packet.values) do
    assert(random.integer(stream, 1, 100) == random.integer(replay, 1, 100))
    sum = sum + value
end

local serialized = json.encode(packet)
local encoded = codec.base64urlencode(serialized)
assert(buffer.tostring(codec.base64urldecode(encoded)) == serialized)
assert(time.now_ms() == time.now_ms())
log.info('packet.processed', { id = packet.id, sum = sum, text = text })
assert(debug.info(1).line > 0)
return serialized, encoded, sum, time.format_utc(0)
