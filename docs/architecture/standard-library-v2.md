# Luax standard-library expansion

This independent iteration follows the Integration RC scope. It adds seven libraries to
the Luax product configuration; it does not promise the standard-library surface of a
particular Lua release. Existing integer and `math.random` semantics are unchanged.

## Script interfaces

| Library | Interface | Contract |
|---|---|---|
| `debug` | `info(level = 1)`, `traceback(message = nil, level = 1)` | Read-only script-frame metadata, at most 32 frames from the current module. |
| `time` | `now_ms()`, `parse_utc(text)`, `format_utc(ms)` | Exact signed Unix milliseconds; pure UTC conversion and an explicitly granted clock. |
| `log` | `debug/info/warn/error(event, fields = nil)` | Detached structured diagnostic records; an explicitly granted sink. |
| `utf8` | `validate`, `len`, `char`, `codepoint`, `codes`, `offset` | Strict UTF-8 scalar values and one-based byte positions. |
| `json` | `encode`, `decode`, `array`, `object`, `null` | General data interchange with explicit Luax value mapping. |
| `codec` | `hexencode/hexdecode`, `base64encode/base64decode`, `base64urlencode/base64urldecode` | Strict binary/text encoding. |
| `random` | `new(seed)`, `number(stream)`, `integer(stream, min, max)`, `clone(stream)` | Independent deterministic SplitMix64 streams. |

All library tables and their environment bindings are protected. Data containers created
by a library retain the mutability specified below.

### Diagnostics, time and logging

`debug.info` returns a read-only `{source, line, name}` table, or nil for an unavailable
level. Levels count script frames, starting at one. Cross-module frames are omitted;
absolute filesystem paths are reduced to logical names. Locals, upvalues, registry,
function objects and mutable VM state are not exposed. Error frames are captured before
stack unwinding and returned through `Error::stackFrames()`. Capture and formatting obey
`RuntimeConfig::maxDiagnosticBytes`; `diagnosticsTruncated()` reports incomplete snapshots.
Failure to attach diagnostics preserves the original error.

