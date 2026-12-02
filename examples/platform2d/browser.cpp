#include "level.hpp"
#include "engine/renderer.hpp"

#include <emscripten.h>

namespace {
using namespace engine;
using namespace platform2d_example;

Application app;
Level* level = nullptr;
std::unique_ptr<Renderer> renderer;
ApplicationFrameCallbacks hostCallbacks;
unsigned frames = 0;

EM_JS(void, updateState, (int backend, unsigned frames, float x, float y, float z, unsigned jumps,
                          unsigned lands, unsigned respawns, bool grounded, bool pickedUp, bool complete), {
    window.platform2dState = {
        backend: backend === 0 ? "webgpu" : "webgl2",
        frames, x, y, z, jumps, lands, respawns,
        grounded: !!grounded, pickedUp: !!pickedUp, complete: !!complete
    };
    const output = document.getElementById("status");
    const text = complete ? "Beacon lit" : pickedUp ? "Cell collected. Reach the beacon." : "Collect the cell and light the beacon.";
    if (output.textContent !== text) output.textContent = text;
});

EM_JS(void, reportError, (const char* error), {
    window.platform2dError = UTF8ToString(error);
    document.getElementById("status").textContent = window.platform2dError;
});

void frame() try {
    renderer->serviceRecovery();
    app.advance(emscripten_get_now() / 1000, hostCallbacks);
    if(!renderer->ready()) return;
    renderer->resizeCanvas();
    renderer->render();
    const auto state = level->state();
    updateState(int(renderer->capabilities().backend), ++frames, state.x, state.y, state.z,
                state.jumps, state.lands, state.respawns, state.grounded, state.pickedUp,
                state.complete);
} catch(const std::exception& error) {
    emscripten_cancel_main_loop();
    reportError(error.what());
}
} // namespace

extern "C" EMSCRIPTEN_KEEPALIVE int platform2d_control(unsigned control, unsigned source, int down) {
    if(!level || control > 3 || source == 0 || source > 16) return 0;
    const auto id = control < 2 ? moveAction : control == 2 ? jumpAction : retryAction;
    const auto packet = action(id, source, down ? (control == 0 ? -1.f : 1.f) : 0.f);
    return app.submitInput({&packet, 1});
}

extern "C" EMSCRIPTEN_KEEPALIVE void platform2d_suspend(int suspended) {
    if(!level) return;
    level->cancelInput();
    app.setSuspended(suspended != 0);
    app.resetClocks();
}

int main() try {
    auto content = std::make_unique<Level>();
    level = content.get();
    const auto scene = app.loadScene(std::move(content));
    renderer = std::make_unique<Renderer>(*level);
    RenderView view{&level->camera(), clearColor, false, false};
    renderer->setViews({&view, 1});
    renderer->setShadowsEnabled(false);
    const int backend = EM_ASM_INT({
        const backend = new URLSearchParams(location.search).get("backend");
        return backend === "webgpu" ? 1 : backend === "webgl2" ? 2 : 0;
    });
    const auto preference = backend == 1 ? RenderBackendPreference::WebGpu
                          : backend == 2 ? RenderBackendPreference::WebGl2
                                         : RenderBackendPreference::Automatic;
    renderer->initialize(preference);
    hostCallbacks = callbacks(*level);
    app.start(scene);
    emscripten_set_main_loop(frame, 0, true);
    return 0;
} catch(const std::exception& error) {
    reportError(error.what());
    return 1;
}
