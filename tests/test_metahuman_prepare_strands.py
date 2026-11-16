"""Real binary conversion, unit/width, binding and failure-publication contracts."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import numpy as np

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools/metahuman"))
import prepare_strands as strands


def source(points, first=0, uv=(.2,.7)):
    return b"WEUG0001"+struct.pack("<II",1,len(points))+struct.pack("<IIffIi",first,len(points),*uv,71,3)+np.asarray(points,dtype="<f4").tobytes()


class StrandPreparationTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.root=Path(self.temp.name)
        self.input=self.root/"source.uegroom";self.surface=self.root/"head.json";self.out=self.root/"head-hair"
        self.surface.write_text(json.dumps({"mesh":"head","positions":[[-1,0,-1],[1,0,-1],[0,0,1]],"indices":[0,1,2]}))
        self.input.write_bytes(source([[0,0,0,.01],[0,0,50,.005],[0,0,100,0]]))
    def tearDown(self):self.temp.cleanup()

    def test_authentic_binary_width_and_coordinate_conversion(self):
        Path(str(self.input)+".json").write_text(json.dumps({"asset":"/Game/Hair","guidesExcluded":17}))
        report=strands.prepare(self.input,self.surface,self.out)
        data=Path(str(self.out)+".strands").read_bytes();self.assertEqual(data[:8],b"WEHS0001")
        self.assertEqual(struct.unpack_from("<II",data,8),(1,3))
        actual=np.frombuffer(data,dtype="<f4",offset=36).reshape(-1,4)
        np.testing.assert_allclose(actual[:,:3],[[0,0,0],[0,.5,0],[0,1,0]])
        np.testing.assert_allclose(actual[:,3],[.00005,.000025,0])
        binding=Path(str(self.out)+".strandbind").read_bytes()
        self.assertEqual(binding[:8],b"WESB0001");self.assertEqual(struct.unpack_from("<I",binding,8),(1,))
        triangle,*bary=struct.unpack_from("<I3f",binding,12);self.assertEqual(triangle,0);self.assertAlmostEqual(sum(bary),1)
        self.assertEqual(report["sourceWidth"],"diameter centimetres");self.assertEqual(report["exportedPoints"],3)
        self.assertEqual(report["unrealExport"]["guidesExcluded"],17)
        self.assertEqual(report["sourceGroups"],{"3":1})

    def test_invalid_source_rejected(self):
        valid=self.input.read_bytes()
        for bad in [valid[:-1],valid+b"x",source([[0,0,0,.01],[0,0,1,.01]],first=1),source([[float('nan'),0,0,.01],[0,0,1,.01]])]:
            self.input.write_bytes(bad)
            with self.assertRaises(ValueError):strands.read_source(self.input)

    def test_invalid_projection_preserves_previous_outputs(self):
        strands.prepare(self.input,self.surface,self.out)
        paths=[Path(str(self.out)+s) for s in [".strands",".strandbind",".strands.json"]]
        before=[p.read_bytes() for p in paths]
        with self.assertRaises(ValueError):strands.prepare(self.input,self.surface,self.out,offset=(5,0,0),max_distance=.01)
        self.assertEqual([p.read_bytes() for p in paths],before)

    def test_duplicate_points_removed_and_arc_resampling_keeps_ends(self):
        p=np.asarray([[0,0,0,.1],[0,0,0,.1],[1,0,0,.1],[1,1,0,0.]])
        r=strands.resample(p,2)
        np.testing.assert_allclose(r,[[0,0,0,.1],[1,1,0,0]])

    def test_selection_is_deterministic_and_distributed(self):
        np.testing.assert_array_equal(strands.selected_indices(10,5),[1,3,5,7,9])
        np.testing.assert_array_equal(strands.selected_indices(3,10),[0,1,2])
        with self.assertRaises(ValueError):strands.selected_indices(10,0)

    def test_invalid_transform_and_radius_rejected(self):
        for args in [{"matrix":[2,0,0,0,1,0,0,0,1]},{"radius_scale":float('nan')},{"radius_scale":0},{"max_points":1}]:
            with self.assertRaises(ValueError):strands.prepare(self.input,self.surface,self.out,**args)
        self.assertFalse(Path(str(self.out)+".strands").exists())


if __name__=="__main__":unittest.main()
