#include <luax/Runtime.hpp>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "Standard services: " << message << '\n';
        std::exit(1);
    }
}
struct Clock final : luax::ClockProvider {
    int calls = 0;
    int mode = 0;
    luax::Isolate isolate;
    luax::ModuleHandle module;
    luax::Result<std::int64_t> nowMilliseconds() override {
        ++calls;
        if (mode == 1)
            return std::unexpected(
                luax::Error(luax::ErrorCode::invalid_state, luax::ErrorPhase::execution, "clock unavailable"));
        if (mode == 2)
            throw std::runtime_error("backend implementation detail");
        if (mode == 3) {
            auto result = isolate.call(module);
            require(!result && result.error().code() == luax::ErrorCode::invalid_state, "clock reentry denied");
        }
        return 1700000000000LL + calls;
    }
};
struct Sink final : luax::LogSink {
    std::vector<luax::LogRecord> records;
    bool accept = true, throws = false;
    bool tryEmit(luax::LogRecord record) override {
        if (throws)
            throw std::runtime_error("sink implementation detail");
        if (!accept)
            return false;
        records.push_back(std::move(record));
        return true;
    }
};
struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;
    std::shared_ptr<Clock> clock = std::make_shared<Clock>();
    std::shared_ptr<Sink> sink = std::make_shared<Sink>();
    explicit Fixture(luax::RuntimeConfig config = {}) {
        auto r = luax::Runtime::create(std::move(config));
        require(r.has_value(), "runtime");
        runtime = std::move(*r);
        auto i = runtime->createIsolate();
        require(i.has_value(), "isolate");
        isolate = *i;
        auto m = isolate.compile(R"lua(
            function now() return time.now_ms(), time.now_ms() end
            function caught() local a=pcall(time.now_ms) local b=pcall(time.now_ms) return a,b end
            function dates()
                assert(time.format_utc(0) == '1970-01-01T00:00:00.000Z')
                assert(time.format_utc(-1) == '1969-12-31T23:59:59.999Z')
                assert(time.parse_utc('0001-01-01T00:00:00.000Z') == -62135596800000)
                assert(time.parse_utc('9999-12-31T23:59:59.999Z') == 253402300799999)
                assert(time.format_utc(time.parse_utc('2000-02-29T12:34:56.789Z')) == '2000-02-29T12:34:56.789Z')
                for _,s in ipairs({'1900-02-29T00:00:00.000Z','2000-02-29T00:00:60.000Z',
                    '0000-01-01T00:00:00.000Z','2000-01-01T00:00:00Z','2000-01-01T00:00:00.000+00:00'}) do
                    assert(not pcall(time.parse_utc,s))
                end
                assert(not pcall(time.format_utc,253402300800000))
                assert(not pcall(time.format_utc,-62135596800001))
                return true
            end
            function emit() log.info('event',{id=9007199254740993,ok=true,ratio=1.5,text='payload'}) return 17 end
            function invalid_logs()
                assert(not pcall(log.info,'x',{nested={}}))
                assert(not pcall(log.info,'x',{[1]='value'}))
                assert(not pcall(log.info,'x',{n=math.huge}))
                assert(not pcall(function() time.now_ms=nil end))
                assert(not pcall(function() log.info=nil end))
                return true
            end
            function suspend_turn()
                local a=time.now_ms() assert(a==time.now_ms())
                suspend_host()
                local b=time.now_ms() assert(b==time.now_ms())
                suspend_host()
                return a,b,time.now_ms()
            end
            function integration()
                local data=json.decode('{"id":9007199254740993,"values":[1,2,3,4]}')
                local name=utf8.char(20013,25991)
                assert(utf8.validate(name) and utf8.len(name)==2)
                local stream=random.new(23) local copy=random.clone(stream)
                local total=0
                for _,v in ipairs(data.values) do
                    assert(random.integer(stream,-99,99)==random.integer(copy,-99,99)) total=total+v
                end
                local encoded=json.encode(data)
                assert(buffer.tostring(codec.base64decode(codec.base64encode(encoded)))==encoded)
                log.info('pipeline',{id=data.id,total=total,name=name})
                local trace=debug.traceback('pipeline')
                assert(string.find(trace,'pipeline')~=nil)
                return encoded,total,time.now_ms(),debug.info(1).line>0
            end
            return true
        )lua",
                                 "=(standard-services)");
        require(m.has_value(), m ? "module" : m.error().message());
        module = *m;
        clock->isolate = isolate;
        clock->module = module;
    }
    void configure() {
        require(isolate.configureStandardServices(module, {clock, sink}).has_value(), "configure");
    }
    void initialize() {
        require(isolate.call(module).has_value(), "initialize");
    }
    luax::FunctionHandle find(const char* name) {
        auto f = isolate.findFunction(module, name);
        require(f.has_value(), name);
        return *f;
    }
    luax::Result<luax::CallResult> call(const char* name) {
        return isolate.call(find(name));
    }
    void truth(const char* name) {
        auto r = call(name);
        require(r.has_value(), r ? name : r.error().message());
        require(r->values.size() == 1 && r->values[0].booleanIf() && *r->values[0].booleanIf(), name);
    }
};
std::int64_t integer(const luax::OwnedValue& v) {
    require(v.integerIf() != nullptr, "integer result");
    return *v.integerIf();
}
} // namespace
namespace {
void verifyBackendDestructorReentry() {
    struct Observation {
        bool destroyed = false;
        bool reentryDenied = false;
    };
    struct DestructionClock final : luax::ClockProvider {
        luax::Isolate isolate;
        luax::ModuleHandle module;
        Observation* observation = nullptr;
        ~DestructionClock() override {
            observation->destroyed = true;
            const auto attempted = isolate.call(module);
            observation->reentryDenied = !attempted && attempted.error().code() == luax::ErrorCode::invalid_state;
        }
        luax::Result<std::int64_t> nowMilliseconds() override {
            return 123;
        }
    };
    struct DestructionSink final : luax::LogSink {
        luax::Isolate isolate;
        Observation* observation = nullptr;
        ~DestructionSink() override {
            observation->destroyed = true;
            const auto attempted = isolate.close();
            observation->reentryDenied = !attempted && attempted.error().code() == luax::ErrorCode::invalid_state;
        }
        bool tryEmit(luax::LogRecord) override {
            return true;
        }
    };
    // All four lifecycle paths must guard the final shared-owner release, before taking any nested Runtime lock.
    for (int operation = 0; operation < 4; ++operation) {
        Observation clockObservation, sinkObservation;
        auto created = luax::Runtime::create();
        require(created.has_value(), "destructor fixture runtime");
        auto runtime = std::move(*created);
        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "destructor fixture isolate");
        auto module = isolate->compile("return true", "=service-destructor");
        require(module.has_value(), "destructor fixture module");
        auto clock = std::make_shared<DestructionClock>();
        clock->isolate = *isolate;
        clock->module = *module;
        clock->observation = &clockObservation;
        auto sink = std::make_shared<DestructionSink>();
        sink->isolate = *isolate;
        sink->observation = &sinkObservation;
        require(isolate->configureStandardServices(*module, {clock, sink}).has_value(), "destructor fixture services");
        clock.reset();
        sink.reset(); // Runtime now holds the final owners.
        if (operation == 0)
            require(isolate->unload(*module).has_value(), "destructor on unload");
        if (operation == 1)
            require(isolate->close().has_value(), "destructor on isolate close");
        if (operation == 2)
            require(runtime->shutdown().has_value(), "destructor on runtime shutdown");
        if (operation == 3)
            runtime.reset();
        require(clockObservation.destroyed && clockObservation.reentryDenied,
                "clock destructor reentry rejected without deadlock");
        require(sinkObservation.destroyed && sinkObservation.reentryDenied,
                "sink destructor reentry rejected without deadlock");
    }
}
} // namespace