UTC text is exactly `YYYY-MM-DDTHH:mm:ss.sssZ`, using the proleptic Gregorian calendar,
years 0001 through 9999, and no leap seconds. Invalid dates, extra precision, offsets and
non-integer milliseconds are rejected. This is a deliberately narrow
[RFC 3339](https://www.rfc-editor.org/rfc/rfc3339) subset. `now_ms()` takes no arguments;
its provider is called at most once during each call/dispatch/resume execution segment.
The first result, including failure, is cached only for that segment. Resuming a
continuation starts a fresh clock cache without refilling execution budgets.

Log fields use string keys and boolean, integer, finite number or string values. There
are at most 32 fields; traversal reads raw table entries and never invokes metamethods.
Fields are sorted by key before delivery. Each record is limited by `maxDiagnosticBytes`
and charged against Host diagnostic, copy and native-work budgets before delivery.
Logical accounting uses 16 record bytes plus event bytes, 16 bytes per field, key bytes,
and either string bytes or 9 bytes per scalar, independent of C++ object layout.
The sink owns the detached record. A full queue returns false to the runtime, increments
`metricsSnapshot().host.logRecordsDropped`, and returns no delivery acknowledgement to
the script. Accepted records increment `logRecordsAccepted`. This is not a reliable
audit or transactional effect channel.

### Text, JSON and binary data

UTF-8 rejects overlong encodings, surrogates, incomplete sequences and values above
U+10FFFF. `validate(s)` returns true or `false, bad_byte`; `len(s, i = 1, j = -1)` returns
a codepoint count or `nil, bad_byte`. `codepoint(s, i = 1, j = i)` returns codepoints;
`char(...)` builds a string; `codes(s)` iterates byte positions and codepoints;
`offset(s, n, i)` locates a codepoint boundary. Negative indices count bytes from the end.
Malformed data in codepoint/codes/offset is an error. These interfaces do not implement
grapheme segmentation, normalization or locale-dependent casing.

JSON uses [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259) syntax with strict Luax mapping:

- Integer tokens without a decimal point or exponent become exact int64; overflow is
  rejected. Other numeric tokens become finite number values. Encoding preserves number
  identity, including `1.0` and `-0.0`, and emits every integer decimal digit.
- `json.null` is an immutable internal sentinel. Nil does not silently become null.
  `array(t)` and `object(t)` create marked shallow copies; omitted arguments create empty
  marked tables. Decoding preserves container kind. Unmarked empty tables encode as
  objects, and unmarked dense positive integer-key tables as arrays.
- Objects have string keys; duplicate input keys, mixed keys, array holes, cycles,
  malformed UTF-8, unpaired escaped surrogates, NaN and infinity are errors. Encoding
  uses raw contents and stable bytewise key ordering, without claiming JCS conformance.
- Tagged scalars, buffers, handles and functions are unsupported JSON values. Domain IDs
  require explicit conversion. Consumers that cannot represent int64 must agree on an
  explicit string representation; Luax does not silently round IDs.

`RuntimeConfig::standardLibraries` defaults to 1 MiB JSON input and output, depth 32 and
4096 nodes. Configurable hard ceilings are 64 MiB, depth 64 and 1,048,576 nodes. Script
code cannot increase Host limits. GC-rooted temporary builders publish only the final
root result; failed partial trees remain collectable.

Codec encoders accept string or buffer and return ASCII string; decoders accept string
and return buffer. Hex output is lowercase and decoding accepts either case. Standard
Base64 requires canonical padding, while Base64URL forbids padding. Whitespace, foreign
alphabet characters, malformed padding and nonzero unused tail bits are rejected.
Tests include [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648) vectors and all-byte
round trips. Expanded output is subject to the existing string/buffer limits.

Random streams require an int64 seed interpreted as its 64-bit pattern. `number` returns
a number in [0, 1), and `integer` samples the inclusive int64 range without modulo bias.
Cloning copies the current state. Streams cannot be forged from writable buffers, do
not share state with `math.random`, and are not cryptographic random sources. Every
rejection sample consumes native work.

## Host integration

```cpp
#include <luax/Runtime.hpp>

struct BusinessClock final : luax::ClockProvider {
    luax::Result<std::int64_t> nowMilliseconds() override { return 1700000000000LL; }
};

// After compile/load and before any module or FunctionHandle execution:
// auto configured = isolate.configureStandardServices(module,
//     luax::StandardServices{std::make_shared<BusinessClock>(), logSink});
```

At least one backend is required when configuring. Validation failure does not consume
the configuration opportunity. Successful configuration is immutable; the first actual
execution also seals an unconfigured module. Missing services fail explicitly, while
pure UTC conversions remain usable. Module generations isolate grants and unloading
releases them. All callbacks and backend destruction reject runtime reentry.

`ClockProvider` and `LogSink` are owner-thread callbacks. A sink must not block or retain
VM references. Callback exceptions are normalized. Provider error code, stop reason and
budget are preserved; external diagnostic metadata is bounded before caching.

Development tools may explicitly call `makeDevelopmentStandardServices()` from
`<luax/DevelopmentServices.hpp>`, linked with `Luax::DevelopmentRuntime`. It supplies a
system clock and asynchronous stderr sink with a 256-record/1 MiB queue. Submission
uses a nonblocking try-lock; destroying the adapter drains and joins its output thread,
so tool shutdown can wait for stderr. Control characters are escaped in log records.
Production Runtime never installs these backends implicitly.

The CLI defaults to `--profile strict` and injects development services. `--profile compat`
selects the previous configuration explicitly. Script results go to stdout and logs to
stderr. Run `luax examples/standard_libraries.lua` for a combined workload.

## Verification and later candidates

Contracts cover semantic vectors, resources, GC/OOM cleanup, module lifetimes, callback
reentry, clock cache renewal on resume, and installed SDK consumption. New functionality
uses `StandardLibraryV2`, `CostModelV2` and `RuntimeV2` evidence. The frozen v1 descriptors
remain unchanged; LUX3 bytecode format remains unchanged. This development evidence does
not assert completion of external Integration RC release gates.

The following remain **planned, not implemented**: collections; task waits/cancellation;
controlled module imports; typed serde; math3d; authorized filesystem/path/environment
tools; and a trusted interactive debugger. In particular, time has no sleep API.
