"""Read authentic groom curves using an isolated Unreal editor commandlet.

Build the companion plugin once with --build-plugin. A new staging .uproject
loads the plugin; the commandlet mounts the chosen project's Content for reads.
It never saves source packages or changes the chosen project. Output is WEUG0001
plus provenance JSON, consumed by prepare_strands.py. Requires an installed UE
editor and its C++ build tools; the game/runtime does not depend on Unreal.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def export(engine, project, staging, assets, build_plugin=False):
    engine, project, staging = Path(engine).resolve(), Path(project).resolve(), Path(staging).resolve()
    content = project.parent / "Content"
    if not project.is_file() or not content.is_dir(): raise ValueError("Expected an Unreal project with Content")
    if staging.is_relative_to(project.parent): raise ValueError("Staging must be outside the source project")
    for label, asset in assets:
        if not label or any(c not in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" for c in label):
            raise ValueError("Export labels must be simple basenames")
        if not asset.startswith("/Game/") or ".." in asset: raise ValueError("Expected /Game asset path")
    if len({label for label,_ in assets}) != len(assets): raise ValueError("Export labels must be unique")
    editor = engine / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
    plugin_source = Path(__file__).resolve().parent / "unreal_strands/WebEngineGroomExport.uplugin"
    plugin = staging / "plugin"
    staging.mkdir(parents=True, exist_ok=True)
    if build_plugin:
        command = [str(engine / "Engine/Build/BatchFiles/RunUAT.bat"), "BuildPlugin", "-Plugin=" + str(plugin_source),
                   "-Package=" + str(plugin), "-TargetPlatforms=Win64", "-Rocket", "-NoP4"]
        with (staging / "plugin-build.log").open("w", encoding="utf-8") as log:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True)
    if not (plugin / "Binaries/Win64/UnrealEditor-WebEngineGroomExport.dll").is_file():
        raise ValueError("Build the isolated exporter first using --build-plugin")
    host = staging / "host"
    host.mkdir(exist_ok=True)
    host_project = host / "WebEngineGroomReadOnly.uproject"
    description = {"FileVersion":3, "EngineAssociation":"5.8", "AdditionalPluginDirectories":[str(staging)],
                   "Plugins":[{"Name":"HairStrands","Enabled":True},{"Name":"WebEngineGroomExport","Enabled":True}]}
    host_project.write_text(json.dumps(description, indent=2))
    reports=[]
    for label, asset in assets:
        source_asset = content / (asset[6:].split(".",1)[0]+".uasset")
        before = hashlib.sha256(source_asset.read_bytes()).hexdigest()
        target=staging/(label+".uegroom")
        command=[str(editor),str(host_project),"-run=WebEngineGroomExport", "-Asset="+asset,
                 "-Output="+str(target), "-SourceContent="+str(content), "-unattended", "-nullrhi", "-nosplash", "-nosound",
                 "-stdout", "-FullStdOutLogOutput", "-log="+str(staging/(label+"-editor.log"))]
        with (staging/(label+"-console.log")).open("w",encoding="utf-8") as log:
            subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True)
        report=json.loads(Path(str(target)+".json").read_text(encoding="utf-8-sig"))
        after = hashlib.sha256(source_asset.read_bytes()).hexdigest()
        if after != before: raise RuntimeError("Source groom changed during export")
        report.update({"sourceAssetFile":str(source_asset), "sourceAssetSha256":before,
                       "sourceUnchangedAfterExport":True, "engine":str(engine)})
        Path(str(target)+".json").write_text(json.dumps(report,indent=2),encoding="utf-8")
        report["output"]=str(target);reports.append(report)
        print(json.dumps(report),flush=True)
    return reports


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--engine",type=Path,required=True);p.add_argument("--project",type=Path,required=True)
    p.add_argument("--staging",type=Path,required=True);p.add_argument("--build-plugin",action="store_true")
    p.add_argument("--asset",action="append",required=True,help="label=/Game/path/to/Groom")
    a=p.parse_args();assets=[]
    for value in a.asset:
        if "=" not in value:p.error("--asset requires label=/Game/path")
        assets.append(value.split("=",1))
    export(a.engine,a.project,a.staging,assets,a.build_plugin)
