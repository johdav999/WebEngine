"""Adaptive groom thinning preserves authored shape, width and root endpoints."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/metahuman'))
from prepare_adaptive_strands import simplify, prepare


class AdaptiveStrands(unittest.TestCase):
    def line(self):
        return np.column_stack([np.zeros(10), np.linspace(0,.009,10), np.zeros(10), np.linspace(.0001,.00001,10)])

    def test_preserves_endpoints_and_linear_radius(self):
        source=self.line(); result,error=simplify(source,max_segment=.02)
        np.testing.assert_array_equal(result,source[[0,-1]])
        self.assertLess(error,1e-12)

    def test_curvature_and_radius_extrema_force_retained_points(self):
        source=self.line();source[5,0]=.002
        result,error=simplify(source,position_error=.0002)
        self.assertTrue(any(np.array_equal(p,source[5]) for p in result))
        self.assertLessEqual(error,.0002)
        source=self.line();source[5,3]=.0003
        result,error=simplify(source,radius_error=.00001)
        self.assertTrue(any(np.array_equal(p,source[5]) for p in result))

    def test_segment_cap_and_determinism(self):
        source=self.line();source[:,:3]*=10
        a,_=simplify(source,max_segment=.02);b,_=simplify(source,max_segment=.02)
        np.testing.assert_array_equal(a,b)
        self.assertGreater(len(a),2)
        self.assertLessEqual(np.linalg.norm(np.diff(a[:,:3],axis=0),axis=1).max(),.02000001)

    def test_bad_inputs(self):
        for kwargs in [dict(position_error=0),dict(radius_error=float('nan')),dict(max_segment=0)]:
            with self.assertRaises(ValueError):simplify(self.line(),**kwargs)
        for source in [np.array([[0,0,0,-1],[0,.001,0,0]]),np.array([[0,0,0,.0001],[0,1,0,.0001]])]:
            with self.assertRaises(ValueError):simplify(source)

    def test_binary_budget_failure_preserves_existing_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);source=root/'source.uegroom';surface=root/'surface.json';output=root/'prepared'
            p=self.line().copy();p=p[:,[0,2,1,3]];p[:,:3]*=100;p[:,3]*=200
            source.write_bytes(b'WEUG0001'+struct.pack('<II',1,len(p))+struct.pack('<IIffIi',0,len(p),.5,.5,4,0)+p.astype('<f4').tobytes())
            surface.write_text(json.dumps(dict(mesh='head',positions=[[-1,0,-1],[1,0,-1],[0,0,1]],indices=[0,1,2])))
            old=Path(str(output)+'.strands');old.write_bytes(b'prior valid asset')
            with self.assertRaises(ValueError):prepare(source,surface,output,max_vertices=1)
            self.assertEqual(old.read_bytes(),b'prior valid asset')
            report=prepare(source,surface,output)
            first=old.read_bytes();again=prepare(source,surface,output)
            self.assertEqual(old.read_bytes(),first)
            self.assertEqual(report['strandSha256'],again['strandSha256'])
            self.assertEqual(struct.unpack_from('<II',first,8),(1,2))
            self.assertEqual(report['generatedTriangleTubeVertices'],8)
            self.assertEqual(Path(str(output)+'.strandbind').read_bytes()[:8],b'WESB0001')


if __name__=='__main__':unittest.main()
