"""The porting guide describes the product template as it is, and reaches its neighbour pages.

A board port starts from templates/product/, a framework-based application. On a new board the
framework needs four devicetree roles, which the template's README lists in "Boards" and its
reference board overlay sets. The guide must name them, so that a porter is not surprised by a
build that fails on a board without them.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GUIDE = ROOT / 'docs' / 'porting-to-a-new-board.md'
TEMPLATE_README = ROOT / 'templates' / 'product' / 'README.md'
TEMPLATE_OVERLAY = ROOT / 'templates' / 'product' / 'app' / 'boards' / 'mimxrt1060_evk_mimxrt1062_qspi.overlay'
FRAMEWORK_ROLES = ('crux-serial0', 'crux-watchdog0', 'zephyr,log-uart', 'crux_framework_storage')


def section(text, heading):
    match = re.search(rf'^### {re.escape(heading)}\n(.*?)(?=^#{{2,4}} )', text, re.M | re.S)
    if match is None:
        raise AssertionError(f'missing section: {heading}')
    return match.group(1)


def role_line(role):
    """A devicetree property (`role = &node;`) or node label (`role: node {`), not a comment."""
    return rf'(?m)^\s*{re.escape(role)}\s*(=\s*&|:\s*\S+\s*\{{)'


class ProductSkeletonTest(unittest.TestCase):
    def setUp(self):
        self.skeleton = section(GUIDE.read_text(encoding='utf-8'), '3.2 Product skeleton')

    def test_the_roles_are_those_of_the_template(self):
        readme = TEMPLATE_README.read_text(encoding='utf-8')
        overlay = TEMPLATE_OVERLAY.read_text(encoding='utf-8')
        for role in FRAMEWORK_ROLES:
            with self.subTest(role=role):
                self.assertIn(f'`{role}`', readme)
                self.assertRegex(overlay, role_line(role))

    def test_a_comment_does_not_count_as_a_role(self):
        self.assertNotRegex(' * through the alias crux-serial0, which ...\n', role_line('crux-serial0'))
        self.assertNotRegex('/* crux_framework_storage, which the framework mounts */\n',
                            role_line('crux_framework_storage'))

    def test_the_template_is_framework_based(self):
        prj = (ROOT / 'templates' / 'product' / 'app' / 'prj.conf').read_text(encoding='utf-8')
        self.assertRegex(prj, r'(?m)^CONFIG_CRUX_FRAMEWORK=y$')

    def test_the_guide_names_the_framework_symbol(self):
        self.assertIn('`CONFIG_CRUX_FRAMEWORK=y`', self.skeleton)

    def test_the_guide_names_each_framework_role(self):
        for role in FRAMEWORK_ROLES:
            with self.subTest(role=role):
                self.assertIn(f'`{role}`', self.skeleton)

    def test_the_guide_links_the_template_boards_section(self):
        self.assertIn('../templates/product/README.md#boards', self.skeleton)

    def test_the_guide_does_not_claim_a_domain_folder_in_the_template(self):
        # The template has no domain/ (its README says so); the Core product sample shows one.
        self.assertFalse((ROOT / 'templates' / 'product' / 'domain').exists())
        self.assertNotIn('It has a domain', self.skeleton)
        self.assertIn('no plain C domain folder', self.skeleton)


class NeighbourLinksTest(unittest.TestCase):
    def test_the_guide_links_the_board_pages(self):
        text = GUIDE.read_text(encoding='utf-8')
        self.assertIn('boards/README.md#adding-a-board', text)
        self.assertIn('boards/mimxrt1060_evkb.md', text)


if __name__ == '__main__':
    unittest.main()
