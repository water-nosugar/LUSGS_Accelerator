"""Regression tests for KP950 replay identity and FP64 edge cases."""
import _support
from dataclasses import replace
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = _support.REPO_ROOT
RUNNERS = ROOT / 'results/cfd_dsa/analysis/kp950-sme'
with patch.object(sys, 'path', [str(RUNNERS), *sys.path]):
    import run_kp950 as kp


class KP950AcceptanceTests(unittest.TestCase):
    def test_identity_checks_manifest_resolved_host_runtime_and_reference(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            binaries = {kind: out / kind for kind in ('simulator', 'guest', 'reference')}
            for kind, executable in binaries.items():
                executable.write_text(kind)
            case = replace(kp.MAIN['l5'], overrides=(('coeff_grid_fast_host', '1'),))
            process = [str(binaries['guest']), '--coeff-grid-study', 'throughput',
                       '--coeff-grid-fast-host', '1']
            config = {'process_cmd': process, 'guest_binary': process[0],
                      'guest_sha256': kp.sha256(binaries['guest'])}
            workload = {'cmd': list(process)}
            manifest = {f'{kind}_sha256': kp.sha256(executable)
                        for kind, executable in binaries.items()}
            manifest.update(case=kp.case_spec(case), command=[
                str(binaries['simulator']), f'--binary={binaries["guest"]}',
                '--coeff-timing-profile=kp950-nom'], measurement_protocol='post-update')
            path = out / 'manifest.json'
            log = out / 'simout.txt'

            def verify():
                path.write_text(json.dumps(manifest))
                return kp.verify_identity(out, config, case, binaries['reference'], workload)

            log.write_text('CFD_GRID_EXECUTION host=1 pivot_epsilon=1e-12 audit=post-update\n')
            self.assertEqual(verify(), 'post-update')
            manifest['case'] = kp.case_spec(replace(case, overrides=(('coeff_grid_fast_host', 'deferred'),)))
            with self.assertRaisesRegex(ValueError, 'archived case'):
                verify()
            manifest['case'] = kp.case_spec(case)
            process[-1] = workload['cmd'][-1] = 'deferred'
            with self.assertRaisesRegex(ValueError, 'resolved host mode'):
                verify()
            process[-1] = workload['cmd'][-1] = '1'
            log.write_text('CFD_GRID_EXECUTION host=deferred pivot_epsilon=1e-12 audit=post-update\n')
            with self.assertRaisesRegex(ValueError, 'guest execution metadata'):
                verify()
            binaries['reference'].write_text('a different reference')
            with self.assertRaisesRegex(ValueError, 'reference_sha256'):
                verify()

    def test_replay_accepts_unchanged_boundary_hashes_and_relocates_payload(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            input_log = (
                'CFD_GRID_ROUND round=1 d_hash=d1 l_hash=0 u_hash=0 r_hash=r1 '
                'output_digest=first outer_before=1 outer_after=0.1\n'
                'CFD_GRID_ROUND round=2 d_hash=d2 l_hash=0 u_hash=0 r_hash=r2 '
                'output_digest=second outer_before=0.1 outer_after=0.01\n'
                'CFD_GRID_DONE cells=1 rounds=2 valid=1\n')
            (out / 'simout.txt').write_text(input_log)
            replay = out / 'reference.py'
            replay.write_text(
                'import pathlib, sys\n'
                'assert pathlib.Path(sys.argv[-1]).parent == pathlib.Path(__file__).parent\n'
                f'print({input_log!r}, end="")\n')
            _, rounds, _, _ = kp.GRID['verify_numeric'](out, [
                sys.executable, str(replay), '--coeff-grid-output', '/original/location/grid'])
            self.assertEqual(len(rounds), 2)

    @unittest.skipUnless(os.environ.get('CFD_TEST_GEM5'), 'set CFD_TEST_GEM5 to a rebuilt ARM simulator')
    def test_fp64_sme_rounding_and_software_pivots(self):
        cc = shutil.which('aarch64-linux-gnu-gcc')
        mc = shutil.which('llvm-mc') or shutil.which('llvm-mc-15')
        self.assertTrue(cc and mc, 'test requires the ARM benchmark toolchain')
        sources = ROOT / 'projects/cfd_dsa/benchmarks/lusgs'
        fixtures = ROOT / 'projects/cfd_dsa/tests/fixtures'
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            objects = []
            for source in (fixtures / 'kp950_sme_fused.S', sources / 'sve_opt_kernels.S',
                           sources / 'sme_opt_kernels.S'):
                asm, obj = out / (source.stem + '.s'), out / (source.stem + '.o')
                subprocess.run([cc, '-E', '-P', str(source), '-o', str(asm)],
                               check=True)
                subprocess.run([mc, '-triple=aarch64', '-mattr=+sve,+sme,+sme-f64',
                                '-filetype=obj', str(asm), '-o', str(obj)], check=True)
                objects.append(obj)
            binary = out / 'fp64-guest'
            subprocess.run([cc, '-static', '-O2', '-I', str(sources),
                            str(fixtures / 'kp950_fp64_guest.c'), *map(str, objects),
                            '-o', str(binary), '-lm'], check=True)
            result = subprocess.run([os.environ['CFD_TEST_GEM5'], '-d', str(out / 'm5out'),
                                     str(fixtures / 'run_sme_isa_reference.py'), str(binary)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('FMOPA=-0x1p-54 FMOPS=0x1p-54', result.stdout)
