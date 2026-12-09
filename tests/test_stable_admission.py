import json
from pathlib import Path
import tempfile
import unittest

from stable_admission import digest, git, validate, PHASE_SECONDS, GUEST_TEARDOWN, HOST_TEARDOWN, new_attempt, remaining


class AdmissionTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        self.repo = base/'src'
        self.repo.mkdir()
        git(self.repo, 'init', '-q')
        git(self.repo, 'config', 'user.name', 'Host fixture')
        git(self.repo, 'config', 'user.email', 'fixture@example.invalid')
        for path, data in {'core/a.c': 'build input', 'native/b.h': 'header', 'Makefile': 'make input'}.items():
            p = self.repo/path
            p.parent.mkdir(exist_ok=True)
            p.write_text(data)
        self.builder = self.commit('build source')
        (self.repo/'runner.py').write_text('# Different runner commit\n')
        self.runner = self.commit('runner source')
        self.elf = base/'fixture'
        self.payload = b'\x7fELFnot executable'
        self.elf.write_bytes(self.payload)
        self.manifest = base/'build.json'
        self.provenance = base/'sdk-provenance.txt'
        self.provenance.write_text(
            f'source_sha={self.builder}\n' + 'a'*64+'  sdk\n' + 'b'*64+'  compiler\n' +
            digest((self.repo/'Makefile').read_bytes())+'  Makefile\nbuild=make qnx QCC=qcc\n')
        self.manifest.write_text(json.dumps({
            'elf_sha256': digest(self.payload), 'source_sha': self.builder,
            'sdk_receipt_sha256': digest(self.provenance.read_bytes()),
            'files': {name: digest((self.repo/name).read_bytes()) for name in ['core/a.c', 'native/b.h']},
        }))
        self.pin = digest(self.manifest.read_bytes())

    def commit(self, message):
        git(self.repo, 'add', '.')
        git(self.repo, 'commit', '-qm', message)
        return git(self.repo, 'rev-parse', 'HEAD').decode().strip()

    def verify(self):
        return validate(self.repo, self.runner, self.builder, self.manifest, self.pin,
                        self.elf, digest(self.payload))

    def test_distinct_commits_with_identical_build_inputs(self):
        build, payload = self.verify()
        self.assertEqual(build['source_sha'], self.builder)
        self.assertEqual(payload, self.payload)
        self.assertEqual(digest(self.manifest.read_bytes()), self.pin)
        self.builder = self.runner
        with self.assertRaisesRegex(ValueError, 'SHA mismatch'):
            self.verify()

    def test_reformatted_manifest_fails_even_if_json_equivalent(self):
        with self.manifest.open('a') as stream:
            stream.write('\n')
        with self.assertRaisesRegex(ValueError, 'digest mismatch'):
            self.verify()

    def test_new_runner_makefile_input_is_rejected(self):
        (self.repo/'Makefile').write_text('different build input')
        self.runner = self.commit('changed build')
        with self.assertRaisesRegex(ValueError, 'differs: Makefile'):
            self.verify()

    def test_ignored_extra_header_is_rejected(self):
        (self.repo/'.gitignore').write_text('core/extra.h\n')
        self.runner = self.commit('ignore extra file')
        (self.repo/'core/extra.h').write_text('extra input')
        with self.assertRaisesRegex(ValueError, 'inventory differs'):
            self.verify()

    def test_elf_and_provenance_tampering(self):
        self.elf.write_bytes(self.payload+b'changed')
        with self.assertRaisesRegex(ValueError, 'digest mismatch'):
            self.verify()
        self.elf.write_bytes(self.payload)
        self.provenance.write_text('changed')
        with self.assertRaisesRegex(ValueError, 'digest mismatch'):
            self.verify()

    def test_phase_caps_leave_two_teardown_budgets(self):
        self.assertEqual(sum(PHASE_SECONDS.values())+GUEST_TEARDOWN+HOST_TEARDOWN, 1800)
        self.assertEqual(remaining(1720, 1719.5), .5)
        with self.assertRaises(TimeoutError):
            remaining(1720, 1720)

    def test_fresh_attempt_preserves_previous_receipt(self):
        base = self.repo.parent/'runs'
        old = base/'hostshare-r2'
        old.mkdir(parents=True)
        receipt = old/'receipt.json'
        receipt.write_text('prior failure')
        a, ga = new_attempt(base, 'qnx-run-'+'a'*32+'.service')
        b, gb = new_attempt(base, 'qnx-run-'+'b'*32+'.service')
        self.assertNotEqual(a/'corpus', b/'corpus')
        self.assertNotEqual(ga, gb)
        with self.assertRaises(FileExistsError):
            new_attempt(base, 'qnx-run-'+'a'*32+'.service')
        self.assertEqual(receipt.read_text(), 'prior failure')
