# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from daytona_windows_imports import imports_from_dump, unresolved

class PackageImports(unittest.TestCase):
    def dump(self, names=(), delay='0000000000000000 00000000'):
        return ('some.exe:     file format pei-x86-64\n'
                + 'Entry d ' + delay + ' Delay Import Directory\n'
                + ''.join('    DLL Name: ' + n + '\n' for n in names))

    def test_real_runtime_dependency_names_do_not_use_build_machine(self):
        loaded = imports_from_dump(self.dump(['KERNEL32.dll', 'openxr_LOADER.dll',
            'VCRUNTIME140_1.dll','MSVCP140.dll','api-ms-win-crt-runtime-l1-1-0.dll']))
        self.assertEqual(unresolved(loaded, {'openxr_loader.dll'}),
                         {'vcruntime140_1.dll','msvcp140.dll'})

    def test_non_os_transitive_dll_must_be_local(self):
        loaded = imports_from_dump(self.dump(['libwinpthread-1.dll']))
        self.assertEqual(unresolved(loaded, set()), {'libwinpthread-1.dll'})
        self.assertEqual(unresolved(loaded, {'libwinpthread-1.dll'}), set())

    def test_unknown_or_wrong_architecture_or_delay_imports_cannot_pass_empty(self):
        valid = self.dump(['KERNEL32.dll'])
        for invalid in ('',self.dump(),valid.replace('pei-x86-64','pei-i386'),
                        valid.replace('Delay Import Directory','UNKNOWN'),
                        self.dump(['KERNEL32.dll'], '0000000000c00010 00000040'),
                        self.dump(['..\\kernel32.dll'])):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                imports_from_dump(invalid)
if __name__ == '__main__':
    unittest.main()
