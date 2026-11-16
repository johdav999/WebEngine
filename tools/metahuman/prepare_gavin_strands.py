"""Combine Gavin's prepared matte head with imported source groom strands.

Run after export_strands_unreal.py / prepare_strands.py. Original source assets
and the card package are retained. No implicit network or Unreal execution.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from pack import pack


def prepare(head_manifest, strand_directory, output, *, name="Gavin"):
    head_manifest = head_manifest.resolve()
    output = output.resolve()
    if output == head_manifest.parent or output == strand_directory.resolve():
        raise ValueError("Strand package needs a separate output directory")
    manifest = json.loads(head_manifest.read_text(encoding="utf-8"))
    manifest["name"] = f"{name} — source strands"
    manifest["hair"] = []
    manifest["strands"] = []
    reports = {label: json.loads((strand_directory / (label + '.strands.json')).read_text(encoding='utf-8'))
               for label in ('scalp', 'eyebrows', 'eyelashes')}
    adaptive = 'simplification' in reports['scalp']
    scalp_settings = (30000, 32, 1.6) if adaptive else (16000, 12, 2.5)
    if name == "Ada":
        # Keep the coiled scalp and smaller grooms inside the D3D12 dynamic upload budget.
        scalp_settings = (10200, 18, 2.0)
    part_provenance = []
    output.mkdir(parents=True, exist_ok=True)
    for label, maximum, samples, radius, color, roughness in (
            ("scalp", *scalp_settings, [.025, .014, .008], .68),
            ("eyebrows", 3001, 16, 1.0, [.022, .014, .009], .72),
            ("eyelashes", 787 if name=="Ada" else 321, 16, 1, [.009, .006, .004], .7)):
        maximum = min(maximum, reports[label]['exportedCurves'])
        curves, bindings = label + ".strands", label + ".strandbind"
        for member in (curves, bindings, label + ".strands.json"):
            shutil.copyfile(strand_directory / member, output / member)
        manifest["strands"].append(dict(name=label, surface="head_lod0_mesh",
            curves=curves, bindings=bindings, maxStrands=maximum,
            maxPointsPerStrand=samples, tubeSides=3, radiusScale=radius,
            baseColor=color, roughness=roughness, specular=.25, anisotropy=.65, shading='hair'))
        if label == 'scalp' and name == 'Gavin':
            manifest['strands'][-1]['physics'] = dict(fixedStep=1/120, maxSubsteps=4,
                iterations=4, damping=8, shapeStiffness=40, maxDisplacement=.012,
                gravity=[0,0,0], wind=[.2,0,.08],
                colliders=[dict(a=[0,1.62,0], b=[0,1.65,0], radius=.072)])
        part_provenance.append(dict(name=label, sourceCurves=reports[label]['sourceCurves'],
            preparedCurves=reports[label]['exportedCurves'], runtimeCurveBudget=maximum,
            maxPointsPerCurve=samples, radiusScale=radius,
            simplification=reports[label].get('simplification')))
    # The source lash groom replaces the DNA eyelash strip surface.
    for index, material in enumerate(manifest["materials"]):
        if material["mesh"].startswith("eyelashes_"):
            manifest["materials"][index] = dict(mesh=material["mesh"], alphaMode="blend", opacity=0)
    members = {manifest["dna"]}
    for material in manifest["materials"]:
        members.update(material[k] for k in ("baseColorTexture", "normalTexture",
            "metallicRoughnessTexture", "occlusionTexture") if k in material)
    for member in members:
        source = (head_manifest.parent / member).resolve()
        if not source.is_relative_to(head_manifest.parent):
            raise ValueError("Head source member escapes its manifest folder")
        destination = (output / member).resolve()
        if not destination.is_relative_to(output):
            raise ValueError("Invalid destination member")
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)
    path = output / f"{name}Strands.json"
    path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    package = output / f"{name}Strands.wemh"
    size = pack(path, package)
    provenance = dict(sourceHead=str(head_manifest), sourceStrands=str(strand_directory.resolve()),
        bytes=size, sha256=hashlib.sha256(package.read_bytes()).hexdigest(),
        renderer="Individual tapered tube strands, specialized portable fiber shading",
        parts=part_provenance,
        limitations=["Portable fiber shading approximation"] +
            (["Scalp dynamics use an authored collision capsule"] if name == "Gavin" else
             ["Ada’s short strands use geometry attachment without strand simulation"]))
    (output / "strand-package-provenance.json").write_text(json.dumps(provenance, indent=2), encoding="utf-8")
    print(json.dumps(provenance))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("head_manifest", type=Path)
    p.add_argument("strand_directory", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--name", choices=("Gavin", "Ada"), default="Gavin")
    args = p.parse_args()
    prepare(args.head_manifest, args.strand_directory, args.output, name=args.name)
