#!/usr/bin/env python3
"""kwrap.c's game copies in one-page pieces (FruitBasket#15): kwrap_bounds_test.c against sdk/runtime/kwrap.c (it
defines the __real_* calls and calls the wrappers itself). Run from the repo root."""
import os, subprocess, sys
os.makedirs('tests/build', exist_ok=True)
fns = ['kernel_copyin', 'kernel_copyout', 'kernel_proc_copyin', 'kernel_proc_copyout', 'kernel_getlong', 'kernel_get_proc',
       'kernel_get_vmem_protection', 'kernel_set_vmem_protection']
subprocess.check_call(['cc', '-O1', '-Wall', '-Wextra', '-Isdk/runtime', '-o', 'tests/build/kwrap_bounds_test',
                       'tests/kwrap_bounds_test.c', 'sdk/runtime/kwrap.c', '-lpthread'])
sys.exit(subprocess.call(['tests/build/kwrap_bounds_test']))
