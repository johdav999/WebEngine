function showError(message) {
    window.platform2dError = message;
    document.getElementById("status").textContent = message;
}

var Module = {
    canvas: document.getElementById("viewport"),
    onAbort: reason => showError(String(reason)),
};

window.engineStatus = (message, error) => {
    if (error) showError(message);
};
window.engineStats = () => {};
window.enginePerformance = () => {};

const controls = new Map([
    ["KeyA", 0], ["ArrowLeft", 0], ["KeyD", 1], ["ArrowRight", 1], ["Space", 2], ["KeyR", 3],
].map(([key, control], index) => [key, { control, source: index + 1 }]));

function command(control, source, down) {
    Module._platform2d_control?.(control, source, Number(down));
}

function keyboard(event, down) {
    if (event.defaultPrevented || (down && (event.altKey || event.ctrlKey || event.metaKey))) return;
    const binding = controls.get(event.code);
    if (!binding) return;
    event.preventDefault();
    if (!event.repeat) command(binding.control, binding.source, down);
}
window.addEventListener("keydown", event => keyboard(event, true));
window.addEventListener("keyup", event => keyboard(event, false));

for (const button of document.querySelectorAll("button[data-control]")) {
    const control = Number(button.dataset.control);
    let pointer = null;
    button.addEventListener("pointerdown", event => {
        if (event.button !== 0 || pointer !== null) return;
        pointer = event.pointerId;
        button.setPointerCapture(pointer);
        command(control, control + 7, true);
    });
    button.addEventListener("lostpointercapture", event => {
        if (pointer !== event.pointerId) return;
        pointer = null;
        command(control, control + 7, false);
    });
    const buttonKey = event => {
        if (event.key !== " " && event.key !== "Enter") return;
        event.preventDefault();
        if (!event.repeat) command(control, control + 11, event.type === "keydown");
    };
    button.addEventListener("keydown", buttonKey);
    button.addEventListener("keyup", buttonKey);
    button.addEventListener("blur", () => command(control, control + 11, false));
}

function suspend() {
    Module._platform2d_suspend?.(Number(document.hidden || !document.hasFocus()));
}
document.addEventListener("visibilitychange", suspend);
window.addEventListener("focus", suspend);
window.addEventListener("blur", suspend);
