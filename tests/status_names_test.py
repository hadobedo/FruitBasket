"""Family-specific status names must distinguish overlapping return codes."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
exe = root / 'tests/build/status_names'
exe.parent.mkdir(exist_ok=True)
subprocess.run(['clang', '-std=c11', '-Wall', '-Werror',
                '-I', str(root / 'sdk/runtime'), '-x', 'c', '-', '-o', str(exe)],
               check=True, text=True, input=r'''
#include "phone_status.h"
#include <assert.h>
#include <string.h>
int main(void) {
    assert(!strcmp(phone_job_status_name(PHONE_JOB_BUSY), "PHONE_JOB_BUSY"));
    assert(!strcmp(phone_text_status_name(-2), "PHONE_TEXT_NOGAME"));
    assert(!strcmp(phone_game_status_name(-2), "PHONE_GAME_FAULT"));
    assert(!strcmp(phone_toast_status_name(-2), "PHONE_TOAST_LIMITED"));
    assert(!strcmp(phone_code_status_name(-2), "PH_CODE_OLDHOST"));
    assert(!strcmp(phone_native_status_name(7), "PHONE_NATIVE_WRONG_GAME"));
    assert(!strcmp(phone_native_status_name(6), "UNKNOWN"));
    assert(!strcmp(phone_toast_status_name(0), "OK"));
    assert(!strcmp(phone_text_status_name(99), "UNKNOWN"));
}
''')
subprocess.run([exe], check=True)
