"""Run in Unreal Editor Python commandlet. Read source assets; write staging only.

MH_ASSET_ROOT=/Game/MetaHumans/Gavin, MH_EXPORT_ROOT=absolute staging directory.
MH_IRIS_TEXTURE_FAMILY can select a shared iris texture variant (default iris_008).
MH_EXPORT_ONLY can select comma-delimited Unreal package paths for a partial export.
Exports texture sources and existing groom-card static meshes, and records asset
material parameters. Does not save or modify source Unreal packages.
"""
import json
import os
from pathlib import Path
import traceback
import unreal

root = os.environ.get("MH_ASSET_ROOT", "/Game/MetaHumans/Gavin")
out = Path(os.environ["MH_EXPORT_ROOT"])
out.mkdir(parents=True, exist_ok=True)
report = {"root": root, "assets": [], "errors": []}


def export(obj, path, options=None):
    task = unreal.AssetExportTask()
    task.object = obj
    task.filename = str(path)
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    if options is not None:
        task.options = options
    if not unreal.Exporter.run_asset_export_task(task):
        raise RuntimeError(f"Export failed: {obj.get_path_name()} to {path}")


try:
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    registry.wait_for_completion()
    content = Path(os.environ.get("MH_CONTENT_ROOT", unreal.Paths.project_content_dir()))
    def paths(folder):
        local = content / folder.removeprefix("/Game/")
        return ["/Game/" + p.relative_to(content).with_suffix("").as_posix()
                for p in local.rglob("*.uasset")]
    assets = paths(root)
    assets += ["/Game/MetaHumans/Common/Materials/Textures/T_SkinMicroNormal",
               "/Game/MetaHumans/Common/Face/Textures/T_iris_color_picker"]
    # Character grooms reference shared atlases and face materials; include only
    # selected dependency families rather than exporting the whole common library.
    iris_family = os.environ.get("MH_IRIS_TEXTURE_FAMILY", "iris_008").lower()
    for folder in ("/Game/MetaHumans/Common/MaleHair/Textures", "/Game/MetaHumans/Common/Face/Textures"):
        assets += [p for p in paths(folder)
                   if any(word in p.lower() for word in ("messy", "flatthick", "sparse", "teeth", "sclera", iris_family, "eye_base", "eye_d"))]
    if selection := os.environ.get("MH_EXPORT_ONLY"):
        assets = [path.strip() for path in selection.split(",") if path.strip()]
    for path in assets:
        obj = unreal.load_asset(path)
        if obj is None:
            continue
        cls = obj.get_class().get_name()
        item = {"path": path, "class": cls, "name": obj.get_name()}
        try:
            if isinstance(obj, unreal.Texture2D):
                target = out / "textures" / (obj.get_name() + ".png")
                target.parent.mkdir(exist_ok=True)
                if not target.exists():
                    export(obj, target)
                item["file"] = str(target)
            elif isinstance(obj, unreal.StaticMesh) and "CardsMesh" in obj.get_name() and "LOD0" in obj.get_name():
                target = out / (obj.get_name() + ".glb")
                options = unreal.GLTFExportOptions()
                options.bake_material_inputs = unreal.GLTFMaterialBakeMode.DISABLED
                options.export_uniform_scale = 0.01
                export(obj, target, options)
                item["file"] = str(target)
                item["materials"] = [str(m.material_interface.get_path_name()) if m.material_interface else "" for m in obj.static_materials]
            elif isinstance(obj, unreal.MaterialInstanceConstant):
                item["textures"] = {str(p.parameter_info.name): p.parameter_value.get_path_name() if p.parameter_value else None for p in obj.texture_parameter_values}
                item["scalars"] = {str(p.parameter_info.name): p.parameter_value for p in obj.scalar_parameter_values}
                item["vectors"] = {str(p.parameter_info.name): [p.parameter_value.r, p.parameter_value.g, p.parameter_value.b, p.parameter_value.a] for p in obj.vector_parameter_values}
            elif cls == "GroomAsset":
                item["cards"] = []
                for card in obj.get_editor_property("hair_groups_cards"):
                    textures = card.get_editor_property("textures")
                    item["cards"].append({"layout": str(textures.get_editor_property("layout")),
                                          "textures": [t.get_path_name() if t else None for t in textures.get_editor_property("textures")]})
            elif isinstance(obj, unreal.SkeletalMesh) and "FaceMesh" in obj.get_name():
                item["materials"] = [str(m.material_interface.get_path_name()) if m.material_interface else "" for m in obj.materials]
        except Exception as exc:
            item["error"] = str(exc)
            report["errors"].append({"asset": path, "error": str(exc)})
        report["assets"].append(item)
        (out / "export-report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
except Exception:
    report["fatal"] = traceback.format_exc()
finally:
    (out / "export-report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    unreal.log("METAHUMAN_EXPORT_COMPLETE " + str(out))
