#include "level.hpp"
#include "engine/desktop.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>

namespace {
using namespace engine;
using namespace platform2d_example;
namespace fs = std::filesystem;

struct Arguments {
    DesktopSettings settings;
    std::optional<fs::path> evidence;
};

Arguments parse(int argc, wchar_t** argv) {
    Arguments value;
    for(int i = 1; i < argc; ++i) {
        const std::wstring_view argument(argv[i]);
        if(argument == L"--smoke" && i + 1 < argc) {
            value.evidence = fs::path(argv[++i]);
        } else if(argument == L"--backend" && i + 1 < argc) {
            const std::wstring_view backend(argv[++i]);
            if(backend == L"dawn") value.settings.backend = DesktopBackend::Dawn;
            else if(backend == L"d3d12") value.settings.backend = DesktopBackend::Direct3D12;
            else throw std::invalid_argument("Unsupported Platform2D demo backend");
        } else {
            throw std::invalid_argument("Use [--backend dawn|d3d12] [--smoke directory]");
        }
    }
    value.settings.title = "Signal Run | A/D or arrows to move, Space to jump, R to retry";
    value.settings.width = 960;
    value.settings.height = 540;
    value.settings.hidden = value.evidence.has_value();
    value.settings.quality.resolution.maxPixelRatio = 1;
    return value;
}

void bindControls(DesktopHost& host) {
    constexpr InputContextId gameplay = 1;
    const InputContext context{gameplay};
    const std::array bindings{
        InputBinding{gameplay, controlId(DesktopControl::A), moveAction, {-1, 0}},
        InputBinding{gameplay, controlId(DesktopControl::Left), moveAction, {-1, 0}},
        InputBinding{gameplay, controlId(DesktopControl::D), moveAction, {1, 0}},
        InputBinding{gameplay, controlId(DesktopControl::Right), moveAction, {1, 0}},
        InputBinding{gameplay, controlId(DesktopControl::Space), jumpAction},
        InputBinding{gameplay, controlId(DesktopControl::R), retryAction},
    };
    host.bindings().setBindings(bindings);
    host.bindings().setContexts({&context, 1});
}

void smoke(DesktopHost& host, Level& level, const ApplicationFrameCallbacks& callbacks, const fs::path& output) {
    fs::create_directories(output);
    const auto deadline = host.nowSeconds() + 50;
    double timestamp = 0;
    const auto tick = [&]() {
        if(host.nowSeconds() >= deadline) throw std::runtime_error("Signal Run smoke timed out");
        host.application().setSuspended(false);
        timestamp += 1.0 / 60.0 + 1e-8;
        if(!host.step(callbacks, timestamp)) throw std::runtime_error("Signal Run window closed");
        const auto diagnostics = host.diagnostics();
        if(!diagnostics.error.empty()) throw std::runtime_error(diagnostics.error);
    };
    const auto until = [&](auto done, const char* message, unsigned maxFrames = 300) {
        for(unsigned i = 0; i < maxFrames; ++i) {
            if(done()) return;
            tick();
        }
        if(!done()) throw std::runtime_error(message);
    };
    const auto send = [&](InputActionId id, unsigned source, float value) {
        const auto packet = action(id, source, value);
        if(!host.application().submitInput({&packet, 1}))
            throw std::runtime_error("Signal Run action rejected");
    };
    const auto capture = [&](const char* name) {
        host.captureFrame(output / name);
        tick();
        until([&] { return !host.capturePending(); }, "Framebuffer capture did not complete");
        if(!host.captureError().empty()) throw std::runtime_error(host.captureError());
    };
    until([&] { return host.diagnostics().presentedFrames >= 8 && level.state().grounded; },
          "Window did not present a grounded runner", 1000);
    capture("start.ppm");
    send(moveAction, 1, 1);
    until([&] { return level.state().respawns > 0; }, "Walking off the deck did not trigger a retry");
    send(moveAction, 1, 0);
    until([&] { return level.state().grounded; }, "Runner did not settle after retry");
    send(moveAction, 1, 1);
    until([&] { return level.state().x >= .38f; }, "Runner did not reach the launch point");
    send(jumpAction, 2, 1);
    until([&] { return level.state().complete; }, "Running jump did not collect the cell and light the beacon");
    send(moveAction, 1, 0);
    send(jumpAction, 2, 0);
    for(int i = 0; i < 10; ++i) tick();
    const auto end = level.state();
    if(end.jumps != 1 || end.lands < 2 || end.respawns != 1 || !end.pickedUp ||
       !end.complete || !end.grounded || std::abs(end.z) > .001f)
        throw std::runtime_error("Unexpected Signal Run final state");
    capture("complete.ppm");
    std::ofstream report(output / "state.json");
    report.exceptions(std::ios::badbit | std::ios::failbit);
    report.imbue(std::locale::classic());
    report << "{\"x\":" << end.x << ",\"y\":" << end.y << ",\"z\":" << end.z
           << ",\"jumps\":" << end.jumps << ",\"lands\":" << end.lands
           << ",\"respawns\":" << end.respawns
           << ",\"grounded\":true,\"pickedUp\":true,\"complete\":true}\n";
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    const auto arguments = parse(argc, argv);
    DesktopHost host(arguments.settings);
    bindControls(host);
    auto content = std::make_unique<Level>();
    auto& level = *content;
    const auto scene = host.application().loadScene(std::move(content));
    const DesktopView view{level.camera().id(), clearColor, false, false};
    host.setViews(scene, {&view, 1});
    host.setShadowsEnabled(false);
    host.setEventHandler([&](const DesktopEvent& event) {
        if(event.type == DesktopEventType::InputCancelled) level.cancelInput();
        return false;
    });
    const auto frame = callbacks(level);
    host.application().start(scene);
    if(!arguments.evidence) return host.run(frame);
    smoke(host, level, frame, *arguments.evidence);
    host.setEventHandler({});
    host.requestClose();
    host.step(frame);
    return 0;
} catch(const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
