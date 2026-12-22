import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools import check_docs


class MarkdownQueryLinkTest(unittest.TestCase):
    def test_existing_query_links_pass_and_missing_targets_still_fail(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'example.html').touch()
            doc = root / 'README.md'
            required = ('Visual Document Runtime SceneCompiler Skia Ganesh WebGL2 D3D12 '
                        'Ganesh/Metal Native `CanvasView` + JNI 47826449b895ac4f4a57b4f386379775')
            with mock.patch.object(check_docs, 'ROOT', root), mock.patch.object(check_docs, 'source_markdown', return_value=[doc]):
                doc.write_text(required + '\n[valid](example.html?layout=split#section)\n')
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(check_docs.main(), 0)
                doc.write_text(required + '\n[missing](absent.html?layout=split#section)\n')
                error = io.StringIO()
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(error):
                    self.assertEqual(check_docs.main(), 1)
                self.assertIn('missing local link absent.html', error.getvalue())
