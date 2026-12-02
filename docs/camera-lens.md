# Camera lens and custom pixel effects

Enable the renderer's HDR post pass with `quality.post.enabled=true`. Window cameras have a neutral `CameraLens` by default. Attach settings through `CameraComponent::setLens`. Each camera owns a validated copy, including any program. A rejected edit preserves the previous settings. The browser WebGPU, WebGL2 float-target, Windows Dawn and D3D12 composition paths evaluate the same settings.

```cpp
auto lens = engine::CameraLens::camcorder();
lens.focusDistance = 8;       // World units along the camera axis
lens.focusBlur = 10;          // Maximum blur radius in render-target pixels
camera.setLens(lens);
```

Vignette, grain and scanlines accept strengths from zero to one. Chromatic aberration separates red and blue toward the edge of the viewport, up to 12 render pixels. The camcorder preset combines those controls. The dreamscape preset uses a soft additive halo and color separation. Diffusion accepts 0–12 pixels. Film grain and scanlines animate using the renderer presentation time supplied by the host through `setWaterTime`. This allows repeatable paused shots. Focus blur accepts a radius from 0 to 24 pixels and uses resolved World depth with the camera's perspective or orthographic projection. The gather uses eight taps. Transparent content that does not write depth inherits the opaque depth behind it. Focus, aberration and diffusion sample within the camera's pixel rectangle.

## Custom fragment programs

Each camera can supply up to 16 GPU instructions operating on eight RGBA registers. They run after stock tone mapping and grading and before SDR encoding. Register 0 begins with the processed display-linear color and supplies the final result. Register 1 contains top-left view-local UV, presentation seconds modulo 4096 and a constant one. The remaining registers start at zero. An instruction names its destination and two source registers; `value` supplies a vector literal or per-channel mix weights. Available operations include addition, subtraction, multiplication, mix, sine, fraction, RGB dot, saturation, a constant, and a clamped HDR scene texture read from source UV. Arithmetic results are bounded to the finite FP16 domain. Outputs are clipped to [0,1].

```cpp
engine::CameraLens negative;
negative.program = {
    {engine::LensOp::Constant, 2, 0, 0, {1, 1, 1, 1}},
    {engine::LensOp::Subtract, 0, 2, 0, {}}
};
camera.setLens(std::move(negative));
```

The same program runs in all renderer shader languages. Scene and application archives v44 persist camera settings and programs. Earlier cameras load neutral. Programs have bounded straight-line control flow, read-only color access and no external resource or shader compiler dependency.

The renderer composes the participating camera rectangles in window-view order against the resolved scene. A later overlapping view owns the final effect in its rectangle. Canvas GUI is drawn afterwards. Offscreen camera feeds retain their SDR capture contract. Cameras with focus blur request an additional World depth snapshot using the existing multisample resolve. Cost scales with affected screen area and program length.

The native lighting gallery accepts `--material-delivery lens-neutral`, `camcorder`, `dreamscape`, `focus` or `custom-lens`. The material-delivery browser and Windows validation scripts compare these modes against the neutral image. The focused left panel and distant right panel test depth discrimination.

In the November 19 desktop browser tests, focus blur changed 22,672 pixels on WebGPU and 23,410 on WebGL2 in the distant panel. The focused panel and the later neutral inset each retained their original pixels in both comparisons. Windows Dawn and direct D3D12 measured a mean absolute RGB difference of 9.98 in the distant panel on the 8-bit output. Both also passed the camcorder, dreamscape and custom inversion comparisons. [Rendering validation](rendering-extensions-validation.md)
