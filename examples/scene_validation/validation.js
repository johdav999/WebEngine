const validation = {
    audit: null,
    archiveLoadMs: null,
    renderState: null,
    performance: null,
    error: null,
};
const expectedBackend = new URLSearchParams(location.search).get("renderer");
const warmupFrames = 8;
const detailedColdFrames = 4;

window.engineStatus = (message, failed) => { if (failed) validation.error = message; };
window.engineStats = () => {};
window.enginePerformance = snapshot => { validation.performance = snapshot; };
window.EngineQuality = {report: state => { validation.renderState = state; }};

function checkValidationError() {
    const error = window.validationError || validation.error;
    if (error) throw new Error(error);
}

function nextFrame() {
    return new Promise(resolve => requestAnimationFrame(resolve));
}

async function openValidationScene() {
    const file = await fetch("scene.wescene", {cache: "no-store"});
    if (!file.ok) throw new Error(`Scene fetch failed (HTTP ${file.status})`);
    const size = Number(file.headers.get("Content-Length"));
    if (!Number.isSafeInteger(size) || size < 1 || size > 512 * 1024 * 1024)
        throw new Error("Invalid scene archive length");
    const bytes = new Uint8Array(await file.arrayBuffer());
    if (bytes.length !== size) throw new Error("Incomplete scene archive");
    const memory = Module._malloc(size);
    if (!memory) throw new Error("Could not allocate browser scene input");
    try {
        Module.HEAPU8.set(bytes, memory);
        if (!Module._scene_validation_open(memory, size, expectedBackend === "webgl2")) {
            checkValidationError();
            throw new Error("Scene archive could not be opened");
        }
        validation.archiveLoadMs = window.validationArchiveLoadMs;
        checkValidationError();
        validation.audit = window.validationAudit;
    } finally {
        Module._free(memory);
    }
}

async function measureValidationView(index, sampleCount) {
    if (!Module._scene_validation_view(index)) {
        checkValidationError();
        throw new Error("Could not select validation camera");
    }
    validation.performance = null;
    const result = {cameraId: validation.audit.viewIds[index], intervalMs: [], stepMs: [], performance: []};
    const deadline = performance.now() + 35000;
    let presented = 0, previous = null;
    while (performance.now() < deadline) {
        const timestamp = await nextFrame();
        const interval = previous === null ? 0 : timestamp - previous;
        const started = performance.now();
        const rendered = Module._scene_validation_frame(interval, presented < detailedColdFrames);
        const stepMs = performance.now() - started;
        checkValidationError();
        if (rendered !== 1) continue;
        if (validation.renderState?.backend !== expectedBackend)
            throw new Error(`Selected ${expectedBackend}, got ${validation.renderState?.backend}`);
        if (validation.performance && result.performance.at(-1) !== validation.performance)
            result.performance.push(validation.performance);
        if (previous !== null && presented >= warmupFrames && result.stepMs.length < sampleCount) {
            result.intervalMs.push(interval);
            result.stepMs.push(stepMs);
        }
        previous = timestamp;
        ++presented;
        if (result.stepMs.length === sampleCount && (result.performance.at(-1)?.totalFrames ?? 0) > 1) {
            await nextFrame(); // Let the compositor publish the last submitted frame.
            return result;
        }
    }
    throw new Error("Browser validation timed out waiting for renderer frames or samples");
}

var Module = {
    canvas: document.getElementById("viewport"),
    onAbort: error => { validation.error = String(error); },
    onRuntimeInitialized: () => {
        openValidationScene().catch(error => { validation.error = String(error); });
    },
};
