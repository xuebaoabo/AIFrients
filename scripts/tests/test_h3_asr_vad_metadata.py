"""Check rolling-window VAD bookkeeping without loading any native runtime."""
import importlib.util
from pathlib import Path
import types
import unittest

import numpy as np

ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('h3_asr',ROOT/'scripts/transcribe-h3-candidate-local.py')
asr=importlib.util.module_from_spec(spec)
spec.loader.exec_module(asr)


class VadMetadataTests(unittest.TestCase):
    def test_rolling_context_is_bounded_and_only_new_probability_is_used(self):
        seen=[]
        def vad(context,pcm,count,probabilities,capacity,written):
            seen.append((count,float(pcm[0]),float(pcm[count-1])))
            probabilities[0]=.99  # old context must not leak into the result
            probabilities[1]=.1
            written._obj.value=2
            return 0
        result=asr.vad_summary(types.SimpleNamespace(vad=vad),None,np.arange(17000,dtype=np.float32))
        self.assertEqual(len(seen),34)
        self.assertEqual(seen[0],(512,0.,511.))
        self.assertEqual(seen[-1],(16384,1024.,0.))
        self.assertLessEqual(max(item[0] for item in seen),16384)
        self.assertEqual(result['active_window_count'],0)
        self.assertIsNone(result['first_active_seconds'])

    def test_active_times_are_clamped_to_real_audio_duration(self):
        def vad(context,pcm,count,probabilities,capacity,written):
            probabilities[0]=.8
            written._obj.value=1
            return 0
        result=asr.vad_summary(types.SimpleNamespace(vad=vad),None,np.zeros(1300,dtype=np.float32))
        self.assertEqual(result['window_count'],3)
        self.assertEqual(result['active_window_count'],3)
        self.assertEqual(result['first_active_seconds'],0)
        self.assertEqual(result['last_active_end_seconds'],1300/16000)

    def test_native_error_is_not_mislabeled_as_silence(self):
        with self.assertRaises(RuntimeError):
            asr.vad_summary(types.SimpleNamespace(vad=lambda *args:6),None,np.zeros(512,dtype=np.float32))


if __name__=='__main__':unittest.main()
