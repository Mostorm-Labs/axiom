"""Replay a partial batch with an in-memory registry and sealed packet fixtures."""
from contextlib import ExitStack
import os
from pathlib import Path
import tempfile
import unittest
from subprocess import CompletedProcess
from unittest.mock import patch

from tools.release import rn_publish as rn
from tools.release.tests import test_exchange, test_registry_preflight


class Batch(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        stack.enter_context(patch.dict(os.environ, test_exchange.ENV, clear=True, GITHUB_JOB='publish-rn-npm'))
        stack.enter_context(patch.object(rn.delivery, 'release_plan', return_value={'reactNative'}))
        self.root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        fixture = test_registry_preflight.RegistryTests()
        fixture.setUp()
        self.data = fixture.responses
        self.build = rn.delivery.read_identity(rn.delivery.REPO)
        self.version = self.build['version']
        self.files = {}
        self.names = {}
        for role in rn.delivery.RN:
            for file, name in rn.delivery.rn_names(role, self.build).items():
                path = self.root / file
                path.write_bytes(name.encode())
                self.files[file] = rn.exchange.digest(path)
                self.names[file] = name
        stack.enter_context(patch.object(rn.registry, 'get', side_effect=self.data.__getitem__))
        stack.enter_context(patch.object(rn.delivery, 'check_tarball'))
        self.writes = stack.enter_context(patch.object(rn, 'npm', side_effect=self.store))

    def store(self, action, archive, *args):
        self.assertEqual(action, 'publish')
        self.assertEqual(args, ('--ignore-scripts', '--access=restricted', '--tag=latest'))
        self.assertTrue(Path(archive).is_absolute())
        name = self.names[Path(archive).name]
        path = '/' + name.replace('/', '%2f')
        entry = dict(name=name, version=self.version, buildNumber=123, dist=dict(integrity=rn.integrity(archive)))
        self.data[path][1]['versions'][self.version] = entry
        self.data[path][1]['dist-tags'] = {'latest': self.version}
        self.data[path + '/' + self.version] = (200, entry)
        return CompletedProcess([], 0)

    def test_interrupted_batch_reconciles_without_another_write(self):
        def interrupted(*args):
            result = self.store(*args)
            if self.writes.call_count == 2:
                raise TimeoutError()
            return result
        self.writes.side_effect = interrupted
        with self.assertRaises(TimeoutError):
            rn.publish(self.root, self.files)
        self.assertEqual(self.writes.call_count, 2)
        rn.publish(self.root, self.files)
        rn.publish(self.root, self.files)
        self.assertEqual(self.writes.call_count, 5)
        self.assertEqual(len({c.args[1] for c in self.writes.call_args_list}), 5)

    def test_conflict_in_last_package_prevents_first_write(self):
        last = list(self.names.values())[-1]
        endpoint = '/' + last.replace('/', '%2f') + '/' + self.version
        for error in [(200, dict(name=last, version=self.version, buildNumber=1)),
                      (404, dict(error='no such package available')), (401, {}), (302, {})]:
            with patch.dict(self.data, {endpoint: error}), self.assertRaises(ValueError):
                rn.publish(self.root, self.files)
        with patch.dict(os.environ, GITHUB_RUN_ATTEMPT='2'), self.assertRaises(ValueError):
            rn.publish(self.root, self.files)
        with patch.object(rn.delivery, 'include_rn', return_value=False), self.assertRaises(ValueError):
            rn.publish(self.root, self.files)
        with patch.dict(self.files, {next(iter(self.files)): '0'*64}), self.assertRaises(ValueError):
            rn.publish(self.root, self.files)
        self.writes.assert_not_called()

    def test_relative_release_directory_is_a_local_package_not_a_git_spec(self):
        from contextlib import chdir
        with chdir(self.root.parent):
            rn.publish(Path(self.root.name), self.files)
        self.assertEqual(self.writes.call_count, 5)

    def test_uncertain_exit_stops_before_the_next_member(self):
        def uncertain(*args):
            self.store(*args)
            return CompletedProcess([], 1)
        self.writes.side_effect = uncertain
        with self.assertRaises(ValueError):
            rn.publish(self.root, self.files)
        self.assertEqual(self.writes.call_count, 1)
