#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {
[[noreturn]] void fail(std::string_view message) {
    std::cerr << "debug standard-library contract: " << message << '\n';
    std::exit(1);
}
void require(bool condition, std::string_view message) {
    if (!condition)
        fail(message);
}

luax::CallResult run(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), "find function");
    auto result = isolate.call(*function);
    if (!result)
        fail(result.error().message());
    return std::move(*result);
}

void metadataAndErrors() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "create runtime");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "create isolate");
    auto module = isolate->compile(R"lua(
        function inspect()
            local info = debug.info(1)
            local changed = pcall(function() info.source = 'forged' end)
            local replaced = pcall(function() debug.info = nil end)
            return info.source, info.name, info.line > 0, changed, replaced,
                debug.info(33) == nil, debug.getlocal == nil, debug.setupvalue == nil,
                debug.getregistry == nil, debug.sethook == nil
        end
        function inner()
            local trace = debug.traceback('marker')
            return trace
        end
        function outer()
            local trace = inner()
            return trace
        end
        function invalid()
            local a = pcall(function() debug.info(1.0) end)
            local b = pcall(function() debug.info(-1) end)
            local c = pcall(function() debug.traceback({}) end)
            return a, b, c
        end
        function explode()
            local result = 1 // 0
            return result
        end
        function fault()
            local result = explode()
            return result
        end
        function recovered()
            local ok = pcall(explode)
            return ok
        end
        function recursive_trace(depth)
            if depth == 0 then
                local value = debug.traceback()
                return value
            end
            local value = recursive_trace(depth - 1)
            return value
        end
        return true
    )lua",
                                   "@C:\\private-server\\secrets\\combat.lua");
    require(module.has_value(), "compile fixture");
    require(isolate->call(*module).has_value(), "initialize fixture");
    auto metadata = run(*isolate, *module, "inspect");
    require(metadata.values.size() == 10, "metadata return count");
    require(metadata.values[0].stringIf() && *metadata.values[0].stringIf() == "combat.lua", "source is basename");
    require(metadata.values[1].stringIf() && *metadata.values[1].stringIf() == "inspect", "function name");
    for (std::size_t index = 2; index < metadata.values.size(); ++index) {
        const bool expected = index != 3 && index != 4;
        require(metadata.values[index].booleanIf() && *metadata.values[index].booleanIf() == expected,
                "readonly metadata and restricted API");
    }
    auto trace = run(*isolate, *module, "outer");
    require(trace.values.size() == 1 && trace.values[0].stringIf(), "traceback string");
    const auto& text = *trace.values[0].stringIf();
    require(text.find("marker\nstack traceback:") == 0, "traceback message");
    require(text.find(" in inner") != std::string::npos && text.find(" in outer") != std::string::npos,
            "traceback records nested call chain");
    require(text.find("private-server") == std::string::npos && text.find("C:") == std::string::npos,
            "traceback excludes absolute path");
    auto recursive = isolate->findFunction(*module, "recursive_trace");
    require(recursive.has_value(), "find recursion fixture");
    auto depth = luax::OwnedValue::integer(40);
    const luax::ValueView recursiveArguments[]{depth.view()};
    auto deep = isolate->call(*recursive, recursiveArguments);
    require(deep && deep->values[0].stringIf(), "recursive traceback");
    const auto& deepText = *deep->values[0].stringIf();
    std::size_t frameCount = 0;
    for (std::size_t position = 0; (position = deepText.find("\n\t", position)) != std::string::npos; position += 2)
        ++frameCount;
    require(frameCount == 32 && deepText.ends_with("..."), "32-frame truncation boundary");
    auto invalid = run(*isolate, *module, "invalid");
    for (const auto& value : invalid.values)
        require(value.booleanIf() && !*value.booleanIf(), "strict debug arguments");

    auto fault = isolate->findFunction(*module, "fault");
    require(fault.has_value(), "find fault");
    auto error = isolate->call(*fault);
    require(!error && error.error().code() == luax::ErrorCode::division_by_zero, "original error classification");
    require(error.error().message().find("private-server") == std::string::npos,
            "strict error message excludes absolute path");
    require(!error.error().stackFrames().empty(), "frames captured before unwind");
    bool foundExplode = false;
    for (const auto& frame : error.error().stackFrames()) {
        require(frame.source == "combat.lua", "public error frame excludes absolute path");
        foundExplode = foundExplode || frame.function == "explode";
    }
    require(foundExplode, "public error preserves failed callee");
    require(error.error().stackFrames().size() <= 32, "public frame depth bound");
    auto recovered = run(*isolate, *module, "recovered");
    require(recovered.values[0].booleanIf() && !*recovered.values[0].booleanIf(), "protected error recovery");
    require(isolate->close().has_value(), "close isolate");
    require((*runtime)->shutdown().has_value(), "shutdown runtime");
}

void byteAndWorkLimits() {
    luax::RuntimeConfig config;
    config.maxDiagnosticBytes = 64;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "create bounded runtime");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "create bounded isolate");
    auto module = isolate->compile(R"lua(
        function trace()
            local value = debug.traceback(string.rep('m', 200))
            return value
        end
        function simple_trace()
            local value = debug.traceback('m')
            return value
        end
        return true
    )lua",
                                   "=bounded");
    require(module.has_value() && isolate->call(*module).has_value(), "initialize bounded fixture");
    auto result = run(*isolate, *module, "trace");
    require(result.values[0].stringIf() && result.values[0].stringIf()->size() <= 64, "diagnostic output byte bound");
    require(result.values[0].stringIf()->ends_with("..."), "truncation marker");
    auto function = isolate->findFunction(*module, "simple_trace");
    require(function.has_value(), "find trace");
    luax::ExecutionOptions options;
    options.limits.nativeWorkBudget = 4;
    auto limited = isolate->call(*function, {}, std::move(options));
    require(!limited && limited.error().stopReason() == luax::StopReason::native_work_limit,
            "diagnostic work remains budgeted");
    require(isolate->close().has_value(), "close bounded isolate");
    require((*runtime)->shutdown().has_value(), "shutdown bounded runtime");
}
} // namespace

int main() {
    metadataAndErrors();
    byteAndWorkLimits();
    std::cout << "debug standard-library contract passed\n";
}
