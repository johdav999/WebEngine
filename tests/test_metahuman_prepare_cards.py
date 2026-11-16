"""Geometry proof for offline card root projection (NumPy and Pillow required)."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import numpy as np

SPEC=importlib.util.spec_from_file_location("prepare_cards",Path(__file__).resolve().parents[1]/"tools/metahuman/prepare_cards.py")
cards=importlib.util.module_from_spec(SPEC);SPEC.loader.exec_module(cards)


class PreparationTests(unittest.TestCase):
    def test_bvh_matches_exhaustive_projection(self):
        random=np.random.default_rng(417)
        vertices=random.uniform(-1,1,(300,3));indices=np.arange(300).reshape(-1,3)
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/"surface.json";path.write_text(json.dumps({"mesh":"surface","positions":vertices.tolist(),"indices":indices.reshape(-1).tolist()}))
            surface=cards.Surface(path)
            for point in random.uniform(-2,2,(40,3)):
                distance,(triangle,bary,position)=surface.nearest(point)
                expected=min(float(np.sum((cards.closest(point,*t)[0]-point)**2)) for t in vertices[indices])
                self.assertAlmostEqual(distance,expected,places=10)
                np.testing.assert_allclose(position,np.asarray(bary)@vertices[indices[triangle]],atol=1e-10)
                self.assertAlmostEqual(sum(bary),1)

    def test_card_islands_remain_separate(self):
        groups=cards.islands(8,np.asarray([[0,1,2],[0,2,3],[4,5,6],[4,6,7]]))
        self.assertEqual(groups,[[0,1,2,3],[4,5,6,7]])

    def test_prepared_glb_retains_geometry_and_uv(self):
        p=np.asarray([[0.,0.,0.],[1.,0.,0.],[0.,1.,0.]])
        normals=np.asarray([[0.,0.,1.]]*3);uv=np.asarray([[0.,0.],[1.,0.],[0.,1.]])
        indices=np.asarray([[0,1,2]])
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/"cards.glb";path.write_bytes(cards.encode_glb(p,normals,uv,indices,b"texture-placeholder",[.1,.1,.1]))
            actual=cards.load_glb(path)
            for expected,result in zip((p,normals,uv,indices),actual):np.testing.assert_allclose(result,expected)

    def test_negative_surface_index_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/"surface.json";path.write_text(json.dumps({"mesh":"surface","positions":[[0,0,0],[1,0,0],[0,1,0]],"indices":[0,1,-1]}))
            with self.assertRaises(ValueError):cards.Surface(path)


if __name__=="__main__":unittest.main()
