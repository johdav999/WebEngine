"""Cook a recipe and return one logical mesh binding for a scene edit."""

import argparse
import json
from pathlib import Path
import subprocess
import sys

from cook_assets import cook_package


def binding(recipe, cache, output, cooker, asset):
    hits, builds, result = cook_package(recipe, cache, output, cooker, mesh_id=asset)
    return {
        "id": asset,
        "mesh": str(result.path),
        "collision": result.settings.get("collision", "none"),
        "settings": result.settings,
        "provenance": result.provenance,
        "sha256": result.sha256,
        "size": result.size,
        "cacheHits": hits,
        "compiled": builds,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("recipe", "cache", "output", "cooker"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--asset", required=True, help="Stable logical mesh ID from the recipe")
    try:
        print(json.dumps(binding(**vars(parser.parse_args())), sort_keys=True))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"scene_asset_recipe: {error}")


if __name__ == "__main__":
    main()