int main() {
    Fixture f;
    require(!f.isolate.configureStandardServices(f.module, {}), "empty configuration rejected");
    f.configure();
    require(!f.isolate.configureStandardServices(f.module, {f.clock, f.sink}), "duplicate configuration rejected");
    auto suspendedHost = f.isolate.registerHostFunction(
        f.module, "suspend_host",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::suspended(luax::HostSuspend{luax::TimerAwait{1}, 0});
            }));
    require(suspendedHost.has_value(), "suspend host");
    f.initialize();
    f.truth("dates");
    f.truth("invalid_logs");
    for (int i = 0; i < 2; ++i) {
        auto r = f.call("now");
        require(r.has_value(), "clock read");
        require(integer(r->values[0]) == 1700000000001LL + i && integer(r->values[1]) == integer(r->values[0]),
                "clock cache");
    }
    f.clock->mode = 1;
    auto caught = f.call("caught");
    require(caught.has_value(), "protected clock error");
    require(!*caught->values[0].booleanIf() && !*caught->values[1].booleanIf() && f.clock->calls == 3, "error cached");
    auto failed = f.call("now");
    require(!failed && failed.error().code() == luax::ErrorCode::invalid_state, "clock code retained");
    f.clock->mode = 2;
    require(f.call("caught").has_value() && f.clock->calls == 5, "exception cached");
    f.clock->mode = 3;
    require(f.call("now").has_value(), "reentrant clock rejected without deadlock");
    f.clock->mode = 0;
    require(f.call("emit").has_value(), "emit");
    require(f.sink->records.size() == 1 && f.sink->records[0].event == "event", "owned record");
    require(std::get<std::int64_t>(f.sink->records[0].fields[0].value) == 9007199254740993LL, "exact log ID");
    f.sink->accept = false;
    require(f.call("emit").has_value(), "drop returns normally");
    auto metrics = f.isolate.metricsSnapshot();
    require(metrics && metrics->host.logRecordsDropped == 1, "drop counted");
    f.sink->accept = true;
    f.sink->throws = true;
    require(!f.call("emit"), "sink exception translated");
    f.sink->throws = false;
    const int before = f.clock->calls;
    auto step = f.isolate.dispatch(f.find("suspend_turn"));
    require(step.has_value(), "dispatch");
    for (int i = 0; i < 2; ++i) {
        auto* suspended = std::get_if<luax::ExecutionSuspended>(&*step);
        require(suspended != nullptr, "suspension");
        step = f.isolate.resume(suspended->continuation);
        require(step.has_value(), "resume");
    }
    auto* completed = std::get_if<luax::ExecutionCompleted>(&*step);
    require(completed != nullptr, "completed");
    require(f.clock->calls == before + 3, "fresh clock per resume");
    require(integer(completed->result.values[1]) == integer(completed->result.values[0]) + 1 &&
                integer(completed->result.values[2]) == integer(completed->result.values[1]) + 1,
            "resume sequence");
    auto combined = f.call("integration");
    require(combined.has_value(), combined ? "integration" : combined.error().message());
    require(*combined->values[0].stringIf() == "{\"id\":9007199254740993,\"values\":[1,2,3,4]}" &&
                integer(combined->values[1]) == 10 && *combined->values[3].booleanIf(),
            "independent pipeline results");
    Fixture denied;
    denied.initialize();
    require(!denied.call("now") && !denied.call("emit"), "default deny");
    require(!denied.isolate.configureStandardServices(denied.module, {denied.clock, denied.sink}),
            "execution seals services");
    auto unused = denied.isolate.compile("return 1");
    require(unused.has_value(), "module before execution");
    auto direct = denied.isolate.registerHostFunction(
        *unused, "direct",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed(std::vector<luax::OwnedValue>{});
            }));
    require(direct && denied.isolate.call(*direct), "direct function entry");
    require(!denied.isolate.configureStandardServices(*unused, {denied.clock, {}}), "function entry seals services");
    auto old = f.module;
    require(f.isolate.unload(old).has_value(), "unload");
    auto fresh = f.isolate.compile("return time.now_ms()");
    require(fresh.has_value(), "slot reuse");
    require(!f.isolate.configureStandardServices(old, {f.clock, f.sink}), "stale generation denied");
    require(!f.isolate.call(*fresh), "slot reuse does not inherit services");
    luax::RuntimeConfig config;
    config.hostBoundary.diagnosticBytes = 1;
    Fixture limited(config);
    limited.configure();
    limited.initialize();
    auto limit = limited.call("emit");
    require(!limit && limit.error().code() == luax::ErrorCode::resource_limit && limited.sink->records.empty(),
            "meter rejects before effect");
    bool wrongThread = false;
    std::thread thread([&] {
        auto r = limited.isolate.configureStandardServices(limited.module, {limited.clock, {}});
        wrongThread = !r && r.error().code() == luax::ErrorCode::wrong_thread;
    });
    thread.join();
    require(wrongThread, "owner thread enforcement");
    verifyBackendDestructorReentry();
    std::cout << "Standard services contract passed\n";
}
