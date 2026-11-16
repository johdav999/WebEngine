"""Prepare the user-selected Gavin export as a reproducible WebEngine example.

Uses exported source textures; skin/eye/hair shading remains a PBR approximation.
No source Unreal assets are changed. Requires Pillow and NumPy.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import io
import numpy as np
from PIL import Image
from pack import pack
from prepare_cards import load_glb, encode_glb


def png(data):
    stream = io.BytesIO()
    Image.fromarray(np.uint8(np.clip(np.rint(data * 255), 0, 255))).save(stream, format="PNG")
    return stream.getvalue()


def normals(data):
    return data / np.maximum(np.linalg.norm(data, axis=2, keepdims=True), 1e-8)


def prepare_teeth(textures, output):
    with Image.open(textures / "T_Teeth_BaseColor_Baked.png") as source:
        color = source.convert("RGB")
    with Image.open(textures / "T_Teeth_mouthOcc.png") as source:
        occlusion = source.convert("RGB").getchannel("R").resize(color.size, Image.Resampling.LANCZOS)

    # The teeth atlas also covers the gums, tongue and inner mouth. Bake the
    # source mask in linear light so it attenuates direct light as well as IBL
    # diffuse. The runtime's PBR occlusion slot only affects indirect light.
    base_srgb = np.asarray(color, dtype=np.float32) / 255
    linear = np.where(base_srgb <= .04045, base_srgb / 12.92, ((base_srgb + .055) / 1.055) ** 2.4)
    shaded = linear * (np.asarray(occlusion, dtype=np.float32)[:, :, None] / 255)
    shaded_srgb = np.where(shaded <= .0031308, shaded * 12.92, 1.055 * shaded ** (1 / 2.4) - .055)
    (output / "teeth.png").write_bytes(png(shaded_srgb))
    # A broader, weaker lobe approximates the source's dimmed mouth reflections
    # while retaining a small enamel highlight.
    return dict(baseColorTexture="teeth.png", roughness=.47, specular=.18)


def refine_cards(path, attributes, color, roughness, brow=False):
    # Layout2 is coverage/depth/seed, per Epic GroomAssetCards.cpp. The previous
    # white atlas discarded both strand variation and depth. Preserve topology
    # exactly so the existing surface-root bindings remain valid.
    p, n, uv, indices = load_glb(path)
    a = np.asarray(Image.open(attributes).convert("RGB"), dtype=np.float32) / 255
    coverage, depth, seed = a[:, :, 0], a[:, :, 1], a[:, :, 2]
    variation = (.72 + .48 * seed) * (.76 + .24 * depth)
    rgba = np.ones((*coverage.shape, 4), dtype=np.float32)
    # Factors are linear RGB; the embedded color image is sRGB.
    linear = variation[:, :, None] * np.array(color)
    rgba[:, :, :3] = np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)
    rgba[:, :, 3] = np.clip((.8 if brow else 1.15) * np.sqrt(coverage), 0, 1)
    # The source depth atlas adds gentle strand relief without inventing strands.
    relief_size = 1024 if brow else 2048
    relief = np.asarray(Image.fromarray(depth).resize((relief_size, relief_size), Image.Resampling.BILINEAR))
    dy, dx = np.gradient(relief)
    detail = normals(np.stack((-dx * 3.5, dy * 3.5, np.ones_like(relief)), axis=2)) * .5 + .5
    path.write_bytes(encode_glb(p, n, uv, indices, png(rgba), [1, 1, 1],
                               .055 if brow else .12, normal_texture=png(detail),
                               roughness=max(.53, roughness), anisotropy=.65))
    report_path = path.with_suffix(".report.json")
    if report_path.exists():
        report = json.loads(report_path.read_text())
        report.update(materialRevision=2, alphaCutoff=.055 if brow else .12,
                      opacityGain=.8 if brow else 1.15, opacityPower=.5,
                      linearHairTint=color, roughness=max(.53, roughness),
                      anisotropy=.65, normalScale=.25,
                      detail="Source Layout2 depth relief and seed color variation")
        report_path.write_text(json.dumps(report, indent=2))


def prepare(export_root, dna, surfaces, name="Gavin"):
    output = export_root / "prepared"
    output.mkdir(parents=True, exist_ok=True)
    textures = export_root / "textures"
    meta = json.loads((surfaces / "metadata.json").read_text())
    report = json.loads((export_root / "export-report.json").read_text())
    source_materials = {a["name"]: a for a in report["assets"] if a["class"] == "MaterialInstanceConstant"}
    skin_parameters = source_materials["MI_HeadSynthesized_Baked"]["scalars"]
    eye_parameters = source_materials["MI_EyeRefractive_Inst_L"]["scalars"]
    available = set(meta["rawControls"])
    controls = []
    def bind(source, target, scale=1):
        target = "CTRL_expressions." + target
        if target not in available:
            raise ValueError(f"Missing {name} control {target}")
        if any(c["target"] == target for c in controls):
            raise ValueError(f"Duplicate destination {target}")
        controls.append(dict(source=source, target=target, scale=scale))
    for source, target in (("JawOpen", "jawOpen"), ("JawForward", "jawFwd"), ("JawLeft", "jawLeft"), ("JawRight", "jawRight"), ("MouthLeft", "mouthLeft"), ("MouthRight", "mouthRight")):
        bind(source, target)
    for suffix, side in (("Left", "L"), ("Right", "R")):
        for source, target in (("BrowDown", "browDown"), ("BrowOuterUp", "browRaiseOuter"), ("EyeBlink", "eyeBlink"), ("EyeWide", "eyeWiden"), ("EyeSquint", "eyeSquintInner"), ("CheekSquint", "eyeCheekRaise"), ("NoseSneer", "noseWrinkle"), ("MouthSmile", "mouthCornerPull"), ("MouthFrown", "mouthCornerDepress"), ("MouthDimple", "mouthDimple"), ("MouthStretch", "mouthStretch"), ("MouthPress", "mouthLipsPress"), ("MouthUpperUp", "mouthUpperLipRaise"), ("MouthLowerDown", "mouthLowerLipDepress")):
            bind(source + suffix, target + side)
        bind("BrowInnerUp", "browRaiseIn" + side)
        bind("CheekPuff", "mouthCheekBlow" + side)
        bind("MouthRollUpper", "mouthUpperLipRollIn" + side)
        bind("MouthRollLower", "mouthLowerLipRollIn" + side)
        bind("MouthShrugUpper", "jawChinRaiseU" + side, .5)
        bind("MouthShrugLower", "jawChinRaiseD" + side, .5)
        bind("EyeLookUp" + suffix, "eyeLookUp" + side)
        bind("EyeLookDown" + suffix, "eyeLookDown" + side)
        bind("EyeLookIn" + suffix, "eyeLook" + ("Right" if side == "L" else "Left") + side)
        bind("EyeLookOut" + suffix, "eyeLook" + ("Left" if side == "L" else "Right") + side)
        for quadrant in ("U", "D"):
            bind("MouthFunnel", "mouthFunnel" + quadrant + side)
            bind("MouthPucker", "mouthLipsPurse" + quadrant + side)
            bind("MouthClose", "mouthLipsTogether" + quadrant + side, .65)
    for word in ("Out", "Up", "Down", "Left", "Right", "In", "BendUp", "BendDown", "TwistLeft", "TwistRight", "TipUp", "TipDown", "TipLeft", "TipRight", "Wide", "Narrow", "Roll"):
        bind("Tongue" + word, "tongue" + word)
    def image(name, source, normal=False, size=2048):
        im = Image.open(textures / source).convert("RGBA")
        im.thumbnail((size, size), Image.Resampling.LANCZOS)
        data = np.asarray(im).copy()
        if normal:
            data[:, :, 1] = 255 - data[:, :, 1] # Unreal DirectX -> glTF tangent convention
        data[:, :, 3] = 255
        Image.fromarray(data).save(output / name)
        return name
    skin = image("skin.png", "FaceColor_MAIN.png")
    normal = image("skin-normal.png", "FaceNormal_MAIN.png", True, 4096)
    # Bake the source tiled micro normal into the face UVs with reoriented normal
    # blending. Float32 bounds the offline working set at 4K.
    base = np.asarray(Image.open(output / normal).convert("RGB"), dtype=np.float32) / 127.5 - 1
    micro = np.asarray(Image.open(textures / "T_SkinMicroNormal.png").convert("RGB"), dtype=np.float32) / 127.5 - 1
    micro[:, :, 1] *= -1
    size = base.shape[0];tiling = skin_parameters["MicroNormalTiling"]
    ys = ((np.arange(size) + .5) / size * tiling * micro.shape[0]).astype(int) % micro.shape[0]
    xs = ((np.arange(size) + .5) / size * tiling * micro.shape[1]).astype(int) % micro.shape[1]
    detail = micro[ys[:, None], xs[None, :]].copy()
    detail[:, :, :2] *= skin_parameters["MicroNormalIntensity"]
    detail = normals(detail);base = normals(base)
    t = base + np.array([0, 0, 1], dtype=np.float32)
    u = detail * np.array([-1, -1, 1], dtype=np.float32)
    combined = normals(t * np.sum(t*u, axis=2, keepdims=True) / np.maximum(t[:, :, 2:3], 1e-6) - u)
    (output / normal).write_bytes(png(combined * .5 + .5))
    del base, micro, detail, t, u, combined
    teeth = prepare_teeth(textures, output)
    teeth["normalTexture"] = image("teeth-normal.png", "T_Teeth_Normal_Baked.png", True, 1024)
    # MetaHuman packs roughness in red; luminance conversion incorrectly makes
    # this red-only texture about three times too smooth.
    rough = Image.open(textures / "FaceRoughness_MAIN.png").getchannel("R");rough.thumbnail((2048,2048))
    # Portable remap: retain regional contrast while avoiding the wet appearance
    # produced by directly multiplying the source mask by GlobalRoughness.
    roughness = np.clip(np.asarray(rough, dtype=np.float32) / 255 * (.5 + .5 * skin_parameters["GlobalRoughness"]), skin_parameters["MinRoughness"], skin_parameters["MaxRoughness"])
    packed = np.zeros((rough.height,rough.width,4), dtype=np.uint8);packed[:,:,0]=255;packed[:,:,1]=np.rint(roughness*255);packed[:,:,3]=255
    Image.fromarray(packed).save(output / "skin-roughness.png")
    cavity = Image.open(textures / "FaceCavity_MAIN.png").getchannel("R")
    cavity.thumbnail((2048, 2048), Image.Resampling.LANCZOS)
    cavity = np.asarray(cavity, dtype=np.float32) / 255
    (output / "skin-cavity.png").write_bytes(png(np.repeat(cavity[:, :, None] ** skin_parameters["CavityMapPower"], 3, axis=2)))
    coverage = Image.open(textures / "Eyelashes_S_Sparse_Coverage.png").convert("L");coverage.thumbnail((1024,1024))
    lashes=np.zeros((coverage.height,coverage.width,4),dtype=np.uint8);lashes[:,:,:3]=12;lashes[:,:,3]=np.asarray(coverage);Image.fromarray(lashes).save(output/"lashes.png")
    # Portable eye approximation: retain source sclera and iris fiber pattern;
    # Unreal's refractive iris shader is not executed in WebEngine.
    size=1024
    sclera=np.asarray(Image.open(textures/"T_Sclera_D.png").convert("RGB").resize((size,size)),dtype=float)/255
    yy,xx=np.mgrid[:size,:size];radius=np.sqrt(((xx+.5)/size-.5)**2+((yy+.5)/size-.5)**2)
    iris=np.asarray(Image.open(textures/"T_Iris_A_H.png").convert("L").resize((size,size)),dtype=float)/255
    eye=np.clip(sclera ** eye_parameters["ScleraPower"] * eye_parameters["ScleraBrightness"] + .20,0,1);mask=radius<.18
    fiber=np.asarray(Image.open(textures/"T_Iris_A_H.png").convert("L").resize((480,480)),dtype=float)/255
    ix=np.clip(((xx/size-.32)/.36*480).astype(int),0,479);iy=np.clip(((yy/size-.32)/.36*480).astype(int),0,479)
    palette=np.asarray(Image.open(textures/"T_iris_color_picker.png").convert("RGB"),dtype=float)/255
    def iris_color(index):
        u,v=eye_parameters['IrisColor'+str(index)+'U'],eye_parameters['IrisColor'+str(index)+'V']
        return palette[min(int(v*palette.shape[0]),palette.shape[0]-1),min(int(u*palette.shape[1]),palette.shape[1]-1)]
    color1,color2=iris_color(1),iris_color(2)
    blend=np.clip((radius/.18-.25)/.65,0,1)[:,:,None]
    color=color1*(1-blend)+color2*blend
    detail=(.40+.85*fiber[iy,ix])[:,:,None]*color
    eye[mask]=detail[mask];eye[radius<.043*eye_parameters["PupilScale"]]=.004
    edge=np.clip((radius-.15)/.03,0,1)
    eye[mask]*=(1-eye_parameters["LimbusDarkAmount"]*edge[mask,None])
    Image.fromarray(np.clip(eye*255,0,255).astype(np.uint8)).save(output/"eyes.png")
    image("eye-normal.png", "T_Sclera_N.png", True, 1024)
    materials=[]
    for m in meta["meshes"]:
        n=m["mesh"];mat={"mesh":n,"roughness":.6}
        if n.startswith("head_"):
            mat.update(baseColorTexture=skin,normalTexture=normal,normalScale=skin_parameters["NormalIntensity"],metallicRoughnessTexture="skin-roughness.png",occlusionTexture="skin-cavity.png",occlusionStrength=.65,roughness=1,specular=skin_parameters["Specular"],subsurface=.12,subsurfaceColor=[1,.45,.3])
        elif n.startswith("teeth_"):
            mat.update(teeth)
        elif n.startswith(("eyeLeft_","eyeRight_")):
            mat.update(baseColorTexture="eyes.png",normalTexture="eye-normal.png",normalScale=.3,roughness=.22,clearcoat=1,clearcoatRoughness=.08,specular=.5)
        elif n.startswith("eyelashes_"):
            mat.update(baseColorTexture="lashes.png",alphaMode="mask",alphaCutoff=.18,doubleSided=True,roughness=.4)
        elif n.startswith(("saliva_","eyeshell_")):
            mat.update(alphaMode="blend",opacity=0)
        else:
            mat.update(baseColor=[.3,.08,.06],roughness=.2,clearcoat=.65,clearcoatRoughness=.1)
        materials.append(mat)
    left=next(m for m in meta["meshes"] if m["mesh"].startswith("eyeLeft_"))["center"]
    right=next(m for m in meta["meshes"] if m["mesh"].startswith("eyeRight_"))["center"]
    hair=[]
    for label in ("scalp","eyebrows"):
        if name == "Gavin" and (output/(label+".glb")).exists() and (output/(label+".bind")).exists():
            refine_cards(output/(label+".glb"),textures/(("Hair_S_Messy" if label=="scalp" else "Eyebrows_M_FlatThick")+"_CardsAtlas_Attribute.png"),
                         [.035,.020,.012] if label=="scalp" else [.014,.009,.006],
                         source_materials["MI_Hair" if label=="scalp" else "MI_Facial_Hair"]["scalars"]["Roughness" if label=="eyebrows" else "HairRoughness"],label=="eyebrows")
            hair.append({"name":label,"surface":"head_lod0_mesh","glb":label+".glb","bindings":label+".bind"})
    manifest={"version":1,"name":name,"dna":"head.dna","lod":0,"controls":controls,"materials":materials,"hair":hair,
              "gaze":{"leftEye":left,"rightEye":right,"forward":[0,0,-1],"right":[1,0,0],"up":[0,1,0]}}
    shutil.copyfile(dna, output/"head.dna")
    manifest_path = output / (name + ".json")
    manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    provenance={"sourceDNA":str(dna.resolve()),"sha256":hashlib.sha256(dna.read_bytes()).hexdigest(),"sourceExport":str(export_root.resolve()),"sourceBlueprint":f"/Game/MetaHumans/{name}/BP_{name}", "materialRevision":3,"sourceParameters":{"skin":skin_parameters,"eyes":eye_parameters},"approximations":["Source cavity, roughness factors and baked micro normals; no animated wrinkle maps","Source-palette iris with clearcoat cornea approximation, not refraction","Source mouth occlusion baked in linear teeth color with a softer specular response","Hair coverage/depth/seed shading; no strands or hair physics","Saliva and eye-occlusion shells disabled","No peach-fuzz strands","Explicit ARKit mapping requires artistic calibration"]}
    (output/"provenance.json").write_text(json.dumps(provenance,indent=2))
    total=pack(manifest_path, output / (name + ".wemh"))
    print(json.dumps({"output":str(output/(name+".wemh")),"bytes":total,"bindings":len(controls),"hair":len(hair)}))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("export_root",type=Path);p.add_argument("dna",type=Path);p.add_argument("surfaces",type=Path)
    p.add_argument("--name", choices=("Gavin", "Ada"), default="Gavin")
    a=p.parse_args();prepare(a.export_root,a.dna,a.surfaces,a.name)
