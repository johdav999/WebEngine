#include "scene_audit.hpp"
#include "engine/renderer.hpp"
#include <emscripten.h>

namespace {
engine::SceneDocument document;
std::unique_ptr<scene_validation::SceneAudit> audit;
std::unique_ptr<engine::Renderer> renderer; // Destroyed before the borrowed cameras/scene.

EM_JS(void, auditResult, (const char* json,double archiveLoadMs), {
    window.validationAudit = JSON.parse(UTF8ToString(json));
    window.validationArchiveLoadMs = archiveLoadMs;
});
EM_JS(void, validationFailure, (const char* error), {
    window.validationError = UTF8ToString(error);
});
}

extern "C" EMSCRIPTEN_KEEPALIVE int scene_validation_open(const std::byte* bytes,std::size_t size,int useWebGl) try {
    if(renderer) throw std::logic_error("The validation scene is already open");
    const auto loadStart=emscripten_get_now();
    document=engine::SceneArchive::load({bytes,size});
    const auto archiveLoadMs=emscripten_get_now()-loadStart;
    audit=std::make_unique<scene_validation::SceneAudit>(document);
    renderer=std::make_unique<engine::Renderer>(*document.scene);
    auto quality=renderer->quality();
    quality.resolution.maxPixelRatio=1;
    quality.webGlPbr=true;
    renderer->setQuality(quality);
    renderer->setWaterTime(0);
    renderer->setViews(audit->selectView(0));
    renderer->initialize(useWebGl ? engine::RenderBackendPreference::WebGl2
                                  : engine::RenderBackendPreference::WebGpu);
    auditResult(audit->json().c_str(),archiveLoadMs);
    return 1;
} catch(const std::exception& error) {
    validationFailure(error.what());return 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE int scene_validation_view(std::size_t index) try {
    if(!renderer) throw std::logic_error("Open a validation scene first");
    renderer->setViews(audit->selectView(index));
    renderer->resetMeasurements();
    return 1;
} catch(const std::exception& error) {
    validationFailure(error.what());return 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE int scene_validation_frame(double intervalMs,int reportCold) try {
    if(!renderer) throw std::logic_error("Open a validation scene first");
    renderer->serviceRecovery();
    if(!renderer->ready()) return 0;
    const auto started=emscripten_get_now();
    document.scene->synchronize(); // Frozen simulation, like the paused native host.
    if(reportCold) renderer->resetMeasurements();
    renderer->render(emscripten_get_now()-started,intervalMs);
    return 1;
} catch(const std::exception& error) {
    validationFailure(error.what());return -1;
}

int main() {}
