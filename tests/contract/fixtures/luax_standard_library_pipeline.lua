local stream = random.new(123456789)
local checksum = 0
local id_sum = 0
local delta_sum = 0
local codepoints = 0
local first_time = time.now_ms()
for i = 1, 1000 do
    local packet = {
        id = 9007199254740992 + i,
        name = utf8.char(20013, 25991),
        samples = json.array({ i, -i }),
        delta = random.integer(stream, -1000, 1000),
    }
    local wire = json.encode(packet)
    local decoded_bytes = codec.base64urldecode(codec.base64urlencode(wire))
    assert(codec.hexencode(decoded_bytes) == codec.hexencode(wire))
    local decoded = json.decode(buffer.tostring(decoded_bytes))
    assert(decoded.id == packet.id and type(decoded.id) == 'integer')
    assert(decoded.samples[1] == i and decoded.samples[2] == -i)
    assert(utf8.validate(decoded.name))
    assert(json.encode(decoded) == wire)
    codepoints = codepoints + utf8.len(decoded.name)
    id_sum = id_sum + decoded.id
    delta_sum = delta_sum + decoded.delta
    for byte = 1, #wire do
        checksum = (checksum * 131 + string.byte(wire, byte)) % 1000000007
    end
end
local ok, message = pcall(function() error('expected pipeline error') end)
assert(not ok and string.find(message, 'expected pipeline error') ~= nil)
assert(string.find(debug.traceback('pipeline recovered'), 'pipeline recovered') ~= nil)
assert(debug.info(1).line > 0 and time.now_ms() == first_time)
log.info('pipeline.complete', { count = 1000, id_sum = id_sum, checksum = checksum })
return json.encode({ count = 1000, id_sum = id_sum, delta_sum = delta_sum,
                     codepoints = codepoints, checksum = checksum, clock_stable = true })
