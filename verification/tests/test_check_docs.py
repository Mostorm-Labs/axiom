import unittest
from pathlib import Path

from tools.check_docs import local_link_path, source_target


class LocalLinkTests(unittest.TestCase):
    def test_query_and_fragment_do_not_become_part_of_file_name(self):
        self.assertEqual(local_link_path('web/example.html?layout=split#demo'), 'web/example.html')
        self.assertTrue(source_target(Path('demos/README.md').resolve(),
                                      local_link_path('web/example.html?layout=split')).is_file())

    def test_escaped_filename_characters_are_preserved_until_resolution(self):
        self.assertEqual(local_link_path('file%3Fname.md?view=1'), 'file%3Fname.md')

    def test_remote_and_in_page_links_are_not_local_files(self):
        for link in ('https://example.com/a', '//example.com/a', 'mailto:a@example.com',
                     '#section', '?view=1'):
            with self.subTest(link=link):
                self.assertIsNone(local_link_path(link))

    def test_missing_local_path_is_still_checked(self):
        target = local_link_path('missing.html?view=1')
        self.assertEqual(target, 'missing.html')
        self.assertFalse(source_target(Path('demos/README.md').resolve(), target).exists())


if __name__ == '__main__':
    unittest.main()
